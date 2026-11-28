local helpers         = require("_helpers")
local explore_helpers = require("explore._helpers")
local explore         = require("vimficiency.explore")
local ffi_explore     = require("vimficiency.ffi.explore")
local registry        = require("vimficiency.explore.runtime.registry")

test("explore: a failed compute closes the pending tab and surfaces the error", function()
  local result = explore_helpers.fake_result()
  local real_cancel = ffi_explore.explore_cancel

  explore_helpers.with_notify_capture(function(notices)
    helpers.with_patch({
      { ffi_explore, "explore_poll", function(job_id)
        real_cancel(job_id)
        error("boom", 0)
      end },
    }, function()
      helpers.new_buf(result.lines)
      explore.open("failed", result)
      local tab = vim.api.nvim_get_current_tabpage()

      assert_true(
        vim.wait(1000, function() return not vim.api.nvim_tabpage_is_valid(tab) end, 5),
        "pending explore tab should close")
      assert_true(not registry.has_any(), "the pending view should be unregistered")
    end)

    local last = notices[#notices]
    assert_eq(last.msg, "boom")
    assert_eq(last.level, vim.log.levels.ERROR)
  end)

  vim.cmd("silent! tabonly")
end)

test("Explore teardown in the last tab releases owned panes and preserves user files", function()
  local plugin = require("vimficiency")
  plugin.setup()
  for _, keep_user_window in ipairs({ false, true }) do
    explore.open("last-tab", explore_helpers.fake_result())
    local view = registry.current()
    assert_true(vim.wait(5000, function() return view.view_id ~= nil end))
    local id = assert(view.view_id)
    view.header_handlers.open_settings()
    local panel = assert(view.panel).buf
    vim.cmd("tabonly!")
    local user_win, user_buf
    if keep_user_window then
      vim.cmd("vnew")
      user_win = vim.api.nvim_get_current_win()
      user_buf = vim.api.nvim_get_current_buf()
      vim.api.nvim_buf_set_lines(user_buf, 0, -1, false, { "unsaved text" })
      plugin.setup()
    else
      explore.cancel()
    end
    assert_true(vim.wait(1000, function() return not vim.api.nvim_buf_is_valid(panel) end))
    assert_true(not vim.api.nvim_buf_is_valid(view.scratch.buf))
    assert_true(not vim.api.nvim_buf_is_valid(view.list_buf))
    assert_true(not registry.has_any())
    assert_error(function() ffi_explore.explore_state(id) end, "view_id")
    assert_eq(#vim.api.nvim_list_tabpages(), 1)
    assert_eq(#vim.api.nvim_tabpage_list_wins(0), 1)
    if keep_user_window then
      assert_eq(vim.api.nvim_get_current_win(), user_win)
      assert_eq(vim.api.nvim_get_current_buf(), user_buf)
      assert_eq(vim.api.nvim_buf_get_lines(0, 0, -1, false), { "unsaved text" })
    end
  end
end)

test("editing a file in the Explore scratch window preserves the replacement", function()
  explore.open("replace", explore_helpers.fake_result())
  local view = registry.current()
  local pending = assert(view.poll_handle)
  assert_true(not pending.done)
  vim.cmd("enew!")
  local replacement = vim.api.nvim_get_current_buf()
  assert_true(vim.wait(1000, function() return not vim.api.nvim_buf_is_valid(view.list_buf) end))
  assert_true(not registry.has_any())
  assert_true(pending.cancelled)
  assert_eq(vim.api.nvim_get_current_win(), view.scratch.win)
  assert_eq(vim.api.nvim_get_current_buf(), replacement)
  vim.cmd("tabclose")
end)
