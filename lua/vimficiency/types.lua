-- Shared LuaLS annotations for cross-module Vimficiency records.

--- `len` is a `size_t` cdata, so `tonumber` it.
---@class VF.C.ByteSlice
---@field data ffi.cdata*
---@field len ffi.cdata*

---@class VF.QueryShape
---@field nav_only boolean
---@field query_size integer

--- One search problem for analyze or explore-start: `vf.search.SearchRequest`
--- (src/LuaExports/proto/search.proto). Rows/cols are 0-indexed and relative to
--- the slice.
---@class VF.SearchRequest
---@field query? VF.QueryShape
---@field initial_lines string[]
---@field goal_lines string[]
---@field start_row integer
---@field start_col integer
---@field end_row integer
---@field end_col integer
---@field has_lines_above boolean
---@field has_lines_below boolean
---@field window_height integer
---@field indent? VF.IndentOptions
---@field screen? VF.ScreenLayout
---@field start_curswant? integer
---@field scroll_amount integer
---@field user_seq string                   # Resolved keys; bound the search
---@field user_typed? string                # Pressed keys; cost the user. Only analyze reads them
---@field optimizer_overrides string        # `ffi/optimizer.encode_optimizer_overrides` output; "" for none

---@class VF.Optimizer.Result
---@field seq string
---@field cost number

--- Half-open [begin, end) span over a buffer, 0-indexed.
---@class VF.Diff.Span
---@field begin_row integer
---@field begin_col integer
---@field end_row integer
---@field end_col integer

--- One character-level change region: the initial-side (deleted) span and the
--- goal-side (inserted) span. Either may be empty (pure insertion/deletion).
---@class VF.Diff.Region
---@field init VF.Diff.Span
---@field goal VF.Diff.Span

---@class VF.OptimizerOverrides
---@field shared? table<string, number|integer|boolean>
---@field nav? table<string, number|integer|boolean>
---@field transform? table<string, number|integer|boolean>
---@field composition? table<string, number|integer|boolean>

---@class VF.Sequence.InsertPart
---@field correction boolean
---@field fold? string
---@field text string
---@field literal boolean
---@field label? [string, string]
---@field first_step? integer

---@class VF.Sequence.Token
---@field command_count? integer
---@field insert_parts? VF.Sequence.InsertPart[]
---@field recorded_parts? VF.Sequence.Token[]
---@field parts? VF.Sequence.Token[]
---@field text string
---@field kind "movement"|"delete"|"change"|"visual"|"typed"|"escape"|"unavailable"|"recorded"
---@field error? string
---@field index integer?
---@field hl string?

---@class VF.Position
---@field row integer
---@field col integer

---@class VF.Range
---@field begin_pos VF.Position
---@field end_pos VF.Position

return {}
