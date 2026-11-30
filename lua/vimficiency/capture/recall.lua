local atom_stream = require("vimficiency.capture.atom_stream")
local session_store = require("vimficiency.session.store")

local M = {}

local LISTENER_NAME = "recall_capture"

---@param atom VF.Atom
---@param decision VF.Atom.Decision
local function recall_listener(atom, decision)
  if decision == "skip" then return end
  if not atom_stream.in_live_file_buffer(atom.buf, atom.win) then
    session_store.abort_recall(atom.buf)
    return
  end
  if decision == "record" then
    session_store.ingest_recall_atom(atom)
  else
    session_store.abort_recall(atom.buf, atom.win, atom.tick)
  end
end

---@return boolean started  true if the listener was newly attached
function M.start_continuous_capture()
  local ok = atom_stream.add_listener(LISTENER_NAME, recall_listener, true)
  if not ok then
    vim.notify(
      "vimfy: recall capture already installed (listener name " ..
      "'recall_capture' in use). If you called setup() twice, this is " ..
      "harmless — recall is still active from the first call. Otherwise " ..
      "another plugin is colliding on the listener name.",
      vim.log.levels.WARN)
  end
  return ok
end

M._for_test = { listener = recall_listener }

return M
