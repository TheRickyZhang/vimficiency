local history = require("vimficiency.capture.buffer_history")

---@class VF.Replay.Delta
---@field first integer
---@field old_count integer
---@field lines string[]

---@class VF.Replay.Position
---@field row integer
---@field col integer
---@field mode string

---@class VF.Replay.Step : VF.Replay.Position
---@field keys string
---@field typed? string   # Pressed keys when available and different from the resolved keys
---@field fold_offsets? integer[]   # Half-open byte pairs in the displayed keys
---@field command_end? integer   # The commands through this step, each step one tick of them; unset in older saves
---@field deltas VF.Replay.Delta[]

---@class VF.Replay.Recording : VF.Replay.Position
---@field steps VF.Replay.Step[]

---@class (exact) VF.Capture.Recording
---@field capture fun(active: VF.Session.Active, atoms: VF.Atom[], initial: string[], final: VF.BufferState|VF.Session.CompletedEndState): VF.Replay.Recording, integer, integer
---@field localize fun(recording: VF.Replay.Recording, above: integer)
---@field endpoints fun(result: VF.Session.Viewable): VF.Replay.Recording
local M = {}

function M.localize(recording, above)
  if above == 0 then return end
  recording.row = recording.row - above
  for _, step in ipairs(recording.steps) do
    step.row = step.row - above
    for i, delta in ipairs(step.deltas) do
      step.deltas[i] = { first = delta.first - above, old_count = delta.old_count, lines = delta.lines }
    end
  end
end

function M.capture(active, atoms, initial, final)
  local start = active.start_state
  local recording = { row = start.row, col = start.col, mode = start.mode, steps = {} }
  local steps = recording.steps
  local height = #initial
  local above, below = start.row, height - start.row - 1
  local fold_offsets, typed_bytes = nil, 0
  local function collect(atom)
    for _, offset in ipairs(atom.fold_offsets or {}) do
      fold_offsets = fold_offsets or {}
      fold_offsets[#fold_offsets + 1] = typed_bytes + offset
    end
    typed_bytes = typed_bytes + #(atom.typed or "")
  end
  local function append(keys, typed, command_end, view, deltas)
    for _, delta in ipairs(deltas) do
      above = math.min(above, delta.first)
      below = math.min(below, height - delta.first - delta.old_count)
      height = height + #delta.lines - delta.old_count
    end
    above = math.min(above, view.row)
    below = math.min(below, height - view.row - 1)
    steps[#steps + 1] = { keys = keys, typed = typed ~= "" and typed ~= keys and typed or nil,
      fold_offsets = fold_offsets, command_end = command_end, row = view.row, col = view.col, mode = view.mode, deltas = deltas }
    fold_offsets, typed_bytes = nil, 0
  end
  local seq = active.start_seq
  if seq then
    local final_seq = final.seq or history.mark(active.buf)
    local keys, typed = {}, {}
    local first = 1
    for i, atom in ipairs(atoms) do
      collect(atom)
      keys[#keys + 1] = atom.keys
      typed[#typed + 1] = atom.typed
      local next_atom = atoms[i + 1]
      if not next_atom or not atom.tick or atom.tick ~= next_atom.tick then
        local mark = assert(atom.mark)
        local deltas, min_height = history.changes(active.buf, seq, mark.seq)
        min_height = math.min(min_height, height)
        append(table.concat(keys), table.concat(typed), i, mark.view, deltas)
        for j = first, i do
          for _, row in ipairs(atoms[j].visited_rows or {}) do
            above = math.min(above, row)
            below = math.min(below, math.max(0, min_height - row - 1))
          end
        end
        seq, keys, typed = mark.seq, {}, {}
        first = i + 1
      end
    end
    local last = steps[#steps] or start
    if final_seq ~= seq or last.row ~= final.row or last.col ~= final.col or last.mode ~= final.mode then
      append("", "", #atoms, final, history.changes(active.buf, seq, final_seq))
    end
  else
    local keys, typed = {}, {}
    for i, atom in ipairs(atoms) do
      collect(atom)
      keys[i], typed[i] = atom.keys, atom.typed
    end
    append(table.concat(keys), table.concat(typed), #atoms, final, { history.difference(initial, final.lines) })
  end
  return recording, above, below
end

function M.endpoints(result)
  return {
    row = result.start_row, col = result.start_col, mode = "",
    steps = { {
      keys = result.user_seq, typed = result.user_typed ~= "" and result.user_typed or nil,
      row = result.end_row, col = result.end_col, mode = "",
      deltas = { { first = 0, old_count = #result.lines, lines = result.goal_lines } },
    } },
  }
end

return M
