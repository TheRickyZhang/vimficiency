-- Recall records are per buffer, and an abort atom ends every active one in
-- its buffer while reseeding the predecessor mark from the post-abort state.

local buffer_history = require("vimficiency.capture.buffer_history")
local session_store = require("vimficiency.session.store")
local h             = require("_helpers")

---@param buf integer
---@return VF.Atom
local function atom_in(buf)
  return { keys = "x", buf = buf, win = vim.api.nvim_get_current_win() }
end

test("abort_recall: drops the buffer's active records and leaves other buffers alone", function()
  local _, buf_a, id_a = h.seed_recall()
  local _, buf_b, id_b = h.seed_recall()
  local win = vim.api.nvim_get_current_win()

  vim.api.nvim_win_set_buf(win, buf_a)
  session_store.abort_recall(buf_a, win)

  assert_eq(session_store.summarize(id_a), nil, "record in aborted buffer must be gone")
  assert_true(session_store.summarize(id_b) ~= nil, "record in other buffer must survive")

  session_store.remove(id_b)
  pcall(vim.api.nvim_buf_delete, buf_a, { force = true })
  pcall(vim.api.nvim_buf_delete, buf_b, { force = true })
end)

test("abort_recall: the next atom starts a record from the post-abort text", function()
  local buf = h.new_buf({ "before" })
  local win = vim.api.nvim_get_current_win()

  vim.api.nvim_buf_set_lines(buf, 0, -1, false, { "after" })
  session_store.abort_recall(buf, win)
  session_store.ingest_recall_atom(atom_in(buf))

  local rec = session_store.get_active("1")
  assert_true(rec ~= nil, "abort reseeds the snapshot, so the first atom after it spawns a record")
  rec = assert(rec)
  assert_eq(rec.buf, buf)
  assert_eq(buffer_history.lines_at(buf, rec.start_seq), { "after" })

  session_store.remove(rec.id)
  pcall(vim.api.nvim_buf_delete, buf, { force = true })
end)

test("ingest_recall_atom: an atom extends only its own buffer's records", function()
  local rec_a, buf_a, id_a = h.seed_recall()
  local rec_b, buf_b, id_b = h.seed_recall()

  vim.api.nvim_win_set_buf(vim.api.nvim_get_current_win(), buf_a)
  session_store.ingest_recall_atom(atom_in(buf_a))

  assert_eq(#session_store.captured_atoms(rec_a), 1)
  assert_eq(#session_store.captured_atoms(rec_b), 0, "atom in buf_a must not reach buf_b's record")

  session_store.remove(id_a)
  session_store.remove(id_b)
  pcall(vim.api.nvim_buf_delete, buf_a, { force = true })
  pcall(vim.api.nvim_buf_delete, buf_b, { force = true })
end)

test("recall windows share the burst start and materialize an independent capture", function()
  local buf = h.new_buf()
  local win = vim.api.nvim_get_current_win()
  local function ingest(key, tick)
    session_store.ingest_recall_atom({
      keys = key, kind = "motion", typed = key, typed_insert = "", tick = tick,
      win = win, buf = buf, lossy = false,
    })
  end
  ingest("h", 1)
  ingest("j", 2)
  ingest("k", 2)
  local first = assert(session_store.get_active("2"))
  local second = assert(session_store.get_active("1"))
  assert_true(first.recall_start == second.recall_start)
  local snapshot = session_store.captured_atoms(first)
  assert_eq(first.started_mono_ns, snapshot[1].mark.mono_ns)
  assert_eq(second.started_mono_ns, snapshot[2].mark.mono_ns)
  ingest("l", 3)
  local third = assert(session_store.get_active("1"))
  assert_true(first.recall_start.next.next == third.recall_start)
  assert_eq(vim.tbl_map(function(a) return a.keys end, snapshot), { "j", "k" })
  assert_eq(vim.tbl_map(function(a) return a.keys end, session_store.captured_atoms(second)), { "j", "k", "l" })
  assert_eq(session_store.summarize(first.id).key_count, 3)
  vim.api.nvim_buf_delete(buf, { force = true })
end)

test("recall listener: drops an atom whose window no longer shows its buffer", function()
  local recall = require("vimficiency.capture.recall")
  local shown = h.new_buf({ "shown" })
  local other = h.new_buf({ "other" })
  local win = vim.api.nvim_get_current_win()
  vim.api.nvim_win_set_buf(win, shown)

  local before = #session_store.summarize_all()
  recall._for_test.listener({ keys = "x", kind = "operator", typed = "x", typed_insert = "", buf = other, win = win, lossy = false }, "record")
  assert_eq(#session_store.summarize_all(), before, "a buffer/window mismatch must not record")

  pcall(vim.api.nvim_buf_delete, shown, { force = true })
  pcall(vim.api.nvim_buf_delete, other, { force = true })
end)

test("eviction releases the atom prefix and retains each buffer's oldest live text", function()
  local config = require("vimficiency.config")
  local a, b = h.new_buf(), h.new_buf()
  local function ingest(buf, tick)
    vim.api.nvim_set_current_buf(buf)
    vim.api.nvim_buf_set_lines(buf, 0, -1, false, { tostring(tick) })
    local atom = atom_in(buf)
    atom.tick = tick
    session_store.ingest_recall_atom(atom)
  end
  h.with_patch({ { config, "KEY_SESSION_CAPACITY", 2 }, { config, "MAX_RETENTION_SECONDS", 0 } }, function()
    ingest(b, 1)
    ingest(b, 2)
    local held = setmetatable({ evicted = assert(session_store.get_active("1")).recall_start }, { __mode = "v" })
    ingest(a, 3)
    ingest(a, 4)
    ingest(b, 5)
    collectgarbage("collect")
    assert_eq(held.evicted, nil)
    local rb = assert(session_store.get_active("1"))
    assert_eq(buffer_history.lines_at(b, rb.start_seq), { "2" })
    do
      local ra = assert(session_store.get_active("2"))
      assert_eq(buffer_history.lines_at(a, ra.start_seq), { "3" })
      held.wiped = ra.recall_start
    end
    vim.api.nvim_buf_delete(a, { force = true })
    collectgarbage("collect")
    assert_eq(held.wiped, nil)
    assert_eq(#session_store.captured_atoms(rb), 1)
  end)
  vim.api.nvim_buf_delete(b, { force = true })
end)
