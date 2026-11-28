local v                = vim.api
local config           = require("vimficiency.config")
local ffi_explore      = require("vimficiency.ffi.explore")
local ffi_optimizer    = require("vimficiency.ffi.optimizer")
local header_render    = require("vimficiency.explore.render.header")
local list_render      = require("vimficiency.explore.render.list")
local tags_render      = require("vimficiency.explore.render.tags")
local settings         = require("vimficiency.explore.settings")
local insert_helpers   = require("vimficiency.explore.insert_helpers")
local timing           = require("vimficiency.explore.timing")
local poller           = require("vimficiency.async.poller")

local M = {}

---@return string
function M.resolve_overrides()
  local store = settings.settings_store()
  local shared = vim.tbl_extend("force", {}, config.optimizer, store.shared)
  return ffi_optimizer.encode_optimizer_overrides({
    shared = shared,
    nav = store.nav,
    transform = store.transform,
    composition = store.composition,
  })
end

---@param a VF.Explore.Active
function M.fetch(a)
  a.state = ffi_explore.explore_state(a.view_id)
  local t0 = vim.uv.hrtime()
  a.recommendations = ffi_explore.explore_recommendations(
    a.view_id, a.recommendation_count, M.resolve_overrides(),
    a.recommendation_sort)
  a.last_recommend_ms = (vim.uv.hrtime() - t0) / 1e6
  timing.note("recommendations", a.last_recommend_ms)
  a.header_rows = ffi_explore.explore_header_rows(a.view_id)
  for i, rec in ipairs(a.recommendations) do rec.rank = i end
end

---@param a VF.Explore.Active
local function render(a)
  local continuation = insert_helpers.current_continuation(a)
  header_render.render(a, continuation)
  list_render.render(a, continuation)
  tags_render.render(a)
end

---@param a VF.Explore.Active
function M.refresh_ui(a)
  M.fetch(a)
  v.nvim_win_set_cursor(a.scratch.win, { a.state.cursor.row + 1, a.state.cursor.col })
  render(a)
end

---@param a VF.Explore.Active
function M.reconfigure_plan(a)
  local job = ffi_explore.explore_reconfigure_start_async(a.view_id, M.resolve_overrides(), a.compute_deadline_ms)
  if a.poll_handle then poller.cancel(a.poll_handle) end
  a.poll_handle = poller.start(function()
    -- Poll installs the new plan. Let native editing and deferred snapshot delivery finish first.
    if a.restoring or a.pending or
        (v.nvim_get_current_win() == a.scratch.win and v.nvim_get_mode().mode ~= "n") then return end
    local pos = v.nvim_win_get_cursor(a.scratch.win)
    if pos[1] ~= a.state.cursor.row + 1 or pos[2] ~= a.state.cursor.col or
        a.scratch_tick ~= v.nvim_buf_get_changedtick(a.scratch.buf) then return end
    return ffi_explore.explore_reconfigure_poll(job)
  end, function() ffi_explore.explore_cancel(job) end, function(result)
    if result.reset then
      a.pending = nil
      a.warning = nil
      a.on_key_buffer = ""
      a.on_key_events = {}
      M.restore(a)
      vim.notify("vimfy explore: optimizer settings changed the plan; reset explore state", vim.log.levels.INFO)
    else
      M.fetch(a)
      render(a)
    end
  end, function()
    ffi_explore.explore_cancel(job)
    list_render.render(a, insert_helpers.current_continuation(a))
  end)
  list_render.render(a, insert_helpers.current_continuation(a))
end

---@param a VF.Explore.Active
function M.reload_buffer(a)
  local lines = ffi_explore.explore_current_lines(a.view_id)
  v.nvim_buf_set_lines(a.scratch.buf, 0, -1, false, lines)
  vim.bo[a.scratch.buf].modified = false
  a.scratch_tick = v.nvim_buf_get_changedtick(a.scratch.buf)
end

---Restore backend buffer/cursor while suppressing snapshot autocmd re-entry.
---@param a VF.Explore.Active
function M.restore(a)
  if a.restoring == nil then a.restoring = true end
  M.reload_buffer(a)
  M.refresh_ui(a)
  a.restoring = nil
end

return M
