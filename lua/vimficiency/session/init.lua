local v = vim.api

local alias_mod = require("vimficiency.session.alias")
local config = require("vimficiency.config")
local compute = require("vimficiency.session.compute")
local atom_stream = require("vimficiency.capture.atom_stream")
local end_trigger = require("vimficiency.capture.end_trigger")
local poller = require("vimficiency.async.poller")
local result_view = require("vimficiency.session.result_view")
local session_store = require("vimficiency.session.store")
local capture_state = require("vimficiency.capture.state")
local util = require("vimficiency.util")

local M = {}

--- Reason to drop an active mark/watch session, or nil to keep it. Checked on
--- every atom: window closed or showing another buffer, cursor drifted out of
--- range, or idle too long.
---@param session VF.Session.Active
---@return string|nil
local function evict_reason(session)
  local noun = session.kind == "watch" and "watch" or "session"
  if not v.nvim_win_is_valid(session.win) then
    return "Vimfy: " .. noun .. " [" .. session.id .. "] dropped — window closed"
  end
  if v.nvim_win_get_buf(session.win) ~= session.buf then
    return "Vimfy: " .. noun .. " [" .. session.id .. "] dropped — window switched buffers"
  end
  local cursor = v.nvim_win_get_cursor(session.win)
  local reason = compute.manual_should_evict(session, cursor[1] - 1, vim.uv.hrtime())
  if reason then
    return "Vimfy: " .. noun .. " dropped — " .. reason
  end
  return nil
end

--- Builds the atom listener for one mark/watch session. Eviction runs first on every atom,
--- then atoms are scoped to the session window and admitted by decision.
---@param alias string
---@param id string
---@return fun(atom: VF.Atom, decision: VF.Atom.Decision)
local function make_session_listener(alias, id)
  return function(atom, decision)
    local session = session_store.get_active(alias)
    if not session or session.id ~= id then return end

    local reason = evict_reason(session)
    if reason then
      session_store.remove(id)
      vim.schedule(function() vim.notify(reason, vim.log.levels.WARN) end)
      return
    end

    if atom.win ~= session.win then return end

    if decision == "abort" then
      session_store.remove(id)
      vim.schedule(function()
        vim.notify("Vimfy: session [" .. alias .. "] dropped — " .. atom.abort_reason, vim.log.levels.WARN)
      end)
    elseif decision == "record" then
      if atom.lossy and config.lossy_mappings == "warn" and not session.lossy_warned then
        session.lossy_warned = true
        vim.schedule(function()
          vim.notify("Vimfy: session [" .. alias .. "] recorded Lua mapping `" .. atom.keys ..
            "` by its typed keys; View shows the recorded result " ..
            "(lossy_mappings = \"allow\" silences this)", vim.log.levels.WARN)
        end)
      end
      session_store.append_atom(session, atom)
    end
  end
end

---@param alias string
---@param kind "mark"|"watch"
---@return VF.Session.Active
local function start_named_session(alias, kind)
  alias_mod.expect(alias, { "named" })
  if not session_store.has_room_for_named(alias) then
    error("Session capacity reached", 0)
  end

  local buf = v.nvim_get_current_buf()
  local win = v.nvim_get_current_win()
  local id = util.new_id(buf)
  local start_state = capture_state.capture_state(buf, win)

  atom_stream.add_listener(id, make_session_listener(alias, id), true)

  return session_store.new_active_session(id, id, win, buf, start_state, kind)
end

---@param verb string
---@param alias string
---@param overwrote boolean
local function notify_started(verb, alias, overwrote)
  vim.notify("vimfy " .. verb .. " [" .. alias .. "]" .. (overwrote and " (overwrote existing)" or ""),
    vim.log.levels.INFO)
end

---@param alias string
function M.start(alias)
  local active = start_named_session(alias, "mark")
  notify_started("started", alias, session_store.store_named(alias, active))
end

--- Compute, store, and announce the result for an active record, without
--- blocking on the search. The record's kind is already decided (mark/watch at
--- start, recall from the ring)
---@param active VF.Session.Active
---@param alias string
---@param end_state VF.BufferState
local function finish_active(active, alias, end_state)
  local search = compute.compute_result_for_active_async(active, end_state, 0, function(result, reason)
    if not result then
      session_store.remove(active.id)
      vim.notify("vimfy dropped [" .. alias .. "]: " .. reason, vim.log.levels.WARN)
      return
    end
    session_store.convert_to_finished(active.id, result)

    vim.notify(result_view.format_message("vimfy finished [" .. alias .. "]", result) ..
      string.format("\n  optimizer: %.0f ms", result.analyze_ms), vim.log.levels.INFO)
  end)
  if search then
    session_store.begin_finish(active, function() poller.cancel(search) end)
  end
end

local function arm_watch(alias, active)
  local cfg = config.watch
  if not cfg or not cfg.idle then return true end

  active.watch_disarm = end_trigger.arm_idle({
    name = "watch_" .. active.id,
    idle_ms = cfg.idle.ms,
    cooldown_ms = cfg.cooldown_ms,
    win = active.win,
    on_fire = function()
      if session_store.get_active(alias) ~= active then return false end
      if not v.nvim_win_is_valid(active.win) or v.nvim_win_get_buf(active.win) ~= active.buf then
        session_store.remove(active.id)
        return false
      end
      local state = compute.completed_end_state(active)
      if not state then return false end
      finish_active(active, alias, state)
      return true
    end,
  })
  return active.watch_disarm ~= nil
end

function M.rearm_watches()
  for _, alias in ipairs(session_store.list_aliases()) do
    if alias_mod.is_named(alias) then
      local active = session_store.get_active(alias)
      if active and active.kind == "watch" and not active.cancel_finish then
        if active.watch_disarm then active.watch_disarm() end
        active.watch_disarm = nil
        if not arm_watch(alias, active) then
          vim.notify("vimfy watch [" .. alias .. "] could not reset its timer; use :Vimfy finish", vim.log.levels.WARN)
        end
      end
    end
  end
end

---@param alias string
function M.watch(alias)
  if not config.watch then
    error("Watch is not configured. Add `watch = { idle = { ms = N }, cooldown_ms = N }` to setup{}.", 0)
  end
  local active = start_named_session(alias, "watch")
  if not arm_watch(alias, active) then
    atom_stream.remove_listener(active.stream_sub)
    error("vimfy watch [" .. alias .. "] failed to arm idle trigger", 0)
  end
  notify_started("watching", alias, session_store.store_named(alias, active))
end

---@param alias string
function M.finish(alias)
  alias_mod.expect(alias, { "named" })

  local active = session_store.get_active(alias)
  if not active then
    error("Session '" .. alias .. "' not found or already finished.", 0)
  end
  if active.cancel_finish then
    error("Session '" .. alias .. "' is already finishing.", 0)
  end
  finish_active(active, alias, compute.capture_end_state(active))
end

---@param alias string
function M.recall(alias)
  local kind = alias_mod.expect(alias, alias_mod.RECALL_KINDS)

  local active = session_store.get_active(alias)
  if not active then
    if kind == "recall_key" then
      error("No recall session found for '" .. alias .. "' recorded command atoms ago.", 0)
    end
    error("No recall session found within '" .. alias .. "'. " ..
      "Try a larger window or indexing by key count (e.g. 'recall 20').", 0)
  end
  if active.cancel_finish then
    error("Recall '" .. alias .. "' is already finishing.", 0)
  end
  finish_active(active, alias, compute.capture_end_state(active))
end

---@param alias string
function M.close(alias)
  local active = session_store.get_active(alias)
  if not active then
    error("Session '" .. tostring(alias) .. "' not found or already closed", 0)
  end
  session_store.remove(active.id)
  vim.notify("vimfy closed [" .. alias .. "]", vim.log.levels.INFO)
end

return M
