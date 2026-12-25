local M = {}
local v = vim.api
local checked_radius = 64

---@class VF.ScreenLayout
---@field wrap boolean
---@field first_width integer
---@field continuation_width integer
---@field tabstop integer  0 when a tab's cells do not follow fixed stops
---@field list boolean
---@field uneven_rows boolean  an option moves where the rows of a wrapped line begin
---@field checked_radius? integer

---@param buf integer
---@param win integer
---@param row integer 0-indexed
---@return VF.ScreenLayout?
function M.capture(buf, win, row)
  local wo, bo = vim.wo[win], vim.bo[buf]
  local virtualedit = "," .. wo.virtualedit .. ","
  if virtualedit:find(",all,", 1, true) or virtualedit:find(",onemore,", 1, true) then return end
  -- Neovim wraps a line at its extmark-concealed width, which is not captured. Without n in
  -- 'concealcursor' the cursor line is revealed, and gj and gk only measure the cursor line.
  if wo.wrap and wo.conceallevel ~= 0 and wo.concealcursor:find("n", 1, true) then return end

  local info = vim.fn.getwininfo(win)[1]
  local first = info.width - info.textoff
  if first <= 0 then return end
  local height = v.nvim_buf_line_count(buf)
  local continuation = first
  if vim.o.cpoptions:find("n", 1, true) then
    -- How many of a status column's cells wrapped text takes over is not exposed.
    if wo.statuscolumn ~= "" then return end
    if wo.number or wo.relativenumber then
      local largest = wo.number and height or info.height
      local number_width = math.max(wo.numberwidth, #tostring(largest) + 1)
      -- A sign widens a number column narrower than itself.
      if wo.signcolumn == "number" and number_width < 3 then return end
      continuation = first + math.min(info.textoff, number_width)
    end
  end

  local lo, hi = math.max(0, row - checked_radius), math.min(height - 1, row + checked_radius)
  -- Overlay and end-of-line annotations do not enter nv_screengo's virtual columns.
  local marks = v.nvim_buf_get_extmarks(buf, -1, { lo, 0 }, { hi, -1 },
    { type = "virt_text", details = true, limit = 65 })
  if #marks == 65 then return end
  for _, mark in ipairs(marks) do
    if mark[4].virt_text_pos == "inline" then return end
  end
  if wo.foldenable then
    local folded = v.nvim_win_call(win, function()
      for line = lo + 1, hi + 1 do
        if vim.fn.foldclosed(line) ~= -1 then return true end
      end
      return false
    end)
    if folded then return end
  end
  -- Without a tab listchar, 'list' draws a tab as ^I.
  local fixed_tabs = bo.vartabstop == "" and (not wo.list or ("," .. wo.listchars):find(",tab:", 1, true) ~= nil)
  return {
    wrap = wo.wrap, first_width = first, continuation_width = continuation,
    tabstop = fixed_tabs and bo.tabstop or 0, list = wo.list,
    uneven_rows = wo.wrap and (wo.linebreak or wo.breakindent or (wo.showbreak ~= "" and wo.showbreak ~= "NONE")),
    checked_radius = (lo > 0 or hi < height - 1) and checked_radius or nil,
  }
end

--- The layout two captures share. Only the rows each capture checked may differ.
---@param a VF.ScreenLayout?
---@param b VF.ScreenLayout?
---@return VF.ScreenLayout?
function M.shared(a, b)
  if not a or not b then return nil end
  local radius = a.checked_radius or b.checked_radius
  local shared = vim.tbl_extend("force", a, { checked_radius = radius })
  if vim.deep_equal(shared, vim.tbl_extend("force", b, { checked_radius = radius })) then return shared end
end

return M
