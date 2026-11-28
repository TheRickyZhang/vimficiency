local M = {}

---@class VF.Explore.InsertContinuationChunk
---@field kind "key"|"literal"
---@field text string

---@class VF.Explore.InsertContinuation
---@field chunks VF.Explore.InsertContinuationChunk[]
---@field typed string
---@field correct_prefix string
---@field literal_suffix string
---@field backspace_count integer
---@field is_complete boolean

local function common_prefix_len(a, b)
  local limit = math.min(#a, #b)
  local len = 0
  while len < limit and a:sub(len + 1, len + 1) == b:sub(len + 1, len + 1) do
    len = len + 1
  end
  local byteidx = vim.o.delcombine and vim.fn.byteidxcomp or vim.fn.byteidx
  local function boundary(text)
    if len == #text then return len end
    text = text:gsub("%z", "\n")
    return byteidx(text, vim.fn.charidx(text, len, vim.o.delcombine))
  end
  return math.min(boundary(a), boundary(b))
end

---@return VF.Explore.InsertContinuation
function M.empty()
  return {
    chunks = {},
    typed = "",
    correct_prefix = "",
    literal_suffix = "",
    backspace_count = 0,
    is_complete = true,
  }
end

---@param literal_target string
---@param typed_so_far string
---@return VF.Explore.InsertContinuation
function M.plan(literal_target, typed_so_far)
  -- Vimscript string functions represent an embedded NUL in a buffer line as NL.
  local typed_chars = typed_so_far:gsub("%z", "\n")
  local prefix_len = common_prefix_len(literal_target, typed_so_far)
  local backspace_count = vim.fn.strchars(typed_chars:sub(prefix_len + 1), not vim.o.delcombine)
  local literal_suffix = literal_target:sub(prefix_len + 1)
  local chunks = {}
  for _ = 1, backspace_count do
    chunks[#chunks + 1] = { kind = "key", text = "<BS>" }
  end
  if literal_suffix ~= "" then
    chunks[#chunks + 1] = { kind = "literal", text = literal_suffix }
  end

  return {
    chunks = chunks,
    typed = typed_so_far,
    correct_prefix = typed_so_far:sub(1, prefix_len),
    literal_suffix = literal_suffix,
    backspace_count = backspace_count,
    is_complete = #chunks == 0,
  }
end

return M
