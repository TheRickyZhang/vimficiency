local max = math.max
local min = math.min

local tokenize = require("vimficiency.simulate.tokenize")
local ffi_sequence = require("vimficiency.ffi.sequence")
local history = require("vimficiency.capture.buffer_history")

local M = {}

local subscript = { "₀", "₁", "₂", "₃", "₄", "₅", "₆", "₇", "₈", "₉" }

---@class VF.Replay.LayoutSlot
---@field is_user boolean
---@field default_rank integer

---@alias VF.Replay.PoolRankKey "user" | integer

---@param n integer
---@return string
local function subscripted(n)
  return (tostring(n):gsub("%d", function(d) return subscript[tonumber(d) + 1] end))
end

--- One token per recorded step, labeled with its pressed keys. A step that
--- tokenizes carries its parts, with the Insert folds marked as corrections.
---@param recording VF.Replay.Recording
---@return VF.Sequence.Token[]
function M.recorded_tokens(recording)
  local tokens = {}
  local before_mode = recording.mode
  local previous_command_end = 0
  for i, step in ipairs(recording.steps) do
    tokens[i] = { text = step.typed or step.keys, kind = "recorded" }
    if step.command_end and previous_command_end then
      tokens[i].command_count = step.command_end - previous_command_end
    end
    previous_command_end = step.command_end
    if before_mode == "n" or before_mode == "" or (step.fold_offsets and #step.fold_offsets > 0) then
      local parts, err = ffi_sequence.tokenize_sequence(tokens[i].text, before_mode == "n",
        step.typed and step.keys or nil, step.fold_offsets)
      if not err then
        local text = {}
        for _, part in ipairs(parts) do text[#text + 1] = part.text end
        if table.concat(text) == tokens[i].text then tokens[i].recorded_parts = parts end
      end
    end
    before_mode = step.mode
  end
  return tokens
end

--- Numbers the entries' folds and inserted text, in order. Each gets the spans
--- it marks: `folds`, and `inserts` with the first of each text. Equal text
--- shares a number across entries.
---@param entries { tokens: VF.Sequence.Token[], inserts?: VF.Sequence.InsertPart[], folds?: VF.Sequence.InsertPart[] }[]
function M.label(entries)
  local by_text, next_label, next_fold = {}, 1, 1
  for _, entry in ipairs(entries) do
    entry.inserts, entry.folds = {}, {}
    local seen = {}
    for step_index, token in ipairs(entry.tokens) do
      for _, part in ipairs(token.recorded_parts or token.parts or {}) do
        for _, span in ipairs(part.insert_parts or {}) do
          if span.correction then
            span.fold = "↶" .. subscripted(next_fold)
            span.first_step = step_index
            entry.folds[#entry.folds + 1] = span
            next_fold = next_fold + 1
          elseif span.literal and vim.fn.strchars(span.text) > 2 then
            if not by_text[span.text] then
              local lowered = subscripted(next_label)
              by_text[span.text] = { "◆" .. lowered, "◇" .. lowered }
              if next_label == 31 then
                vim.notify("vimfy: this View contains more than 30 distinct insert labels", vim.log.levels.WARN)
              end
              next_label = next_label + 1
            end
            span.label = by_text[span.text]
            if not seen[span.text] then
              span.first_step = step_index
              entry.inserts[#entry.inserts + 1] = span
              seen[span.text] = true
            end
          end
        end
      end
    end
  end
end

--- The label each inserted text shows: ◆ when more than one of `entries` has
--- it, else ◇.
---@param entries VF.Replay.PoolEntry[]
---@return table<string, string>
function M.insert_labels(entries)
  local labels = {}
  for _, entry in ipairs(entries) do
    for _, span in ipairs(entry.inserts) do
      local pair = assert(span.label)
      labels[span.text] = labels[span.text] and pair[1] or pair[2]
    end
  end
  return labels
end

---@param pool_arg VF.Replay.PoolArg
---@param initial_lines string[]
---@return VF.Replay.Pool
function M.build(pool_arg, initial_lines)
  local pool = { user = nil, user_is_top = false, suggestions = {} }
  if pool_arg.user then
    local recording = pool_arg.user.recording
    local lines = initial_lines
    local states = { { lines = lines, cursor = { recording.row + 1, recording.col }, mode = recording.mode } }
    local tokens = M.recorded_tokens(recording)
    local keys = {}
    for i, step in ipairs(recording.steps) do
      if #step.deltas > 0 then
        lines = vim.list_slice(lines)
        for _, delta in ipairs(step.deltas) do
          history.splice(lines, delta.first, delta.old_count, delta.lines)
        end
      end
      states[i + 1] = { lines = lines, cursor = { step.row + 1, step.col }, mode = step.mode }
      keys[i] = step.keys
    end
    local top = pool_arg.suggestions[1]
    pool.user_is_top = top ~= nil and top.seq ~= "" and top.seq == table.concat(keys)
    pool.user = { tokens = tokens, cost = pool_arg.user.cost, states = states }
  end
  for i, sug in ipairs(pool_arg.suggestions or {}) do
    pool.suggestions[i] = {
      tokens = tokenize.for_animation(sug.seq),
      cost = sug.cost,
      states = nil,
    }
  end
  local entries = pool.user and { pool.user } or {}
  vim.list_extend(entries, pool.suggestions)
  M.label(entries)
  return pool
end

---@param pool VF.Replay.Pool
---@param key VF.Replay.PoolRankKey
---@return VF.Replay.PoolEntry?
function M.entry_by_rank(pool, key)
  if key == "user" then return pool.user end
  return pool.suggestions[key]
end

---@param pool VF.Replay.Pool
---@return integer window_count
---@return boolean include_user
---@return integer requested_count
function M.effective_layout(pool)
  local settings = require("vimficiency.simulate.settings").get_settings()
  local include_user = pool.user ~= nil and (settings.include_user_sequence or #pool.suggestions == 0)
  local requested_count = max(1, min(4, settings.window_count))
  local window_count = requested_count
  local suggestion_slots = window_count - (include_user and 1 or 0)
  local total_suggestions = #pool.suggestions
  if suggestion_slots > total_suggestions then
    suggestion_slots = total_suggestions
    window_count = suggestion_slots + (include_user and 1 or 0)
  end
  if window_count < 1 then window_count = 1 end
  return window_count, include_user, requested_count
end

---@param pool VF.Replay.Pool
---@return VF.Replay.LayoutSlot[]
function M.layout_plan(pool)
  local window_count, include_user = M.effective_layout(pool)
  local plan = {}
  if include_user then
    plan[#plan + 1] = { is_user = true, default_rank = 0 }
  end
  local suggestion_slots = window_count - (include_user and 1 or 0)
  for rank = 1, suggestion_slots do
    plan[#plan + 1] = { is_user = false, default_rank = rank }
  end
  return plan
end

---@param plan VF.Replay.LayoutSlot[]
---@return VF.Replay.PoolRankKey[]
function M.ranks_for_plan(plan)
  local ranks = {}
  for _, slot in ipairs(plan) do
    ranks[#ranks + 1] = slot.is_user and "user" or slot.default_rank
  end
  return ranks
end

return M
