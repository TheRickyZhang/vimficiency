local helpers         = require("_helpers")
local explore_helpers = require("explore._helpers")
local explore         = require("vimficiency.explore")
local ffi_explore     = require("vimficiency.ffi.explore")
local registry        = require("vimficiency.explore.runtime.registry")

test("Explore keeps the current plan usable until the latest settings job can install", function()
  local state = require("vimficiency.explore.state")
  local poll = ffi_explore.explore_reconfigure_poll
  local start = ffi_explore.explore_reconfigure_start_async
  explore_helpers.open_scenario_flow("pending-settings", "motion_word", function(buf)
    local view = registry.current()
    local jobs, polled = {}, {}
    local release = false
    view.compute_deadline_ms = 1750
    helpers.with_patch({
      { ffi_explore, "explore_reconfigure_start_async", function(id, overrides, deadline)
        assert_eq(deadline, 1750)
        local job = start(id, overrides, deadline)
        jobs[#jobs + 1] = job
        return job
      end },
      { ffi_explore, "explore_reconfigure_poll", function(job)
        polled[job] = true
        if release then return poll(job) end
      end },
    }, function()
      state.reconfigure_plan(view)
      local old = assert(view.poll_handle)
      local function updating()
        return vim.tbl_contains(vim.api.nvim_buf_get_lines(view.list_buf, 0, -1, false), "Updating plan…")
      end
      assert_true(updating())
      assert_true(vim.wait(1000, function() return polled[jobs[1]] end))
      state.reconfigure_plan(view)
      assert_true(old.cancelled)
      -- Let the new job finish while the editor has moved ahead of CursorMoved.
      helpers.feed("l")
      release = true
      vim.wait(70)
      assert_true(not polled[jobs[2]], "installation must wait for the live cursor")
      assert_eq(vim.api.nvim_win_get_cursor(view.scratch.win), { 1, 1 })
      explore_helpers.trigger_cursor_moved(buf)
      vim.fn.winrestview({ curswant = 31 })
      assert_true(vim.wait(1000, function() return view.poll_handle.done end))
      assert_eq(vim.fn.winsaveview().curswant, 31)
      assert_true(not updating())
      assert_eq(explore.status().seq, "l")
      assert_true(explore.status().can_undo)
      state.reconfigure_plan(view)
      local closing = assert(view.poll_handle)
      explore.cancel()
      assert_true(closing.cancelled)
      assert_error(function() poll(jobs[3]) end, "job_id")
    end)
  end)
end)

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

  vim.cmd("silent! tabfirst | silent! tabonly")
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

test("Explore replaces stale screen-line recommendations after its scratch pane resizes", function()
  local state = require("vimficiency.explore.state")
  local lines = { string.rep("a", 60) }
  local result = helpers.fake_result({
    lines = lines, goal_lines = lines, start_row = 0, start_col = 2, end_row = 0, end_col = 12,
    user_seq = "10l", user_typed = "10l",
  })
  explore_helpers.open_flow("resize-screen", result, function(buf)
    local view = registry.current()
    local win = view.scratch.win
    view.recommendation_count = 12
    view.recommendation_sort = "distance"
    vim.cmd("setlocal wrap nolinebreak nobreakindent showbreak= nonumber norelativenumber foldcolumn=0 signcolumn=no nofoldenable conceallevel=0 nolist virtualedit=")
    vim.cmd("vertical resize 10")
    vim.cmd("redraw!")
    state.check_screen(view)
    explore_helpers.wait_for("a resized pane installs a new menu", function()
      return view.screen and view.screen.wrap and view.screen.first_width == 10 and not view.screen_pending
        and #view.recommendations > 0
    end)
    local motion = explore_helpers.first_recommendation_in_phase("Navigate", function(r) return r.text == "gj" end)
    helpers.feed(motion.text)
    assert_eq(vim.api.nvim_win_get_cursor(win), { motion.landing.row + 1, motion.landing.col })
    explore_helpers.trigger_cursor_moved(buf)
    assert_true(explore.status().is_completed)
    assert_eq(view.recommendations, {})
  end)
end)
