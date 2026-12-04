-- tests/lua/stats/log.lua
-- The session log through the real library: stamps, scoping, the legacy move.

local config = require("vimficiency.config")
local ffi_core = require("vimficiency.ffi.core")
local ffi_stats = require("vimficiency.ffi.stats")
local ffi_versions = require("vimficiency.ffi.versions")
local journal = require("vimficiency.capture.journal")
local sampling = require("vimficiency.stats.sampling")
local stats_query = require("vimficiency.stats.query")
local stats_log = require("vimficiency.stats.log")
local h = require("_helpers")

---@param user_seq string
---@param epoch integer
local function finish(user_seq, epoch)
  stats_log.append("mark", h.finished_result(user_seq, {
    user_cost = 3.0,
    key_count = 2,
    finished_wall_epoch = epoch,
    commands = { { keys = user_seq, kind = "operator" } },
  }))
end

---@return table[]  # `vf.stats.LogRecord`
local function records()
  local fh = assert(io.open(stats_log.path(), "rb"))
  local bytes = fh:read("*a")
  fh:close()
  return ffi_core.decode_message("vf.stats.SessionLog", bytes).records
end

test("stats.log: sessions round-trip under the current stamp", function()
  h.use_temp_data_home()
  local now = os.time()
  finish("dw", now - 10)
  finish("de", now)

  local summary = stats_query.summary({ current_only = true, weight = "effort", filter = {}, charted_size = 0 })
  assert_eq(summary.sessions.sessions, 2)
  assert_eq(summary.hidden_runs, 0)
  local prefix = "scoring " .. ffi_versions.versions().scoring_version .. "·"
  assert_true(summary.scoring_label:find(prefix, 1, true) == 1, summary.scoring_label)

  local first = records()[3].session
  assert_eq(first.user_seq, "dw")
  assert_eq(first.best_seq, "dw")
  assert_eq(first.outcome, "scored")
  assert_eq(first.kind, "mark")
  assert_eq(first.commands, { { keys = "dw", kind = "operator" } })
  assert_eq(records()[4].session.finished_wall_epoch, now)
end)

test("stats.log: the header comes first, then a stamp once, before its first session", function()
  h.use_temp_data_home()
  finish("a", 1)
  finish("b", 2)
  local bodies = {}
  for _, r in ipairs(records()) do bodies[#bodies + 1] = r.body end
  assert_eq(bodies, { "header", "stamp", "session", "session" })
end)

test("stats.log: another stamp's sessions count unless current only", function()
  h.use_temp_data_home()
  finish("old", os.time() - 1)
  local old_label = stats_query.summary({ current_only = true, weight = "effort", filter = {}, charted_size = 0 })
    .scoring_label
  h.with_patch({ { config, "RESULTS_CALCULATED", config.RESULTS_CALCULATED + 1 } }, function()
    finish("new", os.time())
    local all = stats_query.summary({ current_only = false, weight = "effort", filter = {}, charted_size = 0 })
    assert_eq(all.sessions.sessions, 2)
    assert_eq(all.hidden_runs, 0)
    local current = stats_query.summary({ current_only = true, weight = "effort", filter = {}, charted_size = 0 })
    assert_eq(current.sessions.sessions, 1)
    assert_eq(current.hidden_runs, 1)
    assert_true(current.scoring_label ~= old_label, "labels tell stamps apart")
  end)
end)

test("stats.log: a truncated last record is not read", function()
  h.use_temp_data_home()
  finish("whole", os.time())
  local fh = assert(io.open(stats_log.path(), "ab"))
  fh:write("\10\100partial")
  fh:close()
  assert_eq(stats_query.summary({ current_only = false, weight = "effort", filter = {}, charted_size = 0 }).sessions.sessions, 1)
end)

test("stats.log: the unstamped v1 log moves to legacy and is not read", function()
  local tmp = h.use_temp_data_home()
  local dir = tmp .. "/nvim/vimficiency"
  vim.fn.mkdir(dir, "p")
  vim.fn.writefile({ '{"v":1,"user_seq":"old"}' }, dir .. "/sessions.jsonl")

  finish("new", 1)
  assert_eq(stats_query.summary({ current_only = false, weight = "effort", filter = {}, charted_size = 0 }).recorded_sessions, 1)
  assert_true(vim.uv.fs_stat(dir .. "/sessions.jsonl") == nil, "v1 log moved away")
  assert_eq(vim.fn.readfile(dir .. "/legacy/sessions.v1.jsonl"), { '{"v":1,"user_seq":"old"}' })
end)

test("stats.log: a row's drill filter lists its sessions through ffi.stats.runs", function()
  h.use_temp_data_home()
  local now = os.time()
  finish("dw", now - 60)
  finish("de", now - 30)

  local day = stats_query.summary({ current_only = false, weight = "effort", filter = {}, charted_size = 0 }).sessions.days[1]
  local list = ffi_stats.runs({
    scope = {
      session_log = stats_log.path(),
      stamp = stats_log.stamp(),
      current_only = false,
      journal_dir = journal.dir(),
      sample_params = sampling.params(),
      weight = "effort",
      filter = day.drill,
      charted_size = 0,
    },
    order = "newest",
    offset = 0,
    limit = 10,
  })
  assert_eq(day.drill.source, "sessions")
  assert_eq(list.total, 2)
  assert_eq(list.runs[1].id, { run = "session", session = 1 })
  assert_eq(list.runs[1].user_keys, "de")
  assert_eq(list.runs[1].outcome, "scored")
  assert_eq(list.runs[2].wall_epoch, now - 60)
end)

test("stats.log: a session's row names its saved result, and the run lookup reads it", function()
  h.use_temp_data_home()
  local session_store = require("vimficiency.session.store")
  local now = os.time()
  finish("unsaved", now - 60)
  h.new_buf()
  h.seed_named("logrow", "test-log-row")
  session_store.convert_to_finished("test-log-row", h.finished_result("dw", {
    finished_wall_epoch = now, query = { nav_only = false, query_size = 70 },
  }))
  local filename = assert(session_store.get_saved_filename("logrow"))

  local scope = { current_only = false, weight = "effort", filter = {}, charted_size = 0 }
  scope.filter = stats_query.summary(scope).sessions.days[1].drill
  local rows = stats_query.runs(scope, "newest", false, 0, 10).runs
  assert_eq({ rows[1].saved_filename, rows[2].saved_filename }, { filename, "" })
  local edits = stats_query.summary(scope).sessions.breakdown.edit
  scope.filter = edits.sizes[2].drill
  local selected = stats_query.runs(scope, "newest", false, 0, 10)
  assert_eq(selected.total, 1)
  assert_eq(selected.runs[1].saved_filename, filename)
  assert_eq(assert(stats_query.run(selected.runs[1])).user_seq, "dw")
  assert_eq({ stats_query.run(rows[2]) }, { nil, "this session was not saved" })

  h.silence_notify(function() require("vimficiency.session.archive").rm(filename) end)
  assert_eq({ stats_query.run(rows[1]) }, { nil, "its saved result was removed" })
  session_store.remove("test-log-row")
end)

---@param user_typed_insert string|nil
---@return VF.Stats.CommandSummary
local function commands_after_ten_inserts(user_typed_insert)
  h.use_temp_data_home()
  local now = os.time()
  for ago = 1, 10 do
    stats_log.append("mark", h.finished_result("if()<C-g>U<Left><BS><Esc>", {
      user_cost = 3.0,
      finished_wall_epoch = now - ago,
      commands = { { keys = "if()<C-g>U<Left><BS><Esc>", kind = "insert" } },
      user_typed_insert = user_typed_insert,
      optimal_results = { { seq = "if)<Esc>", cost = 1.0 } },
    }))
  end
  return stats_query.summary({ current_only = false, weight = "effort", filter = {}, charted_size = 0 }).sessions.commands
end

test("stats.log: a session's insert text is the keys pressed in it, not the keys that ran", function()
  local commands = commands_after_ten_inserts("f(<BS>")
  assert_eq(commands.user_typed_chars, 20)
  assert_eq(commands.optimizer_typed_chars, 20)
  assert_eq(#commands.never, 1)
  assert_eq(commands.never[1].text, "<BS>")
  assert_eq(commands.never[1].user, 10)
end)

test("stats.log: pressing nothing in Insert mode still counts the optimizer's insert text", function()
  local commands = commands_after_ten_inserts("")
  assert_eq(commands.user_typed_chars, 0)
  assert_eq(commands.optimizer_typed_chars, 20)
end)

test("stats.log: a session without pressed insert keys counts no insert text", function()
  local commands = commands_after_ten_inserts(nil)
  assert_eq(commands.user_typed_chars, 0)
  assert_eq(commands.optimizer_typed_chars, 0)
end)

test("stats.log: the lowest-cost result is the best, and beating it still scores", function()
  local s = stats_log._for_test.session_of("mark", h.fake_result({
    user_cost = 1.0,
    optimal_results = {
      { seq = "hi",  cost = 8.0 },
      { seq = "lo",  cost = 2.0 },
    },
  }))
  assert_eq(s.outcome, "scored")
  assert_eq(s.best_cost, 2.0)
  assert_eq(s.best_seq, "lo")
end)

test("stats.log: the score is independent of how many suggestions are saved", function()
  local compute = require("vimficiency.session.compute")
  local store = require("vimficiency.session.store")
  h.use_temp_data_home()
  h.with_buf({ "abcdef" }, function(buf)
    local win = vim.api.nvim_get_current_win()
    vim.api.nvim_win_set_cursor(win, { 1, 0 })
    local active = h.seed_named("retention", "retention")
    for _ = 1, 5 do
      vim.cmd.normal({ bang = true, args = { "l" } })
      store.append_atom(active, {
        win = win, buf = buf, keys = "l", typed = "l", typed_insert = "", kind = "motion", lossy = false,
      })
    end
    local best
    for _, saved in ipairs({ 5, 0 }) do
      h.with_patch({ { config, "RESULTS_SAVED", saved } }, function()
        local result = assert(compute.compute_result_for_active(active, compute.capture_end_state(active)))
        if saved == 0 then
          assert_eq(#result.optimal_results, 0)
        else
          best = assert(result.optimal_results[1])
        end
        stats_log.append("mark", result)
        local entries = records()
        local row = entries[#entries].session
        assert_eq(row.outcome, "scored")
        assert_eq(row.best_cost, best.cost)
        assert_eq(row.best_seq, best.seq)
        assert_true(row.best_cost < row.user_cost)
      end)
    end
    store.remove(active.id)
  end)
end)

test("stats.log: no result and unbeaten are outcomes, not costs", function()
  local failed = stats_log._for_test.session_of("mark",
    h.fake_result({ optimal_results = {} }))
  assert_eq(failed.outcome, "no_result")
  local unbeaten = stats_log._for_test.session_of("mark",
    h.fake_result({ optimal_results = {}, unbeaten = true }))
  assert_eq(unbeaten.outcome, "unbeaten")
end)
