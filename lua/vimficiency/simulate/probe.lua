local v = vim.api
local cmd = vim.cmd
local max = math.max
local min = math.min

local VISUAL_MODES = { v = true, V = true, ["\22"] = true }

---@param token VF.Sequence.Token
---@return boolean
local function enters_modal_state(token)
  return token.kind == "change" or token.kind == "visual"
end

---@param tokens VF.Sequence.Token[]
---@param request VF.Replay.Request
local function replay(tokens, request)
  local capture_state = require("vimficiency.capture.state")
  local lines = request.lines
  local buf = v.nvim_create_buf(false, true)
  vim.bo[buf].bufhidden = "wipe"
  if request.indent then require("vimficiency.indent").apply(buf, request.indent) end
  v.nvim_buf_set_lines(buf, 0, -1, true, lines)

  local screen = request.screen
  local probe_win = v.nvim_open_win(buf, true, {
    relative = "editor", row = 0, col = 0, width = screen and screen.continuation_width or vim.o.columns,
    height = request.window_height, style = "minimal",
  })
  vim.wo[probe_win].scroll = request.scroll_amount
  local wo = vim.wo[probe_win]
  wo.wrap = screen and screen.wrap or false
  if screen then
    if screen.tabstop > 0 then vim.bo[buf].tabstop = screen.tabstop end
    wo.list = screen.list or false
    if screen.continuation_width > screen.first_width then
      vim.opt.cpoptions:append("n")
      wo.statuscolumn = string.rep(" ", screen.continuation_width - screen.first_width)
      cmd("redraw!")
    end
  end
  local safe_row = max(1, min(request.row + 1, #lines))
  local line_len = #lines[safe_row]
  v.nvim_win_set_cursor(probe_win, { safe_row, max(0, min(request.col, max(0, line_len - 1))) })

  if screen and request.start_curswant then vim.fn.winrestview({ curswant = request.start_curswant }) end

  local esc = v.nvim_replace_termcodes("<Esc>", true, false, true)

  local wants = {}
  local function snap()
    local state = {
      lines  = v.nvim_buf_get_lines(buf, 0, -1, true),
      cursor = v.nvim_win_get_cursor(probe_win),
      mode   = v.nvim_get_mode().mode,
    }
    if screen then wants[state] = vim.fn.winsaveview().curswant end
    return state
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
    v.nvim_buf_set_lines(buf, 0, -1, true, state.lines)
    local snap_row = max(1, min(state.cursor[1], #state.lines))
    local line = state.lines[snap_row]
    local safe_col = max(0, min(state.cursor[2], max(0, #line - 1)))
    v.nvim_win_set_cursor(probe_win, { snap_row, safe_col })
    if wants[state] then vim.fn.winrestview({ curswant = wants[state] }) end
  end

  ---@param state VF.Replay.Snapshot
  local function restore_snapshot(state)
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

  ---@param keys string
  ---@param token VF.Sequence.Token
  local function feed_and_yield(keys, token)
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
  v.nvim_win_close(probe_win, true)
  return { states = states, failed_change = failed_change }
end

local function run()
  local request = vim.mpack.decode(io.read("*a"))
  vim.opt.rtp:prepend(request.root)
  vim.g.loaded_clipboard_provider = 0
  if request.screen then vim.o.columns = max(vim.o.columns, request.screen.continuation_width) end
  vim.o.lines = max(vim.o.lines, request.window_height + 2)
  local results = {}
  for i, tokens in pairs(request.sequences) do
    results[i] = replay(tokens, request)
  end
  io.stdout:write(vim.mpack.encode(results))
  io.stdout:flush()
  cmd("qall!")
end

local co = coroutine.create(run)
local function step()
  local ok, err = coroutine.resume(co)
  if not ok then
    io.stderr:write(debug.traceback(co, tostring(err)), "\n")
    cmd("cquit 1")
  elseif coroutine.status(co) ~= "dead" then
    vim.defer_fn(step, 0)
  end
end

step()
