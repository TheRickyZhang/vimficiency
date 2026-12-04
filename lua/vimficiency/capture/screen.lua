local M = {}
local v = vim.api
local checked_radius = 64

---@class VF.ScreenLayout
---@field wrap boolean
---@field first_width integer
---@field continuation_width integer
---@field tabstop integer
---@field checked_radius? integer

---@param buf integer
---@param win integer
---@param row integer 0-indexed
---@return VF.ScreenLayout?
function M.capture(buf, win, row)
  local wo, bo = vim.wo[win], vim.bo[buf]
  local virtualedit = wo.virtualedit
  if wo.linebreak or wo.breakindent or wo.list or wo.diff or wo.rightleft or wo.conceallevel ~= 0
      or wo.statuscolumn ~= "" or bo.vartabstop ~= "" or (virtualedit ~= "" and virtualedit ~= "NONE")
      or (wo.showbreak ~= "" and wo.showbreak ~= "NONE") then return end

  local info = vim.fn.getwininfo(win)[1]
  local first = info.width - info.textoff
  if first <= 0 then return end
  local height = v.nvim_buf_line_count(buf)
  local continuation = first
  if (wo.number or wo.relativenumber) and vim.o.cpoptions:find("n", 1, true) then
    if wo.signcolumn == "number" then return end
    local largest = wo.number and height or info.height
    local number_width = math.max(wo.numberwidth, #tostring(largest) + 1)
    continuation = first + math.min(info.textoff, number_width)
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
  return {
    wrap = wo.wrap, first_width = first, continuation_width = continuation, tabstop = bo.tabstop,
    checked_radius = (lo > 0 or hi < height - 1) and checked_radius or nil,
  }
end

return M
