local ffi_explore    = require("vimficiency.ffi.explore")
local key_tracking   = require("vimficiency.explore.input.key_tracking")
local keymaps        = require("vimficiency.explore.input.keymaps")
local keynorm        = require("vimficiency.capture.keynorm")
local header_render  = require("vimficiency.explore.render.header")
local insert_helpers = require("vimficiency.explore.insert_helpers")
local list_render    = require("vimficiency.explore.render.list")
local registry       = require("vimficiency.explore.runtime.registry")
local state          = require("vimficiency.explore.state")
local autocmds       = require("vimficiency.explore.input.autocmds")
local capture_state = require("vimficiency.capture.state")
local util           = require("vimficiency.util")

local M = {}
local v = vim.api

local function clear_key_buffer(view)
  view.on_key_buffer = ""
  view.on_key_events = {}
end

local function refresh_key_buffer(view)
  if view.on_key_events and #view.on_key_events > 0 then
    view.on_key_buffer = key_tracking.build_sequence(view.on_key_events)
  end
end

local function mode_is_insert()
  return capture_state.is_insert_mode(v.nvim_get_mode().mode)
end

local function lines_equal(a, b)
  if #a ~= #b then return false end
  for i = 1, #a do
    if a[i] ~= b[i] then return false end
  end
  return true
end

local function render_warning(view)
  local continuation = insert_helpers.current_continuation(view)
  header_render.render(view, continuation)
  list_render.render(view, continuation)
end

local function set_background_warning(view, title, lines)
  view.warning = {
    title = title,
    lines = lines,
  }
  render_warning(view)
end

local function notify_plan_deviation(reason)
  vim.notify("vimfy explore: action deviated from the plan; reverted scratch (" ..
    reason .. ")", vim.log.levels.WARN)
end

local function check_background_invariants(view, context)
  local ok, expected_lines = pcall(ffi_explore.explore_current_lines, view.view_id)
  if not ok then
    set_background_warning(view, "Explore invariant check could not read backend lines", {
      "context=" .. context,
      "error=" .. tostring(expected_lines),
    })
    return
  end

  local live_lines = v.nvim_buf_get_lines(view.scratch.buf, 0, -1, false)
  local live_cursor = v.nvim_win_get_cursor(view.scratch.win)
  local live_row, live_col = live_cursor[1] - 1, live_cursor[2]
  local mode = v.nvim_get_mode().mode
  local insert_like = capture_state.is_insert_mode(mode)
  local phase_kind = view.state.phase.kind
  local violations = {}

  if not lines_equal(live_lines, expected_lines) then
    violations[#violations + 1] = "scratch_lines=" .. vim.inspect(live_lines)
    violations[#violations + 1] = "backend_lines=" .. vim.inspect(expected_lines)
  end

  if live_row ~= view.state.cursor.row or live_col ~= view.state.cursor.col then
    violations[#violations + 1] = string.format(
      "scratch_cursor=(%d,%d) backend_cursor=(%d,%d)",
      live_row, live_col, view.state.cursor.row, view.state.cursor.col)
  end

  if insert_like and phase_kind ~= "Insert" then
    violations[#violations + 1] = string.format(
      "mode=%s is insert-like but backend phase=%s", mode, phase_kind)
  elseif phase_kind == "Insert" and not insert_like then
    violations[#violations + 1] = string.format(
      "backend phase=Insert but mode=%s is not insert-like", mode)
  end

  if #violations == 0 then
    view.warning = nil
    return
  end

  table.insert(violations, 1, "context=" .. context)
  set_background_warning(view, "Explore invariant check failed", violations)
end

local function finish_rejected_restore(view)
  local context = view.restoring.context
  state.restore(view)
  check_background_invariants(view, context)
end

local function restore_rejected_snapshot(view, reason, leave_insert_first)
  local context = "rejected snapshot: " .. reason
  view.restoring = { context = context }

  if not leave_insert_first then
    finish_rejected_restore(view)
    return
  end

  vim.schedule(util.entry(function()
    if not view.augroup then return end
    if mode_is_insert() then vim.cmd("stopinsert") end
    vim.defer_fn(util.entry(function()
      if not view.augroup or not view.restoring then return end
      if not (v.nvim_win_is_valid(view.scratch.win) and v.nvim_buf_is_valid(view.scratch.buf)) then
        return
      end
      if mode_is_insert() then
        vim.cmd("stopinsert")
        return
      end
      finish_rejected_restore(view)
    end), 20)
  end))
end

local function render_insert_phase(view)
  if not view.pending then
    local insert_rec = view.recommendations[1]
    if insert_rec then
      local cursor = v.nvim_win_get_cursor(view.scratch.win)
      view.pending = {
        target = insert_rec.text,
        literal_target = insert_rec.literal_text ~= "" and insert_rec.literal_text or insert_rec.text,
        row = cursor[1] - 1,
        col_start = cursor[2],
      }
    end
  end

  local continuation = insert_helpers.current_continuation(view)
  header_render.render(view, continuation)
  list_render.render(view, continuation)
end

local function accept_live_snapshot(view, insert_mode)
  local lines = v.nvim_buf_get_lines(view.scratch.buf, 0, -1, false)
  local pos = v.nvim_win_get_cursor(view.scratch.win)
  local new_row, new_col = pos[1] - 1, pos[2]
  refresh_key_buffer(view)
  local raw_keys = view.on_key_buffer
  local restore_from_insert = insert_mode or mode_is_insert()

  local applied = ffi_explore.explore_accept_snapshot(
    view.view_id, lines, new_row, new_col, raw_keys, insert_mode,
    v.nvim_win_call(view.scratch.win, function() return vim.fn.winsaveview().curswant end))
  if applied.rejected then
    view.pending = nil
    view.warning = nil
    clear_key_buffer(view)
    notify_plan_deviation(applied.rejected.reason)
    restore_rejected_snapshot(view, applied.rejected.reason, restore_from_insert)
    return false
  end

  view.warning = nil
  view.scratch_tick = v.nvim_buf_get_changedtick(view.scratch.buf)
  state.fetch(view)
  if view.state.phase.kind == "Insert" then
    render_insert_phase(view)
    return true
  end

  view.pending = nil
  clear_key_buffer(view)
  state.refresh_ui(view)
  check_background_invariants(view, "accepted snapshot")
  return true
end

local function finish_scratch_input(view)
  local events = view.on_key_events
  if #events == 0 or view.restoring then return end
  local cursor = v.nvim_win_get_cursor(view.scratch.win)
  local tick = v.nvim_buf_get_changedtick(view.scratch.buf)
  -- A window command can follow a scratch edit before CursorMoved/TextChanged.
  -- Its trailing keys all saw the scratch already at this position and tick.
  while #events > 0 do
    local ev = events[#events]
    if ev.tick ~= tick or ev.row ~= cursor[1] or ev.col ~= cursor[2] then break end
    events[#events] = nil
  end
  if #events == 0 then
    clear_key_buffer(view)
  else
    accept_live_snapshot(view, mode_is_insert())
  end
end

function M.on_cursor_moved()
  local view = registry.current()
  if view.restoring then return end
  accept_live_snapshot(view, mode_is_insert())
end

function M.on_insert_enter()
  local view = registry.current()
  if view.restoring then return end
  accept_live_snapshot(view, true)
end

function M.on_insert_text_changed()
  local view = registry.current()
  if view.state.phase.kind ~= "Insert" then return end
  refresh_key_buffer(view)
  local continuation = insert_helpers.current_continuation(view)
  header_render.render(view, continuation)
  list_render.render(view, continuation)
end

function M.on_buffer_changed(event)
  local view = registry.current()
  if view.restoring then
    if event and event.event == "InsertLeave" then
      finish_rejected_restore(view)
    end
    return
  end
  if view.state.phase.kind == "Insert" and event and event.event == "TextChanged" then
    return
  end
  accept_live_snapshot(view, mode_is_insert())
end

---@param view VF.Explore.Active
---@param layout VF.Explore.Layout
function M.install(view, layout)
  keymaps.install(layout.scratch_buf, layout.list_buf, view.header_handlers,
    function() finish_scratch_input(view) end)
  autocmds.install(view, layout.scratch_buf, {
    on_cursor_moved        = M.on_cursor_moved,
    on_buffer_changed      = M.on_buffer_changed,
    on_insert_enter        = M.on_insert_enter,
    on_insert_text_changed = M.on_insert_text_changed,
    on_scroll              = function() header_render.reattach(view); state.check_screen(view) end,
    on_leave               = function() finish_scratch_input(view) end,
  })
end

---@param key string|nil
---@param typed string|nil
function M.capture_key(key, typed)
  if not (typed and typed ~= "") then return end
  local view = registry.current_scratch()
  if not view then return end
  local sent = key or ""

  -- Resolution events carry the whole LHS; drop already-recorded pending bytes.
  if #typed > 1 and typed ~= sent then
    key_tracking.strip_matching_tail(view.on_key_events, typed)
    if #view.on_key_events == 0 then view.on_key_buffer = "" end
    return
  end

  local cursor = v.nvim_win_get_cursor(view.scratch.win)
  view.on_key_events[#view.on_key_events + 1] = {
    tick = v.nvim_buf_get_changedtick(view.scratch.buf), row = cursor[1], col = cursor[2],
    t = vim.uv.hrtime(),
    mode = v.nvim_get_mode().mode,
    win = v.nvim_get_current_win(),
    buf = v.nvim_get_current_buf(),
    key_sent_raw = sent,
    key_sent = keynorm.normalize(sent),
    key_typed_raw = typed,
    key_typed = keynorm.normalize(typed),
  }
end

M.clear_key_buffer = clear_key_buffer

return M
