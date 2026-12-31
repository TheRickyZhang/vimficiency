module;
#include "Utils/CheckMacro.h"

module vf.Optimizer.CompositionOptimizer.CompositionSearchContext;

import std.compat;
import vf.Optimizer.DiffPlanner.VimDiff;
import vf.Optimizer.DiffPlanner.DiffAlgorithm;
import vf.Optimizer.DiffPlanner.MyersDiff;
import vf.Optimizer.SearchControl;
import vf.Utils.Debug;
import vf.Utils.PrettyText;

using namespace std;

namespace {

bool splitsCharacter(const vector<DiffState>& diffs, const Lines& from, const Lines& to) {
  CursorPos previousEnd, previousGoalEnd;
  auto inside = [](const Lines& lines, CursorPos pos) {
    return VimChar::head(lines[pos.line], pos.col) != pos.col;
  };
  for (const auto& diff : diffs) {
    const int rows = diff.beginPos.line - previousEnd.line;
    const CursorPos goalBegin{previousGoalEnd.line + rows, rows == 0
        ? previousGoalEnd.col + diff.beginPos.col - previousEnd.col : diff.beginPos.col};
    const auto goalEnd = DiffText::advancePositionByText(goalBegin, diff.insertedText);
    if (inside(from, diff.beginPos) || inside(from, diff.endPos) ||
        inside(to, goalBegin) || inside(to, goalEnd)) return true;
    previousEnd = diff.endPos;
    previousGoalEnd = goalEnd;
  }
  return false;
}

}  // namespace

CompositionSearchContext::CompositionSearchContext(
    const Lines& initialLines,
    const CursorPos& initialPos,
    const Lines& goalLines,
    const CursorPos& goalPos,
    string_view userSequence,
    const NavContext& navContext,
    const NavBoundary& boundary,
    const CompositionOptimizerParams& params,
    const Config& config,
    const std::vector<DiffState>* forcedDiffs,
    const SearchControl& control)
    : config(config),
      params(params),
      navContext(navContext),
      boundary(boundary),
      control(control),
      goalPos(goalPos),
      maxEffort(userSequence.empty()
                    ? std::numeric_limits<double>::max()
                    : getEffort(userSequence, config) * params.exploreFactor) {

  const bool timePhases = std::getenv("VIMFY_TIME_PHASES") != nullptr;
  auto phaseClock = std::chrono::steady_clock::now();
  auto phaseMark = [&](const char* name) {
    if (!timePhases) return;
    auto now = std::chrono::steady_clock::now();
    std::cerr << "[phase] " << name << ": "
              << std::chrono::duration<double, std::milli>(now - phaseClock).count()
              << " ms\n";
    phaseClock = now;
  };

  // Generate planned edit regions between start and end buffers.
  vector<DiffState> rawDiffs;
  if (forcedDiffs) {
    rawDiffs = *forcedDiffs;
  } else {
    switch (params.diffAlgorithm) {
      case DiffAlgorithm::VimDiff:
        rawDiffs = VimDiff::calculate(
            initialLines,
            goalLines,
            config,
            VimDiff::CostOptions{
                .moveDeleteScale = params.moveDeleteScale,
                .maxPrefixCount = params.maxPrefixCount,
            }).diffs;
        break;
      case DiffAlgorithm::MyersDiff:
        rawDiffs = MyersDiff::calculate(initialLines, goalLines);
        break;
      default:
        CHECK(false, "unknown composition diff algorithm");
    }
    // Byte-level planning can match only the lead byte of two different letters.
    if (splitsCharacter(rawDiffs, initialLines, goalLines)) {
      rawDiffs = {*DiffText::calculateContiguousResidualDiff(initialLines, goalLines)};
    }
  }
  phaseMark("diff generation");
  debug("diff algorithm:", DiffAlgorithm::name(params.diffAlgorithm));
  if (control.cancelRequested()) {
    aborted = true;
    return;
  }

  // Preserve the historical Myers processing-order heuristic. VimDiff is
  // intentionally forward-only, and forced partitions are taken literally.
  if (!forcedDiffs && params.diffAlgorithm == DiffAlgorithm::MyersDiff && !rawDiffs.empty()) {
    double distToFirst = distance(initialLines, initialPos, rawDiffs.front().beginPos);
    double distToLast = distance(initialLines, initialPos, rawDiffs.back().endPos);
    bool processForward = (distToFirst <= distToLast + 1.0);  // Slight bias toward forward

    if (!processForward) {
      std::reverse(rawDiffs.begin(), rawDiffs.end());
      debug("Processing edits in reverse order (backward)");
    }
  }

  // Build per-edit data from raw diffs
  edits.reserve(rawDiffs.size());
  for (auto& d : rawDiffs) {
    edits.push_back(PerEditData{std::move(d)});
  }

  debug("=== CompositionOptimizer setup ===");
  debug("totalEdits:", totalEdits(), " initialPos:", initialPos,
        " maxEffort:", maxEffort);
  if constexpr (DEBUG_ENABLED) {
    for (int i = 0; i < totalEdits(); i++) {
      const DiffState& d = edits[i].diffState;
      const char* kind = d.isPureInsertion() ? "INS" :
                         d.isPureDeletion()  ? "DEL" : "REP";
      debug("  diff[" + to_string(i) + "]:", kind,
            "at [" + to_string(d.beginPos.line) + "," + to_string(d.beginPos.col) + ")-["
            + to_string(d.endPos.line) + "," + to_string(d.endPos.col) + ")",
            "del='" + VF::prettify(d.deletedText) + "'",
            "ins='" + VF::prettify(d.insertedText) + "'");
    }
  }

  // Build intermediate buffer states
  linesAfterNEdits_ = calculateLinesAfterDiffs(initialLines);
  phaseMark("calculateLinesAfterDiffs");

  // Solve each edit region
  calculateTransformResults();
  phaseMark("calculateTransformResults");
  if (aborted) return;

  if constexpr (DEBUG_ENABLED) {
    debug("--- edit results ---");
    for (int i = 0; i < totalEdits(); i++) {
      const auto& er = edits[i].transformResult;
      int validCount = 0;
      double bestCost = numeric_limits<double>::max();
      for (const auto& bucket : er.getResults()) {
        if (!bucket.empty()) {
          validCount++;
          bestCost = min(bestCost, bucket[0].getCost());
        }
      }
      debug("  edit[" + to_string(i) + "]:",
            validCount, "results, best cost:",
            validCount > 0 ? bestCost : -1.0,
            "goalPos:", er.getGoalPos());
    }
  }

  // Compute J (join lines) plans
  computeJoinPlans();
  phaseMark("computeJoinPlans");
  if (control.cancelRequested()) {
    aborted = true;
    return;
  }

  if constexpr (DEBUG_ENABLED) {
    debug("--- join plans ---");
    for (int i = 0; i < totalEdits(); i++) {
      if (edits[i].joinPlan) {
        debug("  joinPlan[" + to_string(i) + "]: seq='" + edits[i].joinPlan->sequence.str() + "'",
              "effort:", edits[i].joinPlan->effort, "entryLine:", edits[i].joinPlan->entryLine,
              "goalPos:", edits[i].joinPlan->goalPos);
      }
    }
  }

  // Compute text object contexts for shortcuts
  computeTextObjectContexts();
  phaseMark("computeTextObjectContexts");

  if constexpr (DEBUG_ENABLED) {
    for (int i = 0; i < totalEdits(); i++) {
      if (edits[i].bracketQuoteContext.hasAnyValid()) {
        debug("  textObj[" + to_string(i) + "]: active on line",
              edits[i].bracketQuoteContext.line);
      }
    }
  }

  // Compute suffix sums for heuristic
  suffixEditCosts_ = computeSuffixEditCosts();
  phaseMark("computeSuffixEditCosts");

  if constexpr (DEBUG_ENABLED) {
    debug("--- suffix edit costs ---");
    for (int i = 0; i <= totalEdits(); i++) {
      debug("  suffixCost[" + to_string(i) + "]:", suffixEditCosts_[i]);
    }
  }
  debug("=== setup complete ===");
}

double CompositionSearchContext::heuristic(const CompositionState& s) const {
  // h(n) = distance to next edit region (or goalPos, post-final-edit)
  //      + suffix sum of edit costs
  // O(1) lookup for remaining edit costs
  const int editsCompleted = s.getEditsCompleted();
  double h = suffixEditCosts_[editsCompleted];

  CursorPos pos = s.getPos();
  const Lines& lines = getLinesAfter(editsCompleted);

  if (editsCompleted < totalEdits()) {
    // Add distance to next edit region with asymmetric penalty
    const DiffState& nextEdit = edits[editsCompleted].diffState;

    if (nextEdit.beginPos == nextEdit.endPos) {
      // Pure insertion: only beginPos is valid entry point
      if (pos != nextEdit.beginPos) {
        h += distance(lines, pos, nextEdit.beginPos);
      }
    } else {
      // Regular edit: half-open range [beginPos, endPos)
      if (pos < nextEdit.beginPos) {
        // Undershooting: normal cost to reach the edit
        h += distance(lines, pos, nextEdit.beginPos);
      } else if (pos >= nextEdit.endPos) {
        // Overshooting: endPos is one past valid, add 1 to distance for penalty
        h += params.overshootPenalty * (distance(lines, pos, nextEdit.endPos) + 1);
      }
      // else: inside range [beginPos, endPos), distance = 0
    }
  } else {
    // Post-final-edit nav segment: distance to the user's goalPos.
    if (pos != goalPos) h += distance(lines, pos, goalPos);
  }

  return params.effortWeight * s.getEffort() + params.distanceWeight * h;
}

CompositionSearchStats CompositionSearchContext::getStats(int resultsFound,
                                                          int pqRemaining,
                                                          bool fullyExplored) const {
  CompositionSearchStats stats;
  SearchStopReason stopReason = SearchStopReason::Unknown;

  if (resultsFound >= params.maxResults) {
    stopReason = SearchStopReason::MaxResultsFound;
  } else if (totalPops >= params.maxNodesPopped) {
    stopReason = SearchStopReason::MaxPopsReached;
  } else if (fullyExplored) {
    stopReason = SearchStopReason::FullyExplored;
  }

  stats.finalize(nodesProcessed,
                        totalPops,
                        resultsFound,
                        pqRemaining,
                        stopReason);
  stats.setDebugSummary(0, statesSkipped);
  stats.setNodeBreakdown(navNodesExplored, editNodesExplored);
  stats.setStatesOverEffortCap(statesOverEffortCap);

  return stats;
}

vector<double> CompositionSearchContext::computeSuffixEditCosts() const {
  int n = totalEdits();
  vector<double> suffixCosts(n + 1, 0.0);

  for (int i = n - 1; i >= 0; i--) {
    double medianCost;

    // All edits now have TransformResult (including pure insertions)
    const auto& editRes = edits[i].transformResult;
    vector<double> costs;
    for (const auto& bucket : editRes.getResults()) {
      if (!bucket.empty()) {
        costs.push_back(bucket[0].getCost());
      }
    }

    // Include J plan effort if available
    if (edits[i].joinPlan) {
      costs.push_back(edits[i].joinPlan->effort);
    }

    if (costs.empty()) {
      medianCost = 100.0;  // Fallback for empty results
    } else {
      size_t mid = costs.size() / 2;
      nth_element(costs.begin(), costs.begin() + mid, costs.end());
      medianCost = costs[mid];
    }

    suffixCosts[i] = suffixCosts[i + 1] + medianCost;
  }

  return suffixCosts;
}

void CompositionSearchContext::calculateTransformResults() {
  const bool timePhases = std::getenv("VIMFY_TIME_PHASES") != nullptr;
  for (size_t i = 0; i < edits.size(); i++) {
    if (control.cancelRequested()) {
      aborted = true;
      return;
    }
    const DiffState& diff = edits[i].diffState;
    int nodesExplored = 0;
    auto t0 = std::chrono::steady_clock::now();
    edits[i].transformResult = computeTransformResultForDiff(diff, params, config, &nodesExplored);
    editNodesExplored += nodesExplored;
    if (timePhases) {
      std::cerr << "[phase] diff " << i << " transform: "
                << std::chrono::duration<double, std::milli>(
                       std::chrono::steady_clock::now() - t0).count()
                << " ms, nodes=" << nodesExplored
                << ", del=" << diff.deletedText.size()
                << " ins=" << diff.insertedText.size()
                << " lines=" << (diff.endPos.line - diff.beginPos.line + 1) << "\n";
    }
  }
}

vector<Lines> CompositionSearchContext::calculateLinesAfterDiffs(
    const Lines& initialLines) {
  vector<Lines> result(totalEdits() + 1);
  result[0] = initialLines;

  OriginalDiffMapper mapper;

  for (int i = 0; i < totalEdits(); i++) {
    DiffState originalDiff = edits[i].diffState;
    edits[i].diffState = mapper.mapDiffToCurrent(
        originalDiff, initialLines, result[i]);

    result[i + 1] = MyersDiff::applyDiffState(edits[i].diffState, result[i]);
    mapper.recordApplied(originalDiff, initialLines);
  }

  return result;
}

void CompositionSearchContext::computeTextObjectContexts() {
  for (int i = 0; i < totalEdits(); i++) {
    edits[i].bracketQuoteContext = computeTextObjectContextForDiff(
        edits[i].diffState, linesAfterNEdits_[i], boundary.hasLinesAbove());
  }
}

// =============================================================================
// J (Join Lines) Plan Computation
// =============================================================================

void CompositionSearchContext::computeJoinPlans() {
  for (int i = 0; i < totalEdits(); i++) {
    int nodesExplored = 0;
    edits[i].joinPlan = computeJoinPlanForDiff(
        edits[i].diffState, linesAfterNEdits_[i], params, config, &nodesExplored);
    editNodesExplored += nodesExplored;
  }
}
