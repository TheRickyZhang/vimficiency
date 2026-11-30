local ffi_sequence = require("vimficiency.ffi.sequence")

local M = {}

--- Tokenize a sequence for animation. Returns kinded tokens; consumers use
--- `.text` for feeding nvim and `.kind` for modal behavior.
---@param seq string
---@return VF.Sequence.Token[] tokens
function M.for_animation(seq)
  local tokens, err = ffi_sequence.tokenize_sequence(seq, true)
  if err then
    local movements, movement_error = ffi_sequence.tokenize_movements(seq)
    if movement_error then return { { text = seq, kind = "unavailable", error = err } } end
    tokens = movements
  end
  local steps = {}
  for _, token in ipairs(tokens) do
    local step = steps[#steps]
    if step and step.parts and (token.kind == "typed" or token.kind == "escape")
        and step.parts[#step.parts].kind ~= "escape" then
      table.insert(step.parts, token)
      step.text = step.text .. token.text
    elseif token.kind == "change" then
      table.insert(steps, { text = token.text, kind = token.kind, parts = { token } })
    else
      table.insert(steps, token)
    end
  end
  return steps
end

return M
