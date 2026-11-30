local capture_state = require("vimficiency.capture.state")

local v = vim.api
local cmd = vim.cmd
local max = math.max
local min = math.min

local M = {}

local VISUAL_MODES = { v = true, V = true, ["\22"] = true }

---@param token VF.Sequence.Token
---@return boolean
local function enters_modal_state(token)
  return token.kind == "change" or token.kind == "visual"
end

--- Precompute replay snapshots by feeding tokens through a hidden probe window.
---@param tokens VF.Sequence.Token[]
---@param lines string[]
---@param row integer 0-indexed
---@param col integer 0-indexed
---@param should_cancel fun(): boolean
---@param on_done fun(states: VF.Replay.Snapshot[], failed_change: integer?)
---@param indent VF.IndentOptions?
function M.states(tokens, lines, row, col, should_cancel, on_done, indent)
  local saved_win = v.nvim_get_current_win()

  local buf = v.nvim_create_buf(false, true)
  v.nvim_set_option_value("buftype", "nofile", { buf = buf })
  v.nvim_set_option_value("bufhidden", "wipe", { buf = buf })
  if indent then require("vimficiency.indent").apply(buf, indent) end
  v.nvim_buf_set_lines(buf, 0, -1, true, lines)

  local probe_win = v.nvim_open_win(buf, true, {
    relative  = "editor",
    row       = math.max(0, vim.o.lines - 2),
    col       = math.max(0, vim.o.columns - 2),
    width     = 1,
    height    = 1,
    focusable = true,
    style     = "minimal",
    noautocmd = true,
  })

  local safe_row = max(1, min(row + 1, #lines))
  local line_len = #lines[safe_row]
  v.nvim_win_set_cursor(probe_win, { safe_row, max(0, min(col, max(0, line_len - 1))) })

  local esc = v.nvim_replace_termcodes("<Esc>", true, false, true)

  local function snap()
    return {
      lines  = v.nvim_buf_get_lines(buf, 0, -1, true),
      cursor = v.nvim_win_get_cursor(probe_win),
      mode   = v.nvim_get_mode().mode,
    }
  end

  ---@type VF.Replay.Snapshot[]
  local states = {}
  local failed_change
  -- The state before the current Visual selection and the keys that made it.
  -- Restoring a snapshot leaves Visual mode, so a change on the selection
  -- replays from here.
  local selection
  local entered_mode
  v.nvim_create_autocmd("InsertEnter", {
    buffer = buf,
    callback = function()
      entered_mode = vim.v.insertmode == "i" and "i" or "R"
    end,
  })

  ---@param state VF.Replay.Snapshot
  local function apply_probe_snapshot(state)
    if not v.nvim_win_is_valid(probe_win) then return end
    v.nvim_set_current_win(probe_win)
    v.nvim_buf_set_lines(buf, 0, -1, true, state.lines)
    local snap_row = max(1, min(state.cursor[1], #state.lines))
    local line = state.lines[snap_row]
    local safe_col = max(0, min(state.cursor[2], max(0, #line - 1)))
    v.nvim_win_set_cursor(probe_win, { snap_row, safe_col })
  end

  -- Replay feeds must never carry feedkeys' `t` flag: without it Neovim
  -- reports the keys to `vim.on_key` with empty `typed`, which is how
  -- key_tracking tells them apart from the user's own keystrokes.
  ---@param state VF.Replay.Snapshot
  local function restore_snapshot(state)
    if not v.nvim_win_is_valid(probe_win) then return end
    v.nvim_set_current_win(probe_win)
    cmd("stopinsert")
    v.nvim_feedkeys(esc, "nx", false)
    apply_probe_snapshot(state)
  end

  ---@param base VF.Replay.Snapshot
  ---@param seq string
  ---@return VF.Replay.Snapshot
  local function replay_from(base, seq)
    restore_snapshot(base)
    v.nvim_feedkeys(v.nvim_replace_termcodes(seq, true, true, true), "nx", false)
    return snap()
  end

  local function teardown()
    if v.nvim_win_is_valid(probe_win) then
      v.nvim_win_close(probe_win, true)
    end
    if v.nvim_buf_is_valid(buf) then
      v.nvim_buf_delete(buf, { force = true })
    end
    if v.nvim_win_is_valid(saved_win) then
      v.nvim_set_current_win(saved_win)
    end
  end

  local co = coroutine.create(function()
    ---@param keys string
    ---@param token VF.Sequence.Token
    local function feed_and_yield(keys, token)
      if not v.nvim_win_is_valid(probe_win) then return end
      v.nvim_set_current_win(probe_win)
      local mode_flags = "n"
      if not capture_state.is_insert_mode(v.nvim_get_mode().mode) and not enters_modal_state(token) then
        mode_flags = "nx"
      end
      v.nvim_feedkeys(keys, mode_flags, false)
      coroutine.yield()
      coroutine.yield()
    end

    ---@param token VF.Sequence.Token
    local function replay_edit(token)
      local parts = assert(token.parts)
      local entry = parts[1]
      local base, prefix = snap(), ""
      if selection then base, prefix = selection.base, selection.keys end
      entered_mode = nil

      local state = replay_from(base, prefix .. entry.text)
      state.mode = entered_mode or state.mode
      if not capture_state.is_insert_mode(state.mode) then
        token.text, token.parts = entry.text, nil
        return state, false
      end

      if #parts > 1 then
        local closed = parts[#parts].kind == "escape"
        local mode = state.mode
        state = replay_from(base, prefix .. token.text)
        if closed then
          coroutine.yield()
          coroutine.yield()
        else
          state.mode = mode
        end
        restore_snapshot(state)
        if closed then
          coroutine.yield()
          coroutine.yield()
          apply_probe_snapshot(state)
        end
      end
      return state, true
    end

    table.insert(states, snap())

    local i = 1
    while i <= #tokens do
      if not v.nvim_win_is_valid(probe_win) then return end
      local tok = tokens[i]
      if tok.kind == "unavailable" then break end
      if tok.kind == "change" then
        local state, ok = replay_edit(tok)
        selection = nil
        table.insert(states, state)
        if not ok then
          failed_change = i
          break
        end
      else
        local before = states[#states]
        feed_and_yield(v.nvim_replace_termcodes(tok.text, true, true, true), tok)
        table.insert(states, snap())
        if not VISUAL_MODES[states[#states].mode] then
          selection = nil
        elseif selection then
          selection.keys = selection.keys .. tok.text
        else
          selection = { base = before, keys = tok.text }
        end
      end
      i = i + 1
    end

    feed_and_yield(esc, { text = "<Esc>", kind = "escape" })
  end)

  local function step()
    if should_cancel() then
      teardown()
      return
    end
    local ok, err = coroutine.resume(co)
    if not ok then
      teardown()
      vim.notify("vimfy precompute failed: " .. tostring(err), vim.log.levels.ERROR)
      return
    end
    if coroutine.status(co) == "dead" then
      teardown()
      on_done(states, failed_change)
    else
      vim.defer_fn(step, 0)
    end
  end

  step()
end

return M
