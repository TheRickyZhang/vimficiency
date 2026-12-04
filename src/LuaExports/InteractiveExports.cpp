#include "LuaExports/Api.h"
#include "proto/common.pb.h"
#include "proto/explore.pb.h"

import std.compat;
import vf.LuaExports.Common;
import vf.LuaExports.Logic;
import vf.LuaExports.Payload;
import vf.LuaExports.ViewRegistry;
import vf.LuaExports.AsyncJob;
import vf.LuaExports.AsyncJobRegistry;
import vf.Explore.Explore;
import vf.Keyboard.Config;
import vf.Optimizer.Analyze;
import vf.Optimizer.OptimizerParamOverrides;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.Types.NavContext;
import vf.VimCore.Upstream.ScreenMotion;

using namespace std;
using namespace VF::LuaExports;

namespace {

using Explore::View;
using Explore::Outcome;

ViewRegistry g_registry;

Expected<SuggestionSortMode> suggestionSortMode(vf::explore::RecommendationsRequest::SortMode mode) {
  switch (mode) {
    case vf::explore::RecommendationsRequest::distance: return SuggestionSortMode::Distance;
    case vf::explore::RecommendationsRequest::score:    return SuggestionSortMode::Score;
    case vf::explore::RecommendationsRequest::effort:   return SuggestionSortMode::Effort;
    default: return unexpectedError("unknown recommendation sort_mode");
  }
}

void setPosition(vf::Position* out, int row, int col) {
  out->set_row(row);
  out->set_col(col);
}

vf::explore::Phase::Kind phaseKind(const Explore::Phase& phase) {
  return std::visit(Explore::overload{
      [](const Explore::Navigate&)  { return vf::explore::Phase::Navigate; },
      [](const Explore::Transform&) { return vf::explore::Phase::Transform; },
      [](const Explore::Insert&)    { return vf::explore::Phase::Insert; },
  }, phase);
}

// The UI decides whether to render `target_range` based on phase (e.g. hidden
// during Insert).
Proto stateMessage(const View& v) {
  const CharRange target = v.currentTargetRange();
  const Explore::State& st = v.state();
  vf::explore::State msg;
  msg.mutable_phase()->set_kind(phaseKind(st.phase));
  msg.mutable_phase()->set_edit_index(Explore::phaseIndex(st.phase));
  msg.set_is_completed(v.isCompleted());
  setPosition(msg.mutable_cursor(), st.cursor.line, st.cursor.col);
  if (v.screen().known()) msg.set_curswant(st.cursor.targetCol);
  msg.set_total_edits(v.totalEdits());
  msg.set_cost(st.cost);
  msg.set_seq(st.seq);
  msg.set_can_undo(v.canUndo());
  msg.set_can_redo(v.canRedo());
  setPosition(msg.mutable_target_range()->mutable_begin_pos(), target.begin.line, target.begin.col);
  setPosition(msg.mutable_target_range()->mutable_end_pos(), target.end.line, target.end.col);
  return proto(msg);
}

// The new view state is read separately via vf_explore_state — Lua callers
// refresh state after every action anyway.
Proto outcomeMessage(const Outcome& outcome) {
  vf::explore::ApplyResult msg;
  if (outcome.has_value()) {
    msg.mutable_applied();
  } else {
    msg.mutable_rejected()->set_reason(outcome.error().reason);
  }
  return proto(msg);
}

Proto recommendationsMessage(const vector<Suggestion>& recs) {
  vf::explore::Recommendations msg;
  for (const Suggestion& item : recs) {
    vf::explore::Recommendation* rec = msg.add_items();
    rec->set_text(item.token);
    rec->set_cost_diff(item.costDiff);
    rec->set_distance(item.distance);
    rec->set_score(item.score);
    setPosition(rec->mutable_landing(), item.landingPos.line, item.landingPos.col);
    rec->set_literal_text(item.literalText);
  }
  return proto(msg);
}

Proto headerRowsMessage(const View& v) {
  const auto rows = v.headerRows();
  vf::explore::HeaderRows msg;
  for (const auto& row : rows.explored) msg.add_explored(row);
  for (const auto& result : rows.optimal) {
    vf::explore::HeaderRows::Result* out = msg.add_optimal();
    for (const auto& row : result) out->add_rows(row);
  }
  return proto(msg);
}

struct ExploreState {
  Explore::PlanRequest request;
  CompositionTraceResult trace;
};
using ExploreJob = AsyncJob<ExploreState>;

JobRegistry<ExploreJob>& exploreJobs() {
  static JobRegistry<ExploreJob> jobs;
  return jobs;
}

unordered_map<int, int> g_reconfigureJobs;

int startPlan(Explore::PlanRequest request, int deadlineMs) {
  return exploreJobs().create(make_unique<ExploreJob>(
      ExploreState{std::move(request), {}}, deadlineMs,
      [](ExploreState& s, const SearchControl& control) {
        s.trace = s.request.compute(control);
      }));
}

auto reconfigureJob(int jobId) {
  return ranges::find_if(g_reconfigureJobs, [jobId](const auto& entry) {
    return entry.second == jobId;
  });
}

Proto jobHandle(int jobId) {
  vf::JobHandle handle;
  handle.set_job_id(jobId);
  return proto(handle);
}

}  // namespace

void VF::LuaExports::closeExploreViewsAndJobs() {
  exploreJobs().cancelAll();
  g_reconfigureJobs.clear();
  g_registry.clear();
}

extern "C" {

VFByteSlice vf_explore_start_async(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::explore::StartRequest>(
      storage, request, request_len, [](const vf::explore::StartRequest& req) -> ProtoResult {
        auto inputs = logic::decodeSearchRequest(req);
        if (!inputs) return unexpected(inputs.error());
        CompositionOptimizerParams compositionParams =
            inputs->overrides.resolved(CompositionOptimizerParams{});
        compositionParams.transform.indent = inputs->indent;

        auto context = make_shared<const Explore::PlanInputs>(Explore::PlanInputs{
            std::move(inputs->initialLines), inputs->initialPos,
            std::move(inputs->goalLines), inputs->goalPos,
            std::move(inputs->boundary), inputs->navContext, g_config_internal,
            std::move(inputs->userTyped)});
        return jobHandle(startPlan({std::move(context), std::move(compositionParams)}, req.deadline_ms()));
      });
}

// Returns pending while the worker runs; once done, frees the job and either
// builds the View from the precomputed plan, registers it and returns the
// view_id, or returns the worker's failure.
VFByteSlice vf_explore_poll(int job_id) {
  static string storage;
  if (reconfigureJob(job_id) != g_reconfigureJobs.end()) {
    return guarded(storage, []() -> ProtoResult { return unexpectedError("expected an Explore open job"); });
  }
  return guardedPoll(storage, exploreJobs(), job_id, [](ExploreState& s) {
    vf::explore::ViewHandle handle;
    handle.set_view_id(g_registry.create(std::move(s.request), std::move(s.trace)));
    return proto(handle);
  });
}

int vf_explore_cancel(int job_id) {
  return noUnwind([&] {
    auto it = reconfigureJob(job_id);
    if (it != g_reconfigureJobs.end()) g_reconfigureJobs.erase(it);
    return exploreJobs().cancel(job_id) ? 1 : 0;
  });
}

int vf_explore_destroy(int view_id) {
  return noUnwind([&] {
    auto job = g_reconfigureJobs.extract(view_id);
    if (job) exploreJobs().cancel(job.mapped());
    return g_registry.destroy(view_id) ? 1 : 0;
  });
}

VFByteSlice vf_explore_state(int view_id) {
  static string storage;
  return guarded(storage, [&] { return g_registry.with(view_id, stateMessage); });
}

VFByteSlice vf_explore_recommendations(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::explore::RecommendationsRequest>(
      storage, request, request_len,
      [](const vf::explore::RecommendationsRequest& req) -> ProtoResult {
        if (req.max_count() < 0) return unexpectedError("max_count must be non-negative");
        auto sort = suggestionSortMode(req.sort_mode());
        if (!sort) return unexpected(sort.error());
        auto overrides = logic::parseOverrides(req.optimizer_overrides());
        if (!overrides) return unexpected(overrides.error());
        return g_registry.with(req.view_id(), [&](View& v) {
          return recommendationsMessage(v.recommendations(
              req.max_count(), &*overrides, *sort));
        });
      });
}

VFByteSlice vf_explore_reconfigure_start_async(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::explore::ReconfigurePlanRequest>(
      storage, request, request_len,
      [](const vf::explore::ReconfigurePlanRequest& req) -> ProtoResult {
        if (req.deadline_ms() < 0) return unexpectedError("deadline_ms must be non-negative");
        auto overrides = logic::parseOverrides(req.optimizer_overrides());
        if (!overrides) return unexpected(overrides.error());
        return g_registry.with(req.view_id(), [&](View& v) -> ProtoResult {
          optional<ScreenLayout> screen;
          if (req.has_screen() || req.has_unknown_screen()) {
            auto decoded = logic::decodeScreen(req);
            if (!decoded) return unexpected(decoded.error());
            screen = *decoded;
          }
          auto request = v.planRequest(overrides->resolved(CompositionOptimizerParams{}), screen);
          int& pending = g_reconfigureJobs[req.view_id()];
          int jobId = startPlan(std::move(request), req.deadline_ms());
          if (pending) exploreJobs().cancel(pending);
          pending = jobId;
          return jobHandle(jobId);
        });
      });
}

VFByteSlice vf_explore_reconfigure_poll(int job_id) {
  static string storage;
  auto pending = reconfigureJob(job_id);
  if (pending == g_reconfigureJobs.end()) {
    return guarded(storage, [&]() -> ProtoResult { return unexpectedError("unknown job_id " + to_string(job_id)); });
  }
  if (exploreJobs().running(job_id)) return storePending(storage);
  int viewId = pending->first;
  g_reconfigureJobs.erase(pending);
  return guardedPoll(storage, exploreJobs(), job_id, [viewId](ExploreState& s) {
    return g_registry.with(viewId, [&](View& v) {
      vf::explore::ReconfigurePlanResult msg;
      msg.set_reset(v.applyPlan(std::move(s.request), std::move(s.trace)));
      return proto(msg);
    });
  });
}

VFByteSlice vf_explore_current_lines(int view_id) {
  static string storage;
  return guarded(storage, [&] {
    return g_registry.with(view_id, [](View& v) {
      vf::Lines msg;
      for (const auto& line : v.state().lines) msg.add_lines(line);
      return proto(msg);
    });
  });
}

VFByteSlice vf_explore_accept_snapshot(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::explore::SnapshotRequest>(
      storage, request, request_len, [](const vf::explore::SnapshotRequest& req) -> ProtoResult {
        auto liveLines = payload::linesFrom(req.lines());
        if (!liveLines) return unexpected(liveLines.error());
        return g_registry.with(req.view_id(), [&](View& v) {
          CursorPos pos(req.cursor().row(), req.cursor().col());
          if (v.screen().known() && pos.line >= 0 && pos.line < ssize(*liveLines)) {
            pos.targetCol = req.has_curswant() ? req.curswant() : VimCore::cursorDisplayCol(
                (*liveLines)[pos.line], pos.col, v.screen().tabstop).value_or(pos.col);
          }
          return outcomeMessage(v.acceptSnapshot(*liveLines, pos,
              req.raw_keys(),
              req.insert_mode()));
        });
      });
}

VFByteSlice vf_explore_undo(int view_id) {
  static string storage;
  return guarded(storage, [&] {
    return g_registry.with(view_id, [](View& v) { return outcomeMessage(v.undo()); });
  });
}

VFByteSlice vf_explore_redo(int view_id) {
  static string storage;
  return guarded(storage, [&] {
    return g_registry.with(view_id, [](View& v) { return outcomeMessage(v.redo()); });
  });
}

VFByteSlice vf_explore_header_rows(int view_id) {
  static string storage;
  return guarded(storage, [&] { return g_registry.with(view_id, headerRowsMessage); });
}

}  // extern "C"
