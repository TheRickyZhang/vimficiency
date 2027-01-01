#include "LuaExports/Api.h"
#include "proto/common.pb.h"
#include "proto/search.pb.h"

import std.compat;
import vf.LuaExports.Common;
import vf.LuaExports.Logic;
import vf.LuaExports.Payload;
import vf.LuaExports.AsyncJob;
import vf.LuaExports.AsyncJobRegistry;
import vf.Keyboard.Config;
import vf.Optimizer.Analyze;
import vf.Optimizer.DiffPlanner.DiffState;
import vf.Optimizer.Result;
import vf.Optimizer.SearchControl;
import vf.Types.Lines;
import vf.Utils.Debug;

using namespace std;
using namespace VF::LuaExports;

namespace {

Expected<SearchInputs> decodeAnalyze(const vf::search::AnalyzeRequest& req) {
  if (req.results_calculated() < 1)
    return unexpectedError("results_calculated must be positive");
  return logic::decodeSearchRequest(req);
}

void setSpan(vf::search::Span* out, const CursorPos& begin,
             const CursorPos& end) {
  out->set_begin_row(begin.line);
  out->set_begin_col(begin.col);
  out->set_end_row(end.line);
  out->set_end_col(end.col);
}

// Synchronous run of the full analyze entry point.
Proto runAnalyze(const SearchInputs& in, int resultsCalculated,
                 const Config& config, const SearchControl& control) {
  const auto start = chrono::steady_clock::now();
  const AnalyzeOutput analyzed = analyze(in, resultsCalculated, config, control);
  const chrono::duration<double, milli> elapsed = chrono::steady_clock::now() - start;

  // The worker thread's debug stream is thread-local, so it has to travel in
  // the result.
  string debug;
  if constexpr (DEBUG_ENABLED) {
    debug = consume_debug_output();
  }

  vf::search::AnalyzeResult msg;
  for (const Result& result : analyzed.results) {
    vf::search::Result* out = msg.add_results();
    out->set_seq(result.getSequence().view());
    out->set_cost(result.getCost());
  }
  msg.set_user_cost(analyzed.userCost);
  msg.set_unbeaten(analyzed.unbeaten);
  msg.set_analyze_ms(elapsed.count());
  // Both spans share begin (the common prefix is identical in both buffers).
  for (const DiffState& d : analyzed.diffs) {
    vf::search::DiffRegion* region = msg.add_diffs();
    setSpan(region->mutable_init(), d.beginPos, d.endPos);
    setSpan(region->mutable_goal(), d.beginPos,
            DiffText::advancePositionByText(d.beginPos, d.insertedText));
  }
  msg.set_dbg(debug);
  return proto(msg);
}

// Background analyze search. The job owns its inputs and a Config snapshot so
// the worker is independent of the request bytes and the main thread. The
// result is read once `vf_analyze_poll` observes `ready()`.
struct AnalyzeState {
  SearchInputs inputs;
  int resultsCalculated;
  Config config;
  Proto result;
};
using AnalyzeJob = AsyncJob<AnalyzeState>;

JobRegistry<AnalyzeJob>& analyzeJobs() {
  static JobRegistry<AnalyzeJob> jobs;
  return jobs;
}

} // namespace

void VF::LuaExports::cancelAnalyzeJobs() { analyzeJobs().cancelAll(); }

extern "C" {

VFByteSlice vf_build_search_request(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::search::BuildSearchRequest>(
      storage, request, request_len,
      [](const vf::search::BuildSearchRequest& req) -> ProtoResult {
        auto initialLines = payload::linesFrom(req.initial_lines());
        if (!initialLines) return unexpected(initialLines.error());
        auto goalLines = payload::linesFrom(req.goal_lines());
        if (!goalLines) return unexpected(goalLines.error());

        auto ends = logic::decodeSessionEnds(req);
        if (!ends) return unexpected(ends.error());
        if (req.padding() < 0 || req.max_search_lines() < 0)
          return unexpectedError("padding and max_search_lines must be non-negative");
        UntouchedRows untouched;
        if (req.has_untouched_above()) untouched.above = req.untouched_above();
        if (req.has_untouched_below()) untouched.below = req.untouched_below();
        if (untouched.above < 0 || untouched.below < 0) return unexpectedError("negative untouched rows");
        const SearchRegion region = computeSearchRegion(
            req.start_row(), req.end_row(), *initialLines, *goalLines, req.padding(), untouched);
        vf::search::BuildSearchResult result;
        const int rowDistance = region.paddedHeight() - 1;
        if (rowDistance > req.max_search_lines()) {
          result.set_exceeded_row_distance(rowDistance);
          return proto(result);
        }

        const SearchSlice slice = sliceSearch(
            *initialLines, *goalLines, *ends, req.user_seq(), req.user_typed(), region);

        vf::search::SearchRequest& msg = *result.mutable_search();
        for (const Line& line : slice.initialLines) msg.add_initial_lines(line);
        for (const Line& line : slice.goalLines) msg.add_goal_lines(line);
        msg.set_start_row(slice.ends.startRow);
        msg.set_start_col(slice.ends.startCol);
        msg.set_end_row(slice.ends.endRow);
        msg.set_end_col(slice.ends.endCol);
        msg.set_has_lines_above(slice.hasLinesAbove);
        msg.set_has_lines_below(slice.hasLinesBelow);
        msg.set_window_height(slice.ends.windowHeight);
        msg.set_scroll_amount(slice.ends.scrollAmount);
        if (slice.ends.screen.known()) {
          VF::LuaExports::logic::encodeScreen(*msg.mutable_screen(), slice.ends.screen);
          if (slice.ends.startCurswant) msg.set_start_curswant(*slice.ends.startCurswant);
        }
        if (req.has_indent()) *msg.mutable_indent() = req.indent();
        msg.set_user_seq(slice.userSeq);
        msg.set_user_typed(slice.userTyped);
        msg.mutable_query()->set_nav_only(slice.initialLines == slice.goalLines);
        msg.mutable_query()->set_query_size(region.querySize(*initialLines, *goalLines));
        return proto(result);
      });
}

VFByteSlice vf_analyze(const char* request, size_t request_len) {
  static string storage;

  return guardedRequest<vf::search::AnalyzeRequest>(
    storage, request, request_len,
    [](const vf::search::AnalyzeRequest& req) -> ProtoResult {
      auto inputs = decodeAnalyze(req);
      if (!inputs)
        return unexpected(inputs.error());

      return runAnalyze(*inputs, req.results_calculated(), g_config_internal,
                        SearchControl::NEVER_STOP);
    }
  );
}

// Kicks off the analyze search on a worker thread and returns a job id
// immediately. Poll with vf_analyze_poll until it stops returning pending.
VFByteSlice vf_analyze_start_async(const char* request, size_t request_len) {
  static string storage;
  return guardedRequest<vf::search::AnalyzeRequest>(
      storage, request, request_len,
      [](const vf::search::AnalyzeRequest& req) -> ProtoResult {
        auto inputs = decodeAnalyze(req);
        if (!inputs)
          return unexpected(inputs.error());

        auto job = std::make_unique<AnalyzeJob>(
            AnalyzeState{std::move(*inputs),
                         req.results_calculated(),
                         g_config_internal,
                         {}},
            req.deadline_ms(),
            [](AnalyzeState& s, const SearchControl& control) {
              s.result =
                  runAnalyze(s.inputs, s.resultsCalculated, s.config, control);
            });
        vf::JobHandle handle;
        handle.set_job_id(analyzeJobs().create(std::move(job)));
        return proto(handle);
      });
}

// Returns pending while the worker runs; once done, frees the job and returns
// the same result vf_analyze would produce, or the worker's failure.
VFByteSlice vf_analyze_poll(int job_id) {
  static string storage;
  return guardedPoll(storage, analyzeJobs(), job_id,
                     [](AnalyzeState& s) { return std::move(s.result); });
}

int vf_analyze_cancel(int job_id) {
  return noUnwind([&] { return analyzeJobs().cancel(job_id) ? 1 : 0; });
}
}
