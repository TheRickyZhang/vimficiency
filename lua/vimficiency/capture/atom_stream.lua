-- CmdAtom-driven capture

-- `##CmdAtom` (Neovim 0.13-dev+) fires once per atomic user action, after the
-- action has run, carrying the resolved post-mapping `keys` alongside the
-- as-typed `lhs`.

-- The event is *deferred*: under fast typeahead every atom for a burst of input
-- arrives back-to-back once control returns to the main loop, by which point the
-- buffer is already at its final state. Subscribers that need pre-action buffer
-- state use the preceding delivery's mark. See `dev/lua/atom-stream.md`.

---@class (exact) VF.AtomStream
---@field add_listener    fun(name: string, listener: fun(atom: VF.Atom, decision: VF.Atom.Decision), recover_skipped_input?: boolean): boolean
---@field remove_listener fun(name: string)
---@field shutdown        fun()
---@field in_live_file_buffer fun(buf: integer, win: integer): boolean
--- Test-only: exercise the decision table without driving real input, and
--- assert that sessions and shutdown detach their listeners.
---@field _classify       fun(atom_type: string, keys_raw: string|nil, keys_norm: string, changed: boolean, moved: boolean): VF.Atom.Decision
---@field _describe_abort fun(atom_type: string, keys_raw: string|nil, keys_norm: string, lhs_norm: string, changed: boolean, moved: boolean): string
---@field _lossy_passthrough fun(keys_raw: string|nil, lhs_norm: string, changed: boolean, moved: boolean, permissive: boolean): boolean
---@field _has_listener   fun(name: string): boolean
local M = {}
local config = require("vimficiency.config")
local ffi_session = require("vimficiency.ffi.session")
local keynorm = require("vimficiency.capture.keynorm")
local insert_folds = require("vimficiency.capture.insert_folds")
local capture_state = require("vimficiency.capture.state")
local util = require("vimficiency.util")

--------------------------------------------------------------------------------
-- Types
--------------------------------------------------------------------------------

--- One completed user action: the replayable keys plus the scope they fired in.
--- The event's other fields (`lhs`, `count`, `changed`, `moved`) are consumed by
--- `classify`, `describe_abort` and `strip_synthetic_count` and not forwarded.
---@class VF.Atom
---@field visited_rows? integer[]   # Extremes of CmdAtom's reported starting rows, including subatoms.
---@field tick? integer
---@field mark? VF.Session.RecallMark
---@field keys         string        # Replayable post-mapping sequence (notation); "" when unavailable. Feed this to the simulator/optimizer.
---@field kind         string        # The event's `type`: operator, insert, motion, normal, visual, jump, scroll, excmd, mouse or mapping.
---@field typed        string        # Physical keys pressed since the previous atom (notation). Cost the user by these; never replay them. Atoms delivered together cannot be told apart, so an earlier one carries the keys of a later one, which gets "".
---@field fold_offsets? integer[]   # Pairs of byte offsets in typed, half-open.
---@field typed_insert string        # Of `typed`, the insert text: keys pressed in an insert that did not end it. `keys` also holds what mappings typed there.
---@field buf          integer       # Buffer the atom fired for (`ev.buf`).
---@field win          integer       # Focused window at atom time.
---@field lossy        boolean       # `keys` is the typed lhs of a Lua callback; its expansion is unknown.
---@field abort_reason string|nil    # Only for "abort": what made the atom unreplayable and what it did, for the user-facing drop notice.

-- What we tag this atom as, informing our decision
---@alias VF.Atom.Decision
---| "record"  # Replayable keys; append to in-scope recordings.
---| "skip"    # Unreplayable but provably inert: neither changed text nor moved the cursor.
---| "abort"   # Unreplayable and had an effect; an in-scope session can no longer be trusted.

---@param atom_type string
---@param keys_raw string|nil
---@param keys_norm string
---@param changed boolean
---@param moved boolean
---@return VF.Atom.Decision
local function classify(atom_type, keys_raw, keys_norm, changed, moved)
  local replayable = keys_raw ~= nil and keys_raw ~= ""
    and atom_type ~= "excmd" and atom_type ~= "mouse" and not keynorm.is_mouse(keys_norm)
  if replayable then return "record" end
  return (changed or moved) and "abort" or "skip"
end

--- Names the unreplayable action and its effect, e.g. "ex command `:m .+1` changed
--- the buffer and moved the cursor" or "Lua mapping `<leader>V` moved the cursor".
---@param atom_type string
---@param keys_raw string|nil
---@param keys_norm string
---@param lhs_norm string
---@param changed boolean
---@param moved boolean
---@return string
local function describe_abort(atom_type, keys_raw, keys_norm, lhs_norm, changed, moved)
  local what
  if atom_type == "excmd" then
    what = "ex command `" .. keys_norm:gsub("<[NC][LR]>$", "") .. "`"
  elseif keynorm.is_mouse(keys_norm) then
    what = "mouse input `" .. keys_norm .. "`"
  elseif keys_raw == nil then
    what = "Lua mapping `" .. lhs_norm .. "` (lossy_mappings = \"warn\" or \"allow\" records its typed keys instead)"
  else
    what = "mapping `" .. lhs_norm .. "` with no replayable key expansion"
  end
  local effect = changed and moved and "changed the buffer and moved the cursor"
    or changed and "changed the buffer"
    or "moved the cursor"
  return what .. " " .. effect
end

--- Whether a Lua-callback atom (`keys == nil`) is recorded under its typed lhs.
--- A no-effect callback stays a skip regardless, so its keys never pollute a recording.
---@param keys_raw string|nil
---@param lhs_norm string
---@param changed boolean
---@param moved boolean
---@param permissive boolean
---@return boolean
local function lossy_passthrough(keys_raw, lhs_norm, changed, moved, permissive)
  return permissive and keys_raw == nil and lhs_norm ~= "" and (changed or moved)
end

--------------------------------------------------------------------------------
-- Listener fan-out
--------------------------------------------------------------------------------

---@type table<string, fun(atom: VF.Atom, decision: VF.Atom.Decision)>
local listener_by_name = {}
local listener_count = 0
local augroup = nil

-- Vim prepends an additional 1 onto commands, which we want to drop for accurate replay and effort
---@param s string
---@param count integer|nil
---@return string
local function strip_synthetic_count(s, count)
  if count == 1 and s:sub(1, 1) == "1" then return s:sub(2) end
  return s
end

--------------------------------------------------------------------------------
-- Pressed keys
--------------------------------------------------------------------------------

local on_key_ns = vim.api.nvim_create_namespace("vimfy_atom_typed")

-- What Neovim read as typed since the last atom, in order: `vim.on_key`'s
-- `typed`, plus what plugins read themselves with getchar(), which on_key never
-- sees. Keys a plugin fed as typed are read again, so they are kept as `fed`.
-- `insert` is whether a press is insert text (`VF.Atom.typed_insert`).
---@alias VF.AtomStream.Input { keys: string, fed: boolean, insert: boolean }
---@type VF.AtomStream.Input[]
local inputs = {}
local any_fed = false
local pressed_bytes = 0
-- The latest press that may be insert text, until the mode after it is seen.
---@type VF.AtomStream.Input|nil
local unsettled = nil
-- Whether the latest mapping ran in Visual mode. Atoms are deferred; `on_key` is not.
local last_mapping_in_visual = false

local function reset_pressed()
  inputs, any_fed, unsettled, pressed_bytes = {}, false, nil, 0
  return insert_folds.take()
end

---@param raw string
---@param fed boolean
---@return VF.AtomStream.Input|nil
local function add_input(raw, fed)
  local keys = keynorm.without_mouse(keynorm.normalize(raw))
  if keys == "" then return end
  local input = { keys = keys, fed = fed, insert = false }
  pressed_bytes = pressed_bytes + #keys
  inputs[#inputs + 1] = input
  any_fed = any_fed or fed
  return input
end

-- A key read here can become text: Insert, Replace, or Select, where a
-- printable key replaces the selection and starts an insert.
---@param mode string  `nvim_get_mode().mode`
---@return boolean
local function reads_text(mode)
  local lead = mode:sub(1, 1)
  return capture_state.is_insert_mode(mode) or lead == "s" or lead == "S" or lead == "\19"
end

-- The insert has not ended: Insert, Replace, or the one command `<C-o>` lends.
---@param mode string  `nvim_get_mode().mode`
---@return boolean
local function inserting(mode)
  return capture_state.is_insert_mode(mode) or mode:sub(1, 2) == "ni"
end

-- A press is insert text when Neovim is still inserting once it has run.
local function settle()
  if not unsettled then return end
  unsettled.insert = inserting(vim.api.nvim_get_mode().mode)
  unsettled = nil
end

---@param raw string
---@param mode string  the mode Neovim read the key in
local function add_pressed(raw, mode)
  settle()
  local input = add_input(raw, false)
  if input and reads_text(mode) then
    unsettled = input
    -- Runs once the key is handled, so a later exit that no key caused is not
    -- blamed on it. Nothing scheduled runs between keys queued together or
    -- inside a command, which is what the other two `settle` calls are for.
    vim.schedule(function()
      if unsettled == input then settle() end
    end)
  end
end

---@param key string
---@param typed string
local function on_key(key, typed)
  local mode = vim.api.nvim_get_mode().mode
  -- Terminal-mode keys never end in an atom, so they would pile onto the next one.
  if mode == "t" then return end
  if key ~= typed then
    local lead = mode:sub(1, 1)
    last_mapping_in_visual = lead == "v" or lead == "V" or lead == "\22"
  end
  if typed ~= "" then add_pressed(typed, mode) end
end

---@class VF.AtomStream.InputHooks
---@field record (fun(raw: string, fed: boolean))|nil

-- getchar(1) only peeks; getchar(0) returns 0 or "" when nothing is pending.
---@param hooks VF.AtomStream.InputHooks
local function wrap_getchar(getchar, hooks)
  return function(...)
    local ret = getchar(...)
    local expr = ...
    if hooks.record and expr ~= 1 and expr ~= true and ret ~= 0 and ret ~= "" then
      hooks.record(type(ret) == "number" and vim.fn.nr2char(ret) or ret, false)
    end
    return ret
  end
end

---@param hooks VF.AtomStream.InputHooks
local function wrap_feedkeys(feedkeys, hooks)
  return function(keys, mode, ...)
    if hooks.record and mode and mode:find("t", 1, true) then hooks.record(keys, true) end
    return feedkeys(keys, mode, ...)
  end
end

-- Installed once per Neovim process; another plugin may wrap ours.
---@type VF.AtomStream.InputHooks|nil
local input_hooks = _G.__vimficiency_input_hooks

local function wrap_input_functions()
  if input_hooks then return input_hooks end
  ---@type VF.AtomStream.InputHooks
  local hooks = {}
  vim.fn.getchar = wrap_getchar(vim.fn.getchar, hooks)
  vim.fn.getcharstr = wrap_getchar(vim.fn.getcharstr, hooks)
  vim.fn.feedkeys = wrap_feedkeys(vim.fn.feedkeys, hooks)
  vim.api.nvim_feedkeys = wrap_feedkeys(vim.api.nvim_feedkeys, hooks)
  input_hooks = hooks
  _G.__vimficiency_input_hooks = hooks
  return hooks
end

---@param raw string
---@param fed boolean
local function record_input(raw, fed)
  if fed then
    add_input(raw, true)
  else
    add_pressed(raw, vim.api.nvim_get_mode().mode)
  end
end

--- The keys pressed for the atom being dispatched and, of those, the insert
--- text; forgets them.
---@return string typed
---@return string typed_insert
---@return integer[]? fold_offsets
local function take_pressed()
  settle()
  local taken, fed = inputs, any_fed
  local fold_offsets = reset_pressed()
  if fed then
    local pressed = ffi_session.typed_keys(taken)
    return pressed.typed, pressed.typed_insert, nil
  end
  local typed, typed_insert = {}, {}
  for i, input in ipairs(taken) do
    typed[i] = input.keys
    if input.insert then typed_insert[#typed_insert + 1] = input.keys end
  end
  return table.concat(typed), table.concat(typed_insert), fold_offsets
end

local tick = 0
local tick_open = false

local function visited_rows(data, rows)
  if data.pos and data.pos[1] > 0 then
    local row = data.pos[1] - 1
    rows[1], rows[2] = math.min(rows[1] or row, row), math.max(rows[2] or row, row)
  end
  if data.atoms then
    for _, child in ipairs(data.atoms) do visited_rows(child, rows) end
  end
  return rows
end

local function dispatch(ev)
  local d = ev.data
  local keys_raw = d.keys
  -- An operator over a Lua-mapped motion arrives with keys, unlike the bare
  -- mapping, but they hold the callback and are as lossy as its nil.
  if keys_raw and d.type ~= "excmd" and keynorm.has_callback(keys_raw) then keys_raw = nil end
  local keys_norm = strip_synthetic_count(keynorm.normalize(keys_raw), d.count)
  local changed, moved = d.changed == true, d.moved == true
  -- Neovim reports a mapped move inside a selection twice: alone with nil keys,
  -- then within the Visual atom's keys. The first is a no-op to us.
  if d.type == "mapping" and keys_raw == nil and not changed and last_mapping_in_visual then moved = false end
  local lhs_norm = keynorm.normalize(d.lhs)
  local lossy = lossy_passthrough(keys_raw, lhs_norm, changed, moved, config.lossy_mappings ~= "drop")
  if lossy then
    -- `lhs` arrives without the count that `keys` would have carried.
    keys_raw = d.lhs
    keys_norm = (d.count and d.count > 1 and tostring(d.count) or "") .. lhs_norm
  end
  local decision = classify(d.type, keys_raw, keys_norm, changed, moved)
  local typed, typed_insert, fold_offsets = take_pressed()
  local rows = visited_rows(d, {})
  if rows[2] == rows[1] then rows[2] = nil end
  if not tick_open then
    tick = tick + 1
    tick_open = true
    vim.schedule(function() tick_open = false end)
  end

  ---@type VF.Atom
  local atom = {
    visited_rows = rows,
    tick = tick,
    keys  = keys_norm,
    kind  = d.type,
    typed = typed,
    typed_insert = typed_insert,
    fold_offsets = fold_offsets,
    buf   = ev.buf,
    win   = vim.api.nvim_get_current_win(),
    lossy = lossy,
  }
  if decision == "abort" then
    atom.abort_reason = describe_abort(d.type, keys_raw, keys_norm, lhs_norm, changed, moved)
  end

  for _, notify_listener in pairs(listener_by_name) do
    notify_listener(atom, decision)
  end
end

local function ensure_autocmd()
  if augroup then return end
  reset_pressed()
  augroup = vim.api.nvim_create_augroup("VimficiencyAtoms", { clear = true })
  vim.api.nvim_create_autocmd("CmdAtom", {
    group = augroup,
    callback = util.entry(dispatch),
  })
  vim.api.nvim_create_autocmd("SafeState", {
    group = augroup,
    callback = util.entry(function()
      if pressed_bytes == 0 or any_fed or vim.api.nvim_get_mode().mode ~= "i" then return end
      local buf, win = vim.api.nvim_get_current_buf(), vim.api.nvim_get_current_win()
      if M.in_live_file_buffer(buf, win) then insert_folds.observe(buf, win, pressed_bytes) end
    end),
  })
  vim.api.nvim_create_autocmd("ModeChanged", {
    group = augroup, callback = insert_folds.leave,
  })
  vim.api.nvim_create_autocmd({ "BufLeave", "WinLeave" }, {
    group = augroup, callback = function() insert_folds.take() end,
  })
  vim.on_key(on_key, on_key_ns)
  wrap_input_functions().record = record_input
end

local function stop_autocmd()
  if not augroup then return end
  vim.api.nvim_del_augroup_by_id(augroup)
  augroup = nil
  vim.on_key(nil, on_key_ns)
  if input_hooks and input_hooks.record == record_input then input_hooks.record = nil end
  reset_pressed()
end

--- Attach a named atom listener
---@param name string
---@param listener fun(atom: VF.Atom, decision: VF.Atom.Decision)
---@param recover_skipped_input? boolean  For session consumers that discard skipped events.
---@return boolean success
function M.add_listener(name, listener, recover_skipped_input)
  if listener_by_name[name] then return false end
  ensure_autocmd()
  if recover_skipped_input then
    local skipped
    listener_by_name[name] = function(atom, decision)
      local previous = skipped
      skipped = decision == "skip" and atom.keys == "" and atom.typed ~= "" and atom or nil
      if previous and decision == "record" and atom.tick == previous.tick and atom.buf == previous.buf
          and atom.win == previous.win and atom.typed == "" and atom.keys == previous.typed then
        atom = vim.tbl_extend("force", atom, { typed = previous.typed, typed_insert = previous.typed_insert })
        atom.fold_offsets = previous.fold_offsets
      end
      listener(atom, decision)
    end
  else
    listener_by_name[name] = listener
  end
  listener_count = listener_count + 1
  return true
end

--- Detach a named listener
---@param name string
function M.remove_listener(name)
  if not listener_by_name[name] then return end
  listener_by_name[name] = nil
  listener_count = listener_count - 1
  if listener_count == 0 then stop_autocmd() end
end

--- Tear down the autocmd and drop every listener.
function M.shutdown()
  stop_autocmd()
  listener_by_name = {}
  listener_count = 0
end

--- Scope shared by the whole-stream listeners (recall, journal). An atom
--- delivered after its buffer left every window arrives in Neovim's temporary
--- autocmd window, whose cursor is not the user's and whose buffer may already
--- be unloaded.
---@param buf integer
---@param win integer
---@return boolean
function M.in_live_file_buffer(buf, win)
  return vim.api.nvim_buf_is_valid(buf)
    and vim.bo[buf].buftype == ""
    and vim.api.nvim_win_is_valid(win)
    and vim.api.nvim_win_get_buf(win) == buf
    and vim.fn.win_gettype(win) ~= "autocmd"
end

M._classify = classify
M._describe_abort = describe_abort
M._lossy_passthrough = lossy_passthrough
function M._has_listener(name) return listener_by_name[name] ~= nil end

return M
