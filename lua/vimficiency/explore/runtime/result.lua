local M = {}
local v = vim.api

---@param result VF.Session.Result
---@param win integer
---@return VF.ScreenLayout?
function M.screen(result, win)
  local buf = v.nvim_win_get_buf(win)
  local row = math.min(result.start_row, v.nvim_buf_line_count(buf) - 1)
  local screen = require("vimficiency.capture.screen").capture(buf, win, row)
  if screen and screen.checked_radius then
    if math.max(#result.lines, #result.goal_lines) - 1 > screen.checked_radius then return end
    screen.checked_radius = nil
  end
  return screen
end

---@param result VF.Session.Result
---@param source_win integer
---@param optimizer_overrides string
---@return VF.SearchRequest
function M.search_request(result, source_win, optimizer_overrides)
  return {
    initial_lines = result.lines,
    goal_lines = result.goal_lines,
    screen = M.screen(result, source_win),
    start_curswant = result.start_curswant,
    start_row = result.start_row,
    start_col = result.start_col,
    end_row = result.end_row,
    end_col = result.end_col,
    has_lines_above = result.has_lines_above,
    has_lines_below = result.has_lines_below,
    window_height = v.nvim_win_get_height(source_win),
    scroll_amount = v.nvim_get_option_value("scroll", { win = source_win }),
    indent = result.indent or require("vimficiency.indent").capture(v.nvim_win_get_buf(source_win)),
    user_seq = result.user_seq,
    user_typed = result.user_typed or result.user_seq,
    optimizer_overrides = optimizer_overrides,
  }
end

return M
