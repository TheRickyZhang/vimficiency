-- The journal must let a reader rebuild the buffer text at every atom from
-- snapshots and deltas alone. The oracle is a full copy taken at each atom.

local journal        = require("vimficiency.capture.journal")
local session_store  = require("vimficiency.session.store")
local config         = require("vimficiency.config")
local ffi_core       = require("vimficiency.ffi.core")
local ffi_versions   = require("vimficiency.ffi.versions")
local h              = require("_helpers")

---@param path string
---@return table[]  # `vf.journal.Record`
local function read_records(path)
  local fh = assert(io.open(path, "rb"))
  local bytes = fh:read("*a")
  fh:close()
  return ffi_core.decode_message("vf.journal.File", bytes).records
end

---@param records table[]
---@return string[]
local function kinds(records)
  local out = {}
  for _, r in ipairs(records) do out[#out + 1] = r.body end
  return out
end

--- Text of `buf` at each of its `kind` records, rebuilt from the journal.
---@param records table[]
---@param buf integer
---@param kind "atom"|"resync"
---@return string[][]
local function replay(records, buf, kind)
  local text, at = nil, {}
  for _, r in ipairs(records) do
    local body = r[r.body]
    if body.buf == buf then
      if r.body == "snapshot" then
        text = body.lines
      elseif r.body == "delta" then
        local before = assert(text, "journal delta precedes its buffer snapshot")
        local tail = vim.list_slice(before, body.first + body.old_count + 1)
        text = vim.list_slice(before, 1, body.first)
        vim.list_extend(text, body.lines)
        vim.list_extend(text, tail)
      elseif r.body == kind then
        at[#at + 1] = vim.deepcopy(assert(text, "journal " .. kind .. " precedes its buffer snapshot"))
      end
    end
  end
  return at
end

--- Runs `fn` against an open journal on a fresh buffer.
---@param fn fun(buf: integer, atom: VF.Atom)
---@return table[] records, integer buf
local function with_journal(fn)
  h.use_temp_data_home()
  local buf = h.new_buf({ "one", "two", "three" })
  vim.wait(5, function() return false end)
  journal.start()
  local path = assert(journal.path())
  local ok, err = pcall(fn, buf,
    { keys = "x", kind = "operator", typed = "x", typed_insert = "", buf = buf, win = vim.api.nvim_get_current_win(), lossy = false })
  journal.stop()
  vim.api.nvim_buf_delete(buf, { force = true })
  if not ok then error(err, 0) end
  return read_records(path), buf
end

test("journal: snapshot plus deltas rebuild the text at every atom", function()
  local expected = {}
  local records, buf_id = with_journal(function(buf, atom)
    local function step(decision)
      journal._for_test.listener(atom, decision)
      expected[#expected + 1] = vim.api.nvim_buf_get_lines(buf, 0, -1, false)
    end
    step("record")
    vim.api.nvim_buf_set_lines(buf, 1, 2, false, { "TWO", "two and a half" })
    step("record")
    vim.api.nvim_buf_set_lines(buf, 0, 1, false, {})
    vim.api.nvim_buf_set_lines(buf, -1, -1, false, { "four" })
    step("skip")
    vim.api.nvim_buf_set_lines(buf, 0, -1, false, {})
    step("abort")
    step("record")
  end)

  assert_eq(records[1].body, "header")
  assert_eq(records[1].header.version, ffi_versions.versions().journal_format)
  assert_eq(replay(records, buf_id, "atom"), expected)

  local decisions = {}
  for _, r in ipairs(records) do
    if r.body == "atom" then decisions[#decisions + 1] = r.atom.decision end
  end
  assert_eq(decisions, { "record", "record", "skip", "abort", "record" })
end)

test("journal: an atom carries its keys, kind, mode and the cursor after it", function()
  local records = with_journal(function(_, atom)
    vim.api.nvim_win_set_cursor(0, { 2, 1 })
    atom.keys = "jl"
    atom.kind = "motion"
    atom.typed = "<Space>m"
    atom.typed_insert = "x<BS>"
    journal._for_test.listener(atom, "record")
  end)
  local atom = records[#records - 1].atom
  assert_eq(atom.keys, "jl")
  assert_eq(atom.kind, "motion")
  assert_eq(atom.typed, "<Space>m")
  assert_eq(atom.typed_insert, "x<BS>")
  assert_eq(atom.mode, "n")
  assert_eq({ atom.view.row, atom.view.col }, { 1, 1 })
  assert_eq(atom.lossy, false)
end)

test("journal: an atom from a non-current window keeps that window's viewport", function()
  local records = with_journal(function(_, atom)
    vim.cmd("setlocal wrap nolinebreak nobreakindent showbreak= nofoldenable virtualedit=")
    vim.fn.winrestview({ curswant = 17 })
    vim.cmd("1split")
    vim.cmd("setlocal virtualedit=all")
    vim.api.nvim_win_set_cursor(0, { 2, 0 })
    vim.cmd("redraw")
    journal._for_test.listener(atom, "record")
    vim.api.nvim_win_close(0, true)
  end)
  local view = records[#records - 1].atom.view
  assert_eq({ view.top_row, view.bottom_row }, { 0, 2 })
  assert_true(view.screen.wrap)
  assert_eq(view.curswant, 17)
end)

test("journal: recall marking first still yields every delta once", function()
  local expected = {}
  local records, buf_id = with_journal(function(buf, atom)
    for i = 1, 4 do
      vim.api.nvim_buf_set_lines(buf, 0, 1, false, { "edit " .. i })
      session_store.ingest_recall_atom(atom)
      journal._for_test.listener(atom, "record")
      expected[#expected + 1] = vim.api.nvim_buf_get_lines(buf, 0, -1, false)
    end
  end)
  assert_eq(replay(records, buf_id, "atom"), expected)
end)

test("journal: a full snapshot recurs every snapshot_every atoms", function()
  h.with_patch({ { config.journal, "snapshot_every", 2 } }, function()
    local records = with_journal(function(_, atom)
      for _ = 1, 5 do journal._for_test.listener(atom, "record") end
    end)
    assert_eq(kinds(records),
      { "header", "snapshot", "atom", "atom", "snapshot", "atom", "atom", "snapshot", "atom", "tick_end" })
  end)
end)

test("journal: a reload resnapshots instead of emitting a delta", function()
  local path = vim.fn.tempname()
  vim.fn.writefile({ "on disk" }, path)
  h.use_temp_data_home()
  vim.cmd("edit " .. vim.fn.fnameescape(path))
  local buf = vim.api.nvim_get_current_buf()
  vim.wait(5, function() return false end)
  journal.start()
  local journal_path = assert(journal.path())
  local atom = { keys = "x", typed = "x", buf = buf, win = vim.api.nvim_get_current_win(), lossy = false }

  vim.api.nvim_buf_set_lines(buf, 0, -1, false, { "unsaved" })
  journal._for_test.listener(atom, "record")
  vim.cmd("edit!")
  journal._for_test.listener(atom, "record")
  journal.stop()

  assert_eq(replay(read_records(journal_path), buf, "atom"), { { "unsaved" }, { "on disk" } })
  vim.api.nvim_buf_delete(buf, { force = true })
  vim.fn.delete(path)
end)

test("journal: a resync records the state before the first atom", function()
  local records, buf_id = with_journal(function(buf, atom)
    vim.api.nvim_win_set_cursor(0, { 3, 2 })
    journal._for_test.resync()
    vim.api.nvim_buf_set_lines(buf, 0, 1, false, { "ONE" })
    journal._for_test.listener(atom, "record")
  end)
  assert_eq(kinds(records), { "header", "snapshot", "resync", "delta", "atom", "tick_end" })
  assert_eq(replay(records, buf_id, "resync"), { { "one", "two", "three" } })
  assert_eq({ records[3].resync.view.row, records[3].resync.view.col }, { 2, 2 })
end)

test("journal: a resync repeats only once the state has moved on", function()
  local records, buf_id = with_journal(function(buf)
    journal._for_test.resync()
    journal._for_test.resync()
    vim.api.nvim_win_set_cursor(0, { 2, 0 })
    journal._for_test.resync()
    vim.api.nvim_buf_set_lines(buf, 0, 1, false, { "changed with no atom" })
    journal._for_test.resync()
  end)
  assert_eq(kinds(records), { "header", "snapshot", "resync", "resync", "delta", "resync", "tick_end" })
  assert_eq(replay(records, buf_id, "resync")[3], { "changed with no atom", "two", "three" })
end)

test("journal: no resync outside a file buffer", function()
  local records = with_journal(function()
    local scratch = vim.api.nvim_create_buf(false, true)
    vim.api.nvim_set_current_buf(scratch)
    journal._for_test.resync()
    vim.api.nvim_buf_delete(scratch, { force = true })
  end)
  assert_eq(kinds(records), { "header", "tick_end" })
end)

test("journal: an atom delivered through the autocmd window is left out", function()
  local records = with_journal(function()
    local hidden = vim.api.nvim_create_buf(true, false)
    vim.api.nvim_buf_set_lines(hidden, 0, -1, false, { "not in any window" })
    vim.api.nvim_buf_call(hidden, function()
      local win = vim.api.nvim_get_current_win()
      assert_eq(vim.fn.win_gettype(win), "autocmd")
      journal._for_test.listener(
        { keys = "x", kind = "operator", typed = "x", typed_insert = "", buf = hidden, win = win, lossy = false }, "record")
    end)
    vim.api.nvim_buf_delete(hidden, { force = true })
  end)
  assert_eq(kinds(records), { "header", "tick_end" })
end)

test("journal: entering a buffer resyncs once the event queue drains", function()
  local entered
  local records = with_journal(function()
    entered = h.new_buf({ "second buffer" })
    vim.wait(20, function() return false end)
    vim.api.nvim_buf_delete(entered, { force = true })
  end)
  local resyncs = {}
  for _, r in ipairs(records) do
    if r.body == "resync" then resyncs[#resyncs + 1] = r.resync.buf end
  end
  assert_true(h.list_contains(resyncs, entered), "the entered buffer has a resync")
end)

test("journal: records share a tick until the event queue drains", function()
  local records = with_journal(function(_, atom)
    journal._for_test.listener(atom, "record")
    journal._for_test.listener(atom, "record")
    journal._for_test.close_tick()
    journal._for_test.listener(atom, "record")
  end)
  local ticks = {}
  for _, r in ipairs(records) do
    if r.body == "atom" then ticks[#ticks + 1] = r.tick end
  end
  assert_eq(ticks[1], ticks[2])
  assert_true(ticks[3] > ticks[2], "a closed tick is not reused")
  assert_eq(kinds(records), { "header", "snapshot", "atom", "atom", "tick_end", "atom", "tick_end" })
end)

test("journal: a drained event queue ends the tick on record", function()
  local records = with_journal(function(_, atom)
    journal._for_test.listener(atom, "record")
    vim.wait(5, function() return false end)
  end)
  assert_eq(vim.list_slice(kinds(records), 1, 4), { "header", "snapshot", "atom", "tick_end" })
end)

test("journal: a same-second restart keeps its file and open tick separate", function()
  h.use_temp_data_home()
  local buf = h.new_buf({ "one" })
  local atom = { keys = "l", kind = "motion", typed = "l", typed_insert = "", buf = buf,
    win = vim.api.nvim_get_current_win(), lossy = false }
  local callbacks = {}
  h.with_patch({
    { os, "date", function() return "20261123-120000" end },
    { vim, "schedule", function(fn) callbacks[#callbacks + 1] = fn end },
  }, function()
    journal.start()
    local first_path = assert(journal.path())
    local first_callbacks = callbacks
    journal._for_test.listener(atom, "record")
    journal.stop()
    journal.stop()

    callbacks = {}
    journal.start()
    local second_path = assert(journal.path())
    for _, cb in ipairs(first_callbacks) do cb() end
    journal._for_test.listener(atom, "record")
    callbacks[1]()
    journal.stop()
    vim.api.nvim_buf_delete(buf, { force = true })

    assert_true(first_path ~= second_path)
    assert_eq(kinds(read_records(first_path)), { "header", "snapshot", "atom", "tick_end" })
    local records = read_records(second_path)
    assert_eq(kinds(records), { "header", "snapshot", "atom", "tick_end" })
    assert_eq({ records[1].tick, records[2].tick, records[3].tick }, { 1, 1, 1 })
  end)
end)

test("journal: a write failure releases the run without certifying the tick", function()
  h.use_temp_data_home()
  local atoms = require("vimficiency.capture.atom_stream")
  local buf = h.new_buf({ "one" })
  local atom = { keys = "l", kind = "motion", typed = "l", typed_insert = "", buf = buf,
    win = vim.api.nvim_get_current_win(), lossy = false }
  local methods = getmetatable(io.stdout).__index
  local writes = 0
  ---@type file*|nil
  local handle
  h.with_patch({ { methods, "write", function(self)
    writes = writes + 1
    handle = self
    if writes == 1 then return self end
    return nil, "disk full"
  end } }, function()
    journal.start()
    local ok, err = pcall(journal._for_test.listener, atom, "record")
    assert_eq(ok, false)
    assert_true(err:find("disk full", 1, true) ~= nil)
    assert_eq(journal.path(), nil)
    assert_true(not atoms._has_listener("journal"))
    journal.stop()
    assert_eq(writes, 2)
    assert_eq(io.type(assert(handle)), "closed file")
  end)
  vim.api.nvim_buf_delete(buf, { force = true })
end)

test("capture declines closed folds and inline text, and measures a numeric continuation gutter", function()
  local api = vim.api
  local screen = require("vimficiency.capture.screen")
  local before = vim.o.cpoptions
  vim.cmd("18vnew")
  local win, buf = api.nvim_get_current_win(), api.nvim_get_current_buf()
  local ok, err = pcall(function()
    vim.opt.cpoptions:append("n")
    vim.cmd("setlocal number numberwidth=4 foldcolumn=0 signcolumn=no statuscolumn= wrap nolist nofoldenable nolinebreak nobreakindent showbreak= virtualedit=")
    api.nvim_buf_set_lines(buf, 0, -1, false, { string.rep("a", 60), "b", "c" })
    vim.cmd("redraw!")
    local layout = assert(screen.capture(buf, win, 0))
    local width = api.nvim_win_get_width(win)
    assert_eq(layout.first_width, width - 4)
    assert_eq(layout.continuation_width, width)
    vim.cmd("normal! 2lgj")
    assert_eq(api.nvim_win_get_cursor(win), { 1, width + 2 })
    local ns = api.nvim_create_namespace("vimfy-test-inline")
    api.nvim_buf_set_extmark(buf, ns, 0, 3, { virt_text = { { "hint" } }, virt_text_pos = "inline" })
    assert_eq(screen.capture(buf, win, 0), nil)
    api.nvim_buf_clear_namespace(buf, ns, 0, -1)
    vim.cmd("setlocal foldenable foldmethod=manual")
    vim.cmd("2,3fold")
    assert_eq(screen.capture(buf, win, 0), nil)
  end)
  vim.o.cpoptions = before
  api.nvim_win_close(win, true)
  api.nvim_buf_delete(buf, { force = true })
  assert_true(ok, err)
end)

test("capture declines only the options that move a vertical landing", function()
  local api = vim.api
  local screen = require("vimficiency.capture.screen")
  local reset = "nonumber foldcolumn=0 signcolumn=no statuscolumn= wrap nolist listchars=tab:>-,trail:- nofoldenable "
    .. "nolinebreak nobreakindent showbreak= virtualedit= conceallevel=0 concealcursor= nodiff norightleft "
    .. "tabstop=4 vartabstop="
  vim.cmd("30vnew")
  local win, buf = api.nvim_get_current_win(), api.nvim_get_current_buf()
  local function capture(options)
    vim.cmd("setlocal " .. reset .. " " .. options)
    vim.cmd("redraw!")
    return screen.capture(buf, win, 0)
  end
  local ok, err = pcall(function()
    api.nvim_buf_set_lines(buf, 0, -1, false, { string.rep("a", 90), "b" })
    local width = api.nvim_win_get_width(win)

    for _, options in ipairs({ "virtualedit=block", "virtualedit=insert", "diff", "rightleft", "conceallevel=2",
        "conceallevel=2 concealcursor=vic", "nowrap conceallevel=2 concealcursor=n", "nowrap linebreak",
        "nowrap breakindent", "nowrap showbreak=>>",
        "virtualedit=block diff rightleft conceallevel=2 concealcursor=vic" }) do
      assert_eq(assert(capture(options), options), { wrap = not options:find("nowrap", 1, true), first_width = width,
        continuation_width = width, tabstop = 4, list = false, uneven_rows = false }, options)
    end
    for _, options in ipairs({ "linebreak", "breakindent", "showbreak=>>", "linebreak breakindent showbreak=>>" }) do
      assert_eq(assert(capture(options), options).uneven_rows, true, options)
    end
    for _, options in ipairs({ "list", "list listchars=tab:>-,eol:$" }) do
      assert_eq(assert(capture(options), options).list, true, options)
    end
    for _, options in ipairs({ "list listchars=eol:$", "vartabstop=2,6", "list vartabstop=2,6" }) do
      assert_eq(assert(capture(options), options).tabstop, 0, options)
    end
    for _, options in ipairs({ "virtualedit=onemore", "virtualedit=block,all", "conceallevel=2 concealcursor=nc" }) do
      assert_eq(capture(options), nil, options)
    end
  end)
  api.nvim_win_close(win, true)
  api.nvim_buf_delete(buf, { force = true })
  assert_true(ok, err)
end)

test("captured row widths are where Neovim ends the first row and lands gj", function()
  local api = vim.api
  local screen = require("vimficiency.capture.screen")
  local before = vim.o.cpoptions
  local reset = "nonumber norelativenumber numberwidth=4 foldcolumn=0 signcolumn=no statuscolumn= wrap nolist "
    .. "nofoldenable nolinebreak nobreakindent showbreak= virtualedit= conceallevel=0"
  vim.cmd("40vnew")
  local win, buf = api.nvim_get_current_win(), api.nvim_get_current_buf()
  vim.fn.sign_define("vimfy-test-gutter", { text = "S" })
  -- `signed` places a sign; `declined` is the 'cpoptions' value capture returns nothing under.
  local gutters = {
    { "" }, { "number" }, { "relativenumber" }, { "number numberwidth=8" }, { "number numberwidth=1" },
    { "signcolumn=yes" }, { "foldcolumn=2" }, { "number signcolumn=yes foldcolumn=1" },
    { "signcolumn=auto", signed = true }, { "number relativenumber signcolumn=auto:2", signed = true },
    { "signcolumn=number", signed = true }, { "number signcolumn=number" },
    { "number signcolumn=number", signed = true }, { "number foldcolumn=auto:3 signcolumn=number", signed = true },
    { "number numberwidth=1 signcolumn=number", signed = true, declined = "n" },
    { "statuscolumn=ab", declined = "n" }, { [[number statuscolumn=%l\ ]], declined = "n" },
    { [[number signcolumn=yes statuscolumn=%s%l\ ]], declined = "n" },
    { [[signcolumn=yes foldcolumn=1 statuscolumn=%C%s%l\ ]], declined = "n" },
  }
  local ok, err = pcall(function()
    api.nvim_buf_set_lines(buf, 0, -1, false, { string.rep("a", 200), "b" })
    local uneven = 0
    for _, cpo in ipairs({ "", "n" }) do
      vim.cmd("set cpoptions-=n")
      if cpo == "n" then vim.cmd("set cpoptions+=n") end
      for _, gutter in ipairs(gutters) do
        local label = gutter[1] .. (gutter.signed and " signed" or "") .. " cpoptions=" .. cpo
        vim.fn.sign_unplace("vimfy-test-gutter")
        vim.cmd("setlocal " .. reset .. " " .. gutter[1])
        if gutter.signed then vim.fn.sign_place(0, "vimfy-test-gutter", "vimfy-test-gutter", buf, { lnum = 1 }) end
        vim.cmd("redraw!")
        local captured = screen.capture(buf, win, 0)
        if gutter.declined == cpo then
          assert_eq(captured, nil, label)
        else
          api.nvim_win_set_cursor(win, { 1, 0 })
          vim.cmd("normal! g$")
          local first = api.nvim_win_get_cursor(win)[2] + 1
          api.nvim_win_set_cursor(win, { 1, 0 })
          vim.cmd("normal! gj")
          local layout = assert(captured, label)
          assert_eq({ layout.first_width, layout.continuation_width },
            { first, api.nvim_win_get_cursor(win)[2] }, label)
          if layout.continuation_width > first then uneven = uneven + 1 end
        end
      end
    end
    assert_true(uneven > 0)
  end)
  vim.fn.sign_unplace("vimfy-test-gutter")
  vim.fn.sign_undefine("vimfy-test-gutter")
  vim.o.cpoptions = before
  api.nvim_win_close(win, true)
  api.nvim_buf_delete(buf, { force = true })
  assert_true(ok, err)
end)

test("captures that checked different rows share one layout", function()
  local api = vim.api
  local screen = require("vimficiency.capture.screen")
  vim.cmd("30vnew")
  local win, buf = api.nvim_get_current_win(), api.nvim_get_current_buf()
  local ok, err = pcall(function()
    vim.cmd("setlocal wrap nolist conceallevel=0 nofoldenable virtualedit=")
    local lines = {}
    for i = 1, 100 do lines[i] = "line " .. i end
    api.nvim_buf_set_lines(buf, 0, -1, false, lines)
    local near_top, whole = assert(screen.capture(buf, win, 10)), assert(screen.capture(buf, win, 40))
    assert_eq({ near_top.checked_radius, whole.checked_radius }, { 64, nil })
    assert_eq(assert(screen.shared(near_top, whole)).checked_radius, 64)
    assert_eq(assert(screen.shared(whole, whole)).checked_radius, nil)
    assert_eq(screen.shared(whole, vim.tbl_extend("force", whole, { first_width = whole.first_width - 1 })), nil)
    assert_eq(screen.shared(whole, nil), nil)
  end)
  api.nvim_win_close(win, true)
  api.nvim_buf_delete(buf, { force = true })
  assert_true(ok, err)
end)
