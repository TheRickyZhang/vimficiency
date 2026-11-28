local ffi_explore  = require("vimficiency.ffi.explore")
local activation   = require("vimficiency.explore.runtime.activation")
local poller       = require("vimficiency.async.poller")
local registry     = require("vimficiency.explore.runtime.registry")
local util         = require("vimficiency.util")

local M = {}
local v = vim.api

---@param view VF.Explore.Active
function M.destroy(view)
  local group = view.augroup
  if not group then return end
  view.augroup = nil
  v.nvim_del_augroup_by_id(group)

  -- May still be in the compute phase: cancel the worker and skip the backend
  -- view teardown (no view exists until the plan is ready).
  if view.poll_handle then poller.cancel(view.poll_handle) end

  activation.detach(view)
  if view.view_id then ffi_explore.explore_destroy(view.view_id) end

  -- WinClosed can run with a locked layout. Wiping our buffers closes their
  -- panes and lets Neovim supply a regular buffer in its last window.
  vim.schedule(util.entry(function()
    local buffers = { view.list_buf, view.scratch.buf, view.panel and view.panel.buf }
    for _, buf in ipairs(buffers) do
      if v.nvim_buf_is_valid(buf) then v.nvim_buf_delete(buf, { force = true }) end
    end
    view.panel = nil
  end))
end

function M.shutdown()
  for _, view in ipairs(registry.views()) do
    M.destroy(view)
  end
end

return M
