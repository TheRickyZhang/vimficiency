local v = vim.api
local cmd = vim.cmd
local max = math.max
local min = math.min

local chunks_util = require("vimficiency.ui.chunks")
local ffi_display = require("vimficiency.ffi.display")
local highlights = require("vimficiency.ui.highlights")
local pool_mod = require("vimficiency.simulate.pool")
local sequence_display = require("vimficiency.ui.sequence_display")
local ui_windows = require("vimficiency.ui.windows")

local M = {}

local cursor_ns = v.nvim_create_namespace("vimfy_cursor")
local wrap_chunks = chunks_util.wrap

---@param mode string
---@return string
local function mode_hl(mode)
  if mode:sub(1, 1) == "i" then return highlights.REPLAY_CURSOR_INSERT end
  if mode == "v" or mode == "V" or mode == "\22" then
    return highlights.REPLAY_CURSOR_VISUAL
  end
  return highlights.REPLAY_CURSOR
end

---@param mode string
---@return string
local function mode_label(mode)
  if mode == "" then return "unrecorded" end
  if mode:sub(1, 1) == "R" then return "REPLACE" end
  if mode == "s" or mode == "S" or mode == "\19" then return "SELECT" end
  if mode:sub(1, 1) == "i" then return "INSERT" end
  if mode == "v" or mode == "V" or mode == "\22" then return "VISUAL" end
  return mode == "n" and "NORMAL" or mode
end

---@param ctx table
---@param entry VF.Replay.Window
---@return VF.Replay.Snapshot?
function M.current_snap(ctx, entry)
  local pool_entry = ctx.pool_entry_for(entry)
  if not pool_entry or not pool_entry.states or #pool_entry.states == 0 then
    return nil
  end
  local states = pool_entry.states
  return states[min(ctx.state.global_step + 1, #states)]
end

---@param ctx table
---@param entry VF.Replay.Window
---@return string
local function header_label(ctx, entry)
  if entry.is_user then return "[you] " end
  if entry.seq_idx == 1 and ctx.state.pool.user_is_top then return "[1 · yours] " end
  return string.format("[%d] ", entry.seq_idx)
end

---@param ctx table
---@param entry VF.Replay.Window
---@param height integer
---@return table[]?
local function header_rows(ctx, entry, height, insert_labels)
  local snap = M.current_snap(ctx, entry)
  if not snap then return nil end

  local pool_entry = ctx.pool_entry_for(entry)
  if not pool_entry then return nil end

  local tokens = pool_entry.tokens
  local local_step = min(ctx.state.global_step, #tokens)
  local width = max(8, v.nvim_win_get_width(entry.win))
  local highlight_index = ctx.state.global_step > 0
      and ctx.state.global_step <= #tokens
      and ctx.state.global_step
      or nil
  local display_lines = sequence_display.chunked_lines_for_tokens(tokens, {
    insert_labels = insert_labels,
    highlight_index = highlight_index,
    highlight_group = highlights.REPLAY_CURRENT,
  })

  local is_active = entry.win == v.nvim_get_current_win()
  local label_hl = is_active and highlights.REPLAY_ACTIVE or "Comment"

  local info_row = {
    { header_label(ctx, entry), label_hl },
    { string.format("%s %d/%d", entry.is_user and "Recorded" or "Simulated", local_step, #tokens), "Comment" },
  }
  local command_count = tokens[local_step] and tokens[local_step].command_count
  if command_count and command_count > 1 then
    info_row[#info_row + 1] = { string.format(" · %d commands", command_count), "Comment" }
  end
  if is_active and not entry.is_user
     and entry.default_rank and entry.seq_idx ~= entry.default_rank then
    info_row[#info_row + 1] = {
      string.format("  rank %d/%d", entry.seq_idx, #ctx.state.pool.suggestions),
      highlights.REPLAY_ACTIVE,
    }
  end

  local rows = {
    info_row,
    {
      { "Mode ", "Comment" },
      { mode_label(snap.mode), "Normal" },
    },
  }
  if height >= 6 then table.insert(rows, 1, { { "", "Normal" } }) end
  local last = tokens[#tokens]
  if last and last.error then
    local label = "Replay unavailable · " .. last.error
    vim.list_extend(rows, wrap_chunks({ { label, "WarningMsg" } }, width))
  end
  if pool_entry.cost then
    rows[#rows + 1] = {
      { "Cost ", "Comment" },
      { pool_entry.cost, "Normal" },
    }
  end

  local seq_label = "Sequence "
  local seq_indent = string.rep(" ", #seq_label)
  local sequence = {}
  local active = 1
  for _, line_chunks in ipairs(display_lines) do
    local wrapped = wrap_chunks(line_chunks, max(1, width - #seq_label))
    for _, chunks in ipairs(wrapped) do
      sequence[#sequence + 1] = chunks
      for _, chunk in ipairs(chunks) do
        if chunk[2] == highlights.REPLAY_CURRENT then active = #sequence end
      end
    end
  end
  -- Open legends stack, each under its title, and scroll together.
  local legend = {}
  local function add_legend(title, spans, label_of, text_of)
    if #spans == 0 then return end
    legend[#legend + 1] = { { title, "Comment" } }
    for _, span in ipairs(spans) do
      vim.list_extend(legend, wrap_chunks({ { label_of(span), "Special" }, { "  " .. text_of(span), "Normal" } }, width))
    end
  end
  if ctx.state.insert_legend then
    add_legend("Insert legend:", pool_entry.inserts or {},
      function(span) return insert_labels[span.text] end, function(span) return span.text end)
  end
  if ctx.state.fold_legend then
    add_legend("Fold legend:", pool_entry.folds or {}, function(span) return span.fold end,
      function(span) return ffi_display.sequence_display_typed_text(span.text, true) end)
  end
  local available = max(1, height - #rows - 2)
  -- The sequence keeps the rows it wraps to; the legends scroll in what is left, at least a title and one row.
  local legend_height = min(#legend, max(min(2, available - 1), available - #sequence))
  local visible = max(1, available - legend_height)
  local first = max(1, active - visible + 1)
  for i = first, min(#sequence, first + visible - 1) do
    local prefix = i == first and { seq_label, "Comment" } or { seq_indent, "Normal" }
    rows[#rows + 1] = vim.list_extend({ prefix }, sequence[i])
  end
  if legend_height > 0 then
    ctx.state.legend_max_offset = max(ctx.state.legend_max_offset, #legend - legend_height)
    local offset = min(ctx.state.legend_offset, #legend - legend_height)
    for i = offset + 1, offset + legend_height do rows[#rows + 1] = legend[i] end
  end
  rows[#rows + 1] = { { "", "Normal" } }
  return rows
end

---@param entry VF.Replay.Window
---@param rows table[]
---@param target_height integer
local function draw_header(entry, rows, target_height)
  local win = assert(entry.header_win)
  if v.nvim_win_get_height(win) ~= target_height then v.nvim_win_resize(win, -1, target_height) end
  local buf = v.nvim_win_get_buf(win)
  local lines = {}
  for i = 1, target_height do lines[i] = "" end
  v.nvim_buf_set_lines(buf, 0, -1, false, lines)
  v.nvim_buf_clear_namespace(buf, cursor_ns, 0, -1)
  if target_height >= 4 then
    rows[target_height] = { { string.rep("─", v.nvim_win_get_width(win)), "Comment" } }
  end
  for i = 1, target_height do
    if rows[i] then
      v.nvim_buf_set_extmark(buf, cursor_ns, i - 1, 0, { virt_text = rows[i], virt_text_win_col = 0 })
    end
  end
end

---@param ctx table
function M.update_cursor_highlights(ctx)
  local labels, seen = {}, {}
  local focus = ctx.get_focus_state()
  local function compare(window)
    local entry = ctx.pool_entry_for(window)
    if not entry or seen[entry] then return end
    seen[entry] = true
    for _, span in ipairs(entry.inserts or {}) do
      local pair = assert(span.label)
      labels[span.text] = labels[span.text] and pair[1] or pair[2]
    end
  end
  if focus then
    for i, window in ipairs(focus.saved_entries) do
      if i ~= focus.focused_idx then compare(window) end
    end
  end
  for _, window in ipairs(ctx.state.windows) do compare(window) end

  ctx.state.legend_max_offset = 0
  local cached = {}
  local max_content = 0
  for i, entry in ipairs(ctx.state.windows) do
    if entry.header_win and v.nvim_win_is_valid(entry.header_win) and v.nvim_win_is_valid(entry.win) then
      local height = v.nvim_win_get_height(entry.header_win) + v.nvim_win_get_height(entry.win)
      local limit = max(1, height - max(3, math.floor(height / 3)))
      local rows = header_rows(ctx, entry, limit, labels) or {}
      cached[i] = { rows = rows, limit = limit }
      max_content = max(max_content, #rows)
    end
  end
  ctx.state.legend_offset = min(ctx.state.legend_offset, ctx.state.legend_max_offset)
  local target_height = max_content + 1

  for i, entry in ipairs(ctx.state.windows) do
    if v.nvim_win_is_valid(entry.win) and v.nvim_buf_is_valid(entry.buf) then
      v.nvim_buf_clear_namespace(entry.buf, cursor_ns, 0, -1)
      if cached[i] then draw_header(entry, cached[i].rows, min(target_height, cached[i].limit)) end

      local snap = M.current_snap(ctx, entry)
      local hl = snap and mode_hl(snap.mode) or highlights.REPLAY_CURSOR

      local cursor = v.nvim_win_get_cursor(entry.win)
      local row = cursor[1] - 1
      local col = cursor[2]

      local line = v.nvim_buf_get_lines(entry.buf, row, row + 1, false)[1]
      if col < #line then
        v.nvim_buf_set_extmark(entry.buf, cursor_ns, row, col, {
          end_col = col + 1,
          hl_group = hl,
          priority = 1000,
        })
      elseif #line > 0 then
        v.nvim_buf_set_extmark(entry.buf, cursor_ns, row, #line - 1, {
          end_col = #line,
          hl_group = hl,
          priority = 1000,
        })
      end
    end
  end
end

---@param ctx table
---@return string
function M.statusline(ctx)
  local state = ctx.state
  local label = state.replay_label
  local label_part = (label and label ~= "") and ("  " .. label) or ""
  local pos_part = ""
  if state.start_row and state.end_row then
    pos_part = string.format("  (%d:%d -> %d:%d)",
      state.start_row + 1, state.start_col + 1,
      state.end_row + 1, state.end_col + 1)
  end
  local panes_part = ""
  local shown, _, requested = pool_mod.effective_layout(state.pool)
  if shown < requested then
    local n = #state.pool.suggestions
    panes_part = string.format("  panes %d/%d · only %d result%s",
      shown, requested, n, n == 1 and "" or "s")
  end
  local text = string.format(" vimfy%s  step %d/%d%s%s ",
    label_part, state.global_step, ctx.max_total_steps(), pos_part, panes_part)
  return (text:gsub("%%", "%%%%"))
end

---@param ctx table
function M.create_status_bar(ctx)
  cmd("botright 1split")
  local win = v.nvim_get_current_win()
  local buf = v.nvim_create_buf(false, true)
  v.nvim_set_option_value("buftype", "nofile", { buf = buf })
  v.nvim_set_option_value("bufhidden", "wipe", { buf = buf })
  ui_windows.show_buffer(win, buf)

  ui_windows.configure_scratch_window(win, {
    winfixheight = true,
    statusline   = " ",
    winhighlight = "Normal:StatusLine,StatusLine:Normal,StatusLineNC:Normal",
  })

  ctx.state.status_win = win
  ctx.state.status_buf = buf
end

---@param ctx table
function M.update_status_bar(ctx)
  local state = ctx.state
  if not state.status_win or not v.nvim_win_is_valid(state.status_win) then
    return
  end
  v.nvim_buf_set_lines(state.status_buf, 0, -1, true, { M.statusline(ctx) })
end

---@param ctx table
function M.destroy_status_bar(ctx)
  local state = ctx.state
  if state.status_win and v.nvim_win_is_valid(state.status_win) then
    v.nvim_win_close(state.status_win, true)
  end
  if state.status_buf and v.nvim_buf_is_valid(state.status_buf) then
    v.nvim_buf_delete(state.status_buf, { force = true })
  end
  state.status_win = nil
  state.status_buf = nil
end

---@param ctx table
function M.refresh(ctx)
  M.update_cursor_highlights(ctx)
  M.update_status_bar(ctx)
  cmd("redraw")
end

---@param entry VF.Replay.Window
---@param snap VF.Replay.Snapshot
function M.apply_state(entry, snap)
  if not (v.nvim_win_is_valid(entry.win) and v.nvim_buf_is_valid(entry.buf)) then
    return
  end
  v.nvim_buf_set_lines(entry.buf, 0, -1, true, snap.lines)
  local line_count = v.nvim_buf_line_count(entry.buf)
  local row = max(1, min(snap.cursor[1], line_count))
  local line = v.nvim_buf_get_lines(entry.buf, row - 1, row, false)[1]
  local col = max(0, min(snap.cursor[2], #line))
  v.nvim_win_set_cursor(entry.win, { row, col })
end

return M
