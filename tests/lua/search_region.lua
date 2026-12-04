local ffi_optimizer = require("vimficiency.ffi.optimizer")

---@param overrides table
---@return VF.Optimizer.SessionSpan
local function span(overrides)
  return vim.tbl_extend("force", {
    initial_lines = { "a" },
    goal_lines = { "a" },
    start_row = 0,
    start_col = 0,
    end_row = 0,
    end_col = 0,
    window_height = 40,
    scroll_amount = 20,
    user_seq = "",
  }, overrides)
end

local NINE = { "a", "b", "c", "d", "e", "f", "g", "h", "i" }

test("build_search_request: cuts to the cursor span when buffers are equal", function()
  local request = assert(ffi_optimizer.build_search_request(span({
    initial_lines = NINE,
    goal_lines = NINE,
    start_row = 5,
    start_col = 1,
    end_row = 7,
  }), 2, 500))

  assert_eq(request.initial_lines, { "d", "e", "f", "g", "h", "i" })
  assert_eq(request.goal_lines, { "d", "e", "f", "g", "h", "i" })
  assert_eq(request.query, { nav_only = true, query_size = 3 })
  assert_eq(request.start_row, 2)
  assert_eq(request.start_col, 1)
  assert_eq(request.end_row, 4)
  assert_eq(request.has_lines_above, true)
  assert_eq(request.has_lines_below, false)
  assert_eq(request.window_height, 40)
  assert_eq(request.scroll_amount, 20)
end)

test("build_search_request: expands to cover changed lines outside the cursor span", function()
  local goal = vim.list_extend({}, NINE)
  goal[2] = "changed"
  local request = assert(ffi_optimizer.build_search_request(span({
    initial_lines = NINE,
    goal_lines = goal,
    start_row = 6,
    end_row = 7,
  }), 0, 500))

  assert_eq(request.initial_lines, { "b", "c", "d", "e", "f", "g", "h" })
  assert_eq(request.query, { nav_only = false, query_size = 13 })
  assert_eq(request.goal_lines[1], "changed")
  assert_eq(request.start_row, 5)
  assert_eq(request.has_lines_above, true)
  assert_eq(request.has_lines_below, true)
end)

test("build_search_request: keeps rows only the longer buffer has", function()
  local request = assert(ffi_optimizer.build_search_request(span({
    goal_lines = { "a", "" },
  }), 0, 500))

  assert_eq(request.initial_lines, { "a" })
  assert_eq(request.goal_lines, { "a", "" })
  assert_eq(request.query, { nav_only = false, query_size = 2 })
  assert_eq(request.has_lines_above, false)
  assert_eq(request.has_lines_below, false)
end)

test("an excursion expands the submitted slice and counts toward the size limit", function()
  local input = span({
    initial_lines = NINE, goal_lines = NINE, start_row = 4, end_row = 4,
    untouched_above = 1, untouched_below = 2,
  })
  local request = assert(ffi_optimizer.build_search_request(input, 1, 7))
  assert_eq(request.initial_lines, { "a", "b", "c", "d", "e", "f", "g", "h" })
  assert_eq(request.goal_lines, request.initial_lines)
  local skipped, reason = ffi_optimizer.build_search_request(input, 1, 6)
  assert_eq(skipped, nil)
  assert_match(reason, "MAX_SEARCH_LINES")
end)

test("build_search_request: preserves resolved commands and physical keys separately", function()
  local request = assert(ffi_optimizer.build_search_request(span({
    initial_lines = NINE,
    goal_lines = NINE,
    end_row = 1,
    user_seq = "gjigjgk<Esc>",
    user_typed = "jigjgk<Esc>",
  }), 0, 500))

  assert_eq(request.user_seq, "gjigjgk<Esc>")
  assert_eq(request.user_typed, "jigjgk<Esc>")
end)

test("build_search_request: refuses a region taller than max_search_lines", function()
  local request, reason = ffi_optimizer.build_search_request(span({
    initial_lines = NINE,
    goal_lines = NINE,
    end_row = 8,
  }), 0, 4)

  assert_eq(request, nil)
  assert_eq(reason, "padded row distance 8 exceeds MAX_SEARCH_LINES (4)")
end)

test("build_search_request retains a checked screen and the original signed desired column", function()
  local screen = { wrap = true, first_width = 6, continuation_width = 10, tabstop = 4, checked_radius = 2 }
  local function build(fields)
    return assert(ffi_optimizer.build_search_request(span(vim.tbl_extend("force", {
      initial_lines = NINE, goal_lines = NINE, start_row = 2, end_row = 3,
      screen = screen, start_curswant = -3,
    }, fields)), 0, 500))
  end
  local built = build({})
  assert_eq(built.screen.first_width, 6)
  assert_eq(built.screen.continuation_width, 10)
  assert_eq(built.start_curswant, -3)
  for _, fields in ipairs({
    { end_row = 7 }, { initial_lines = { "a\tb" }, goal_lines = { "x" }, start_row = 0, end_row = 0 },
    { initial_lines = { "界" }, goal_lines = { "界" }, start_row = 0, end_row = 0 },
  }) do
    local unknown = build(fields)
    assert_eq(unknown.screen, nil)
    assert_eq(unknown.start_curswant, nil)
  end
end)
