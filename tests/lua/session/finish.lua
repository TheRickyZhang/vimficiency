-- Finish, Recall and Watch search on a worker: the command returns at once and
-- the session finishes when the result arrives.

local config        = require("vimficiency.config")
local session       = require("vimficiency.session")
local session_store = require("vimficiency.session.store")
local atom_stream   = require("vimficiency.capture.atom_stream")
local end_trigger   = require("vimficiency.capture.end_trigger")
local ffi_optimizer = require("vimficiency.ffi.optimizer")
local h             = require("_helpers")

local PAYLOAD = { results = {}, user_cost = 3.0, dbg = "", diffs = {}, unbeaten = false, analyze_ms = 7.0 }

--- Runs `fn(search, notices)` with a worker that answers only once
--- `search.payload` is set, or fails once `search.error` is.
local function with_slow_search(fn)
  local search, notices = { cancelled = 0 }, {}
  h.with_patch({
    { config.sessions, "save", false },
    { ffi_optimizer, "analyze_start_async", function() return 1 end },
    { ffi_optimizer, "analyze_poll", function()
      if search.error then error(search.error, 0) end
      return search.payload
    end },
    { ffi_optimizer, "analyze_cancel", function() search.cancelled = search.cancelled + 1 return true end },
    { vim, "notify", function(msg) notices[#notices + 1] = msg end },
  }, function()
    h.with_buf({ "hello world" }, function(buf) fn(search, notices, buf) end)
  end)
end

local function wait_for(what, condition)
  assert_true(vim.wait(1000, condition, 5), what)
end

test("finish: returns before the search is done, then stores the result", function()
  with_slow_search(function(search, notices)
    session.start("slow")
    local active = assert(session_store.get_active("slow"))
    session.finish("slow")
    assert_eq(session_store.get_result("slow"), nil, "no result while the worker runs")
    assert_eq(atom_stream._has_listener(active.stream_sub), false,
      "keys typed during the search are not part of the session")
    assert_error(function() session.finish("slow") end, "already finishing")

    search.payload = PAYLOAD
    wait_for("the result was not stored", function() return session_store.has_result("slow") end)
    assert_eq(session_store.get_result("slow").user_cost, 3.0)
    assert_match(notices[#notices], "optimizer: 7 ms", "the notice reports the search time")
    session_store.remove(active.id)
    assert_eq(search.cancelled, 0)
  end)
end)

test("finish: closing or restarting the session cancels its search", function()
  with_slow_search(function(search)
    session.start("slow")
    session.finish("slow")
    session.close("slow")
    assert_eq(search.cancelled, 1, "close")

    session.start("slow")
    session.finish("slow")
    session.start("slow")
    assert_eq(search.cancelled, 2, "start over the same alias")

    search.payload = PAYLOAD
    vim.wait(60)
    assert_eq(session_store.has_result("slow"), false, "a cancelled search must not finish the new session")
    session.close("slow")
  end)
end)

test("finish: a failed search drops the session and says why", function()
  with_slow_search(function(search, notices)
    session.start("slow")
    session.finish("slow")
    search.error = "boom"
    wait_for("the failure was not reported", function() return #notices >= 3 end)
    assert_eq(session_store.get_id("slow"), nil)
    assert_true(h.list_contains(notices, "vimfy dropped [slow]: the search failed"))
    assert_true(h.list_contains(notices, "boom"))
  end)
end)

test("recall: an unreplayable command during the search does not lose it", function()
  with_slow_search(function(search, _, buf)
    local win = vim.api.nvim_get_current_win()
    for _ = 1, 2 do
      vim.cmd.normal({ bang = true, args = { "l" } })
      session_store.ingest_recall_atom({
        win = win, buf = buf, keys = "l", typed = "l", typed_insert = "", kind = "motion", lossy = false,
      })
    end
    local id = assert(session_store.get_id("1"))
    session.recall("1")
    session_store.abort_recall(buf)
    assert_eq(assert(session_store.summarize(id)).key_count, 1, "the workspace can still list it")

    search.payload = PAYLOAD
    wait_for("the recall did not finish", function()
      return session_store.get_last_finished_id() == id
    end)
    session_store.remove(id)
  end)
end)

test("watch: the idle finish releases its trigger while the search runs", function()
  local fire
  with_slow_search(function(search)
    h.with_patch({
      { config, "watch", h.watch_config({ idle = { ms = 60000 }, cooldown_ms = 0 }) },
      { end_trigger, "arm_idle", function(opts)
        fire = opts.on_fire
        return function() fire = nil end
      end },
    }, function()
      session.watch("slow")
      local active = assert(session_store.get_active("slow"))
      local win = vim.api.nvim_get_current_win()
      vim.cmd.normal({ bang = true, args = { "l" } })
      session_store.append_atom(active, {
        win = win, buf = active.buf, keys = "l", typed = "l", typed_insert = "", kind = "motion", lossy = false,
      })
      assert_eq(fire(), true)
      assert_eq(fire, nil, "the idle trigger must not fire again")
      session.rearm_watches()
      assert_eq(fire, nil, "a config change must not arm a finishing watch")

      search.payload = PAYLOAD
      wait_for("the watch did not finish", function() return session_store.has_result("slow") end)
      session_store.remove(active.id)
    end)
  end)
end)
