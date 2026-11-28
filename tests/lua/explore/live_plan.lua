local explore = require("vimficiency.ffi.explore")
local optimizer = require("vimficiency.ffi.optimizer")

local function open(initial, goal, overrides)
  local request = assert(optimizer.build_search_request({
    initial_lines = initial, goal_lines = goal, start_row = 0, start_col = 0, end_row = 0, end_col = 0,
    window_height = 24, scroll_amount = 12, user_seq = "", user_typed = "",
  }, 0, 100))
  request.optimizer_overrides = overrides or ""
  local job = explore.explore_start_async(request, 0)
  local view
  assert_true(vim.wait(5000, function()
    view = explore.explore_poll(job)
    return view ~= nil
  end, 5))
  return assert(view)
end

test("explore: open and reconfigure reject a plan over the storage limit", function()
  local myers = "composition:diffAlgorithm=1\nshared:maxNodesPopped=10"
  local function buffers(n) return { ("A    "):rep(n) }, { ("B    "):rep(n) } end
  local initial, goal = buffers(16)
  local view = open(initial, goal, myers)
  assert_eq(explore.explore_state(view).total_edits, 16)
  explore.explore_destroy(view)

  initial, goal = buffers(17)
  local err = "at most 16 planned edits"
  assert_error(function() open(initial, goal, myers) end, err)
  view = open(initial, goal, "shared:maxNodesPopped=10")
  local before = explore.explore_state(view)
  assert_eq(before.total_edits, 1)
  assert_error(function() explore.explore_reconfigure_plan(view, myers) end, err)
  assert_eq(explore.explore_state(view), before)
  explore.explore_destroy(view)
end)

test("explore: a recommended intermediate join accepts the actual Neovim snapshot", function()
  local initial = { "a", "b" }
  local view = open(initial, { "a b!" })
  local recs = explore.explore_recommendations(view, 20, "", "effort")
  local recommended = {}
  for _, rec in ipairs(recs) do recommended[rec.text] = true end
  assert_true(recommended.J)
  require("_helpers").new_buf(initial)
  vim.cmd("normal! gg0J")
  local lines = vim.api.nvim_buf_get_lines(0, 0, -1, false)
  local cursor = vim.api.nvim_win_get_cursor(0)
  assert_eq(explore.explore_accept_snapshot(view, lines, cursor[1] - 1, cursor[2], "J", false).outcome,
    "applied")
  assert_eq(explore.explore_current_lines(view), lines)
  assert_eq(explore.explore_state(view).seq, "J")
  assert_eq(explore.explore_undo(view).outcome, "applied")
  assert_eq(explore.explore_current_lines(view), initial)
  explore.explore_destroy(view)
end)

test("explore: restoring the pre-edit text after a partial deletion syncs the view", function()
  local view = open({ "X" }, { "m" })
  assert_eq(explore.explore_accept_snapshot(view, { "" }, 0, 0, "x", false).outcome, "applied")
  assert_eq(explore.explore_accept_snapshot(view, { "X" }, 0, 0, "p", false).outcome, "applied")
  assert_eq(explore.explore_current_lines(view), { "X" })
  assert_eq(explore.explore_state(view).seq, "xp")
  explore.explore_destroy(view)
end)
