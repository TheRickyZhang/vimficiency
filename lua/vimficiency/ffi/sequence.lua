local core = require("vimficiency.ffi.core")

local M = {}

local lib = core.lib

---@return VF.Sequence.Token[] tokens
---@return string|nil error
local function tokenize(fn, seq, fold_corrections, resolved_seq, fold_offsets)
  if not seq or seq == "" then return {}, nil end
  local bytes = core.encode("vf.session.SequenceRequest", {
    seq = seq, fold_corrections = fold_corrections, resolved_seq = resolved_seq, fold_offsets = fold_offsets,
  })
  local result, err = core.decode(fn(bytes, #bytes), "vf.session.Tokens")
  return result and result.tokens or {}, err
end

---@param seq string
---@return VF.Sequence.Token[] tokens
---@return string|nil error
function M.tokenize_movements(seq)
  return tokenize(lib.vf_tokenize_movements, seq)
end

---@param seq string
---@param fold_corrections? boolean
---@param resolved_seq? string
---@param fold_offsets? integer[]
---@return VF.Sequence.Token[] tokens
---@return string|nil error
function M.tokenize_sequence(seq, fold_corrections, resolved_seq, fold_offsets)
  return tokenize(lib.vf_tokenize_sequence, seq, fold_corrections, resolved_seq, fold_offsets)
end

return M
