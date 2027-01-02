// TransformOptimizer: A* search for optimal Vim editing sequences
//
// Uses A* search over (buffer, position, mode) states to find optimal
// ways to transform text. The deletion search finds optimal ways to
// clear buffer from any starting position.

module;
#include <cassert>

module vf.Optimizer.TransformOptimizer.TransformOptimizer;

import std.compat;
import vf.Optimizer.TransformOptimizer.ChangeGoalHandler;
import vf.Optimizer.TransformOptimizer.TransformExplorer;
import vf.Optimizer.TransformOptimizer.TransformPostExplorerEmissions;
import vf.Optimizer.TransformOptimizer.TransformTransitionDispatcher;
import vf.Optimizer.FrontierCommon;
import vf.Keyboard.KeyedSequence;

using namespace std;

// =============================================================================
// Internal Helpers
// =============================================================================

namespace {

void maybeMarkStartExhausted(const vector<int>& pendingByStart,
                             vector<char>& startActive,
                             int& terminalStarts,
                             int idx) {
  if (!startActive[idx] || pendingByStart[idx] != 0) return;
  startActive[idx] = false;
  terminalStarts++;
}

struct DeletionGoalHandler {
  const string& preSuf;

  DeletionGoalHandler(const Lines&, int, int,
                      double, const Config&,
                      const TransformBoundary&,
                      const Lines&, const Lines&,
                      const string&, const string&, const string& preSuf, const IndentOptions&)
      : preSuf(preSuf) {}

  bool isGoalReached(const Lines& lines) const {
    return lines.size() == 1 && lines[0] == preSuf;
  }

  SuffixCacheHit findCachedSuffix(const TransformState&) { return {}; }

  TransformResult finalize(vector<vector<Result>>&& resultsByStart, const Lines& initialLines,
                      const Lines&, const TransformOptimizerParams&,
                      int bufferBeginLine, int bufferBeginCol, CursorPos goalPos,
                      TransformSearchStats stats,
                      vector<vector<CursorPos>>&& resultGoalPositions) {
    return TransformResult(
        std::move(resultsByStart), std::move(stats), initialLines,
        bufferBeginLine, bufferBeginCol, goalPos, std::move(resultGoalPositions));
  }
};

} // anonymous namespace

template<bool Capture>
struct PureDeletionGoalCapture;

template<>
struct PureDeletionGoalCapture<false> {
  explicit PureDeletionGoalCapture(int) {}

  void onResult(int, const CursorPos&) {}
  void replaceResult(int, size_t, const CursorPos&) {}

  vector<vector<CursorPos>> takeGoals(int) { return {}; }
};

template<>
struct PureDeletionGoalCapture<true> {
  vector<vector<CursorPos>> goalPosByStart;

  explicit PureDeletionGoalCapture(int totalPositions)
      : goalPosByStart(static_cast<size_t>(totalPositions)) {}

  void onResult(int idx, const CursorPos& pos) {
    goalPosByStart[static_cast<size_t>(idx)].push_back(pos);
  }

  void replaceResult(int idx, size_t resultIndex, const CursorPos& pos) {
    auto& bucket = goalPosByStart[static_cast<size_t>(idx)];
    assert(resultIndex < bucket.size());
    bucket[resultIndex] = pos;
  }

  vector<vector<CursorPos>> takeGoals(int bufferBeginLine) {
    for (auto& bucket : goalPosByStart) {
      for (CursorPos& p : bucket) {
        p.line += bufferBeginLine;
      }
    }
    return std::move(goalPosByStart);
  }
};

// =============================================================================
// =============================================================================
// optimizeImpl - unified template for both pure deletion and full edit
// =============================================================================

template<bool PureDeletion>
TransformResult TransformOptimizer::optimizeImpl(const Lines &initialLines, const Lines &goalLines,
                                       const TransformBoundary& transformBoundary, TransformOptimizerParams params,
                                       int bufferBeginLine, int bufferBeginCol,
                                       CursorPos goalPos) {
  assert(!initialLines.empty() && "empty startlines should be handled in compositionEditor by i, a, o, O");
  params.maxResultsPerStartPos = max(1, params.maxResultsPerStartPos);

  const int leftColOffset = transformBoundary.leftColOffset();
  const int rightColOffset = transformBoundary.rightColOffset();
  const double effortWeight = params.effortWeight;

  // Effective lines = boundary prefix + edit region + boundary suffix.
  // Same wrapping the depth-1 frontier (TransformFrontier) uses, via the
  // shared `withBoundary` so both stay in lockstep.
  Lines effectiveLines = transformBoundary.withBoundary(initialLines);
  const auto& pre = transformBoundary.prefix();
  const auto& suf = transformBoundary.suffix();

  TransformExplorer explorer(transformBoundary, params, config, bank, leftColOffset, rightColOffset);

  TransformPriorityQueue pq;
  TransformCostMap costMap;
  const int totalPositions = initialLines.totalPositions();
  vector<int> pendingByStart(totalPositions, 0);
  vector<char> startActive(totalPositions, true);

  int terminalStarts = 0;
  int totalPops = 0;
  int resultsFound = 0;
  int uniquePositionsCovered = 0;
  TransformSearchStats stats;

  TransformStateFactory states(config, effortWeight);
  const string preSuf = pre + suf;

  vector<vector<Result>> resultsByStart(totalPositions);
  PureDeletionGoalCapture<PureDeletion> goalCapture(totalPositions);

  using ModeType = std::conditional_t<PureDeletion, DeletionGoalHandler, ChangeGoalHandler>;
  static_assert(GoalHandlerCore<ModeType>);
  static_assert(PureDeletion || ChangeGoalEmitter<ModeType>);
  ModeType mode(effectiveLines, leftColOffset, rightColOffset, effortWeight,
                config, transformBoundary, initialLines, goalLines,
                pre, suf, preSuf, params.indent);

  double typedTerm = 0.0;
  if constexpr (!PureDeletion) {
    typedTerm = params.typedWeight * effortWeight * mode.typedEffort.getEffort();
  }
  const TransformHeuristic heuristic{
      params.distanceWeight, params.colExponent, params.breakCost, params.breakExponent,
      typedTerm, leftColOffset, rightColOffset};
  const double startPriority = heuristic(effectiveLines);
  int startIndex = 0;
  for (int line = 0; line <= initialLines.lastLine(); line++) {
    for (int col = 0; col < initialLines[line].effectiveSize(); col++) {
      int effCol = col + (line == 0 ? leftColOffset : 0);
      if (!effectiveLines.contains({line, effCol})) {
        startIndex++;
        continue;
      }
      pendingByStart[startIndex]++;
      pq.push(states.initial(effectiveLines, CursorPos(line, effCol), startIndex, startPriority));
      startIndex++;
    }
  }
  for (int i = 0; i < totalPositions; i++) {
    if (pendingByStart[i] == 0) {
      startActive[i] = false;
      terminalStarts++;
    }
  }

  // A start with no solution would otherwise search its whole space, so each
  // start is cut off at a multiple of the work the hardest solved start took.
  vector<int> nodesByStart(totalPositions, 0);
  int hardestSolvedNodes = 0;
  vector<Result> cheapestQueuedGoalByStart(totalPositions);

  // False when the start is closed or already holds this sequence.
  auto commitResult = [&](int idx, Result result) {
    if (!startActive[idx]) return false;
    auto& bucket = resultsByStart[idx];
    if (static_cast<int>(bucket.size()) >= params.maxResultsPerStartPos) return false;
    for (const Result& held : bucket) {
      if (held.getSequence() == result.getSequence()) return false;
    }

    bool firstForStart = bucket.empty();
    bucket.push_back(std::move(result));
    resultsFound++;
    if (firstForStart) {
      uniquePositionsCovered++;
      hardestSolvedNodes = max(hardestSolvedNodes, nodesByStart[idx]);
    }
    if (static_cast<int>(bucket.size()) == params.maxResultsPerStartPos) {
      startActive[idx] = false;
      terminalStarts++;
    }
    return true;
  };

  auto recordResult = [&](const TransformState& state, Result result, bool captureGoalPos) {
    // Without a captured goal the landing is the fixed goalPos, which cannot follow curswant.
    EntryCurswant entryCurswant = state.getEntryCurswant();
    if (!captureGoalPos && entryCurswant == EntryCurswant::Followed) {
      entryCurswant = EntryCurswant::Required;
    }
    result.setEntryCurswant(entryCurswant);
    const int idx = state.getStartIndex();
    if (commitResult(idx, std::move(result)) && captureGoalPos) {
      goalCapture.onResult(idx, state.getPos());
    }
  };

  using DispatchType = TransformTransitionDispatcher<PureDeletion, ModeType>;
  TrialEdits trial{TransformEditorState(effectiveLines, CursorPos(0, 0)),
                   TransformEditorState(effectiveLines, CursorPos(0, 0))};

  while (!pq.empty() &&
         terminalStarts < totalPositions &&
         resultsFound < params.maxResults &&
         totalPops < params.maxNodesPopped) {
    TransformState s = Search::popBest(pq);
    totalPops++;
    int activeStart = s.getStartIndex();
    assert(pendingByStart[activeStart] > 0 && "pendingByStart underflow");
    pendingByStart[activeStart]--;

    if (!startActive[activeStart]) continue;

    auto costIt = costMap.find(s.getKey());
    if (costIt != costMap.end() && costIt->second.cost < s.getCost() - 1e-9) {
      stats.incrementStatesSkipped();
      ::maybeMarkStartExhausted(pendingByStart, startActive, terminalStarts, activeStart);
      continue;
    }

    nodesByStart[activeStart]++;
    if (uniquePositionsCovered > 0 &&
        nodesByStart[activeStart] > params.startWorkFactor * hardestSolvedNodes) {
      transformTraceSink(TransformTraceEvent::WorkCutoff, s);
      startActive[activeStart] = false;
      terminalStarts++;
      continue;
    }

    stats.incrementNodesExplored();
    const CursorPos pos = s.getPos();
    const Lines& lines = s.getLines();
    stats.maybeRecordExploredState(pos.line, pos.col, s.getEffort(), string_view(s.getSeq()));

    bool reachedGoal = false;
    if constexpr (PureDeletion) {
      reachedGoal = mode.isGoalReached(lines);
    } else {
      reachedGoal = mode.isGoalReached(s.getEditorState());
    }

    if (reachedGoal) {
      transformTraceSink(TransformTraceEvent::Goal, s);
      if constexpr (PureDeletion) {
        recordResult(s, Result(Sequence(s.getSeq()), s.getRunningEffort()), true);
      } else {
        mode.cacheSuffixesOfGoal(s);
        // emitEditGoal-pushed states already contain the typed completion in
        // their seq (and set lastEdit_). Initial / nav-only states whose
        // source already matched the cleared shell have not typed yet.
        Result result = s.hasLastEdit()
            ? Result(Sequence(s.getSeq()), s.getRunningEffort())
            : mode.resultFromClearedGoal(s);
        recordResult(s, std::move(result), false);
      }
      ::maybeMarkStartExhausted(pendingByStart, startActive, terminalStarts, activeStart);
      continue;
    }

    assert(pos.line >= 0 && pos.line <= lines.lastLine() &&
           "non-goal edit state must have in-bounds cursor line");

    // A hit records a result now, long before a queued goal would pop: this
    // state popped on its prefix cost, and that early result is what bounds the
    // other starts' work. So the hit is only a trigger. A goal already queued
    // for this start that beats the cached completion is recorded in its place.
    if (SuffixCacheHit cached = mode.findCachedSuffix(s); cached.suffix) {
      transformTraceSink(TransformTraceEvent::CacheHit, s);
      // The cached suffix was simulated from the column this prefix produced.
      const bool prefixIgnoresCurswant =
          s.getPathTail() && s.getEntryCurswant() == EntryCurswant::Ignored;
      Result completion(
          Sequence(s.getSeq() + cached.suffix->seq.str()),
          RunningEffort::merge(s.getRunningEffort(), *cached.effort, config),
          prefixIgnoresCurswant ? EntryCurswant::Ignored : EntryCurswant::Required);
      const Result& queued = cheapestQueuedGoalByStart[activeStart];
      const bool queuedWins =
          !queued.getSequence().empty() && queued.getCost() < completion.getCost();
      if (queuedWins) completion = queued;
      commitResult(activeStart, std::move(completion));
      ::maybeMarkStartExhausted(pendingByStart, startActive, terminalStarts, activeStart);
      continue;
    }
    transformTraceSink(TransformTraceEvent::Expand, s);
    DispatchType dispatch{
        mode,         s,           stats,         pq,
        costMap,      pendingByStart, startActive, bank,
        transformBoundary, states,   heuristic,
        leftColOffset, rightColOffset, explorer.maxLinewiseDeleteCount(lines),
        cheapestQueuedGoalByStart,
        params.maxResultsPerStartPos, trial};

    auto onDeletion = [&](const ResolvedEditAction& action,
                          const SequenceBinding& cmd) {
      dispatch.deleteResolved(action, cmd);
    };
    auto onJoin = [&](bool sp, const SequenceBinding& cmd) { dispatch.joinLines(sp, cmd); };
    auto onCountedJoin = [&](bool addSpace, const SequenceBinding& sourceCmd) {
      dispatch.joinCountedLines(addSpace, sourceCmd);
    };

    bool inSuffixRegion = pos.line == lines.lastLine() &&
                          rightColOffset > 0 &&
                          pos.col + rightColOffset >= lines.getSize(pos.line);
    if (inSuffixRegion) {
      int firstSuffixCol = lines.getSize(pos.line) - rightColOffset;
      if (pos.col == firstSuffixCol && firstSuffixCol > 0) {
        explorer.exploreWordEdits(
            Edit::EXCLUSIVE_BACKWARD_WORD_EDITS, pos, lines, onDeletion);
      }
      if (pos.col > 0 && firstSuffixCol > 0) {
        dispatch.moveByMotion(CursorPos(pos.line, VimChar::previous(lines[pos.line], pos.col)),
                              SequenceBinding(KeyedSequence::h, bank[KSId::h]),
                              EntryCurswant::Ignored);
      }
      if (s.getPathTail() && pos.line > 0) {
        int newCol = VimCore::clampCol(lines, pos.targetCol, pos.line - 1);
        dispatch.moveByMotion(CursorPos(pos.line - 1, newCol, pos.targetCol),
                              SequenceBinding(KeyedSequence::k, bank[KSId::k]),
                              EntryCurswant::Required);
      }
      continue;
    }
    if (pos.line == 0 && pos.col < leftColOffset) {
      if (lines.getSize(0) == leftColOffset) {
        explorer.exploreJoinCommands(pos, lines, onJoin);
        explorer.exploreCountedJoinCommands(pos, lines, params.minPrefixCount, onCountedJoin);
      }
      if (pos.col < lines[0].lastCol() && lines.getSize(0) > leftColOffset) {
        dispatch.moveByMotion(CursorPos(0, VimChar::next(lines[0], pos.col)),
                              SequenceBinding(KeyedSequence::l, bank[KSId::l]),
                              EntryCurswant::Ignored);
      }
      if (lines.lastLine() > 0) {
        int newCol = VimCore::clampCol(lines, pos.targetCol, 1);
        dispatch.moveByMotion(CursorPos(1, newCol, pos.targetCol),
                              SequenceBinding(KeyedSequence::j, bank[KSId::j]),
                              EntryCurswant::Required);
      }
      continue;
    }

    sweepExplorerStructurals(
        explorer, s, lines, pos, leftColOffset, rightColOffset,
        params.minPrefixCount,
        onDeletion, onJoin,
        [&](LineRange range, const SequenceBinding& sourceCmd) {
          dispatch.deleteResolved(
              ResolvedEditAction(VimCore::ResolvedDeleteRange::linewise(range), true), sourceCmd);
        },
        onCountedJoin);
    ::maybeMarkStartExhausted(pendingByStart, startActive, terminalStarts, activeStart);
  }

  stats.finalize(totalPops,
                            resultsFound,
                            uniquePositionsCovered,
                            static_cast<int>(pq.size()),
                            terminalStarts,
                            totalPositions,
                            params.maxResults,
                            params.maxNodesPopped,
                            pq.empty());

  if constexpr (PureDeletion) {
    auto visual = TransformPostExplorer::tryVisualDelete(
        effectiveLines, leftColOffset, rightColOffset,
        params, config);
    if (visual) {
      auto& bucket = resultsByStart[0];
      if (bucket.empty()) {
        bucket.push_back(std::move(visual->result));
        goalCapture.onResult(0, visual->goalPos);
      } else {
        auto bestIt = std::min_element(
            bucket.begin(), bucket.end(),
            [](const Result& a, const Result& b) {
              return a.getCost() < b.getCost();
            });
        if (visual->result.getCost() < bestIt->getCost()) {
          size_t resultIndex = static_cast<size_t>(bestIt - bucket.begin());
          *bestIt = std::move(visual->result);
          goalCapture.replaceResult(0, resultIndex, visual->goalPos);
        }
      }
    }
  }

  return mode.finalize(
      std::move(resultsByStart), initialLines, goalLines, params,
      bufferBeginLine, bufferBeginCol, goalPos, std::move(stats),
      goalCapture.takeGoals(bufferBeginLine));
}
// Explicit template instantiations
template TransformResult TransformOptimizer::optimizeImpl<false>(
    const Lines&, const Lines&, const TransformBoundary&, TransformOptimizerParams, int, int, CursorPos);
template TransformResult TransformOptimizer::optimizeImpl<true>(
    const Lines&, const Lines&, const TransformBoundary&, TransformOptimizerParams, int, int, CursorPos);

// =============================================================================
// Public dispatchers
// =============================================================================

TransformResult
TransformOptimizer::optimizeTransform(
    const Lines &initialLines, const Lines &goalLines,
    const TransformBoundary& transformBoundary, TransformOptimizerParams params,
    int bufferBeginLine, int bufferBeginCol, CursorPos goalPos) {
  assert(initialLines != goalLines);
  assert(!initialLines.empty());
  bool pureDeletionGoal = goalLines.empty() ||
                          (goalLines.size() == 1 && goalLines[0].empty());
  assert(!pureDeletionGoal &&
         "optimizeTransform does not accept empty goalLines; use optimizePureDeletion for pure deletions");
  return optimizeImpl<false>(initialLines, goalLines, transformBoundary, params,
                             bufferBeginLine, bufferBeginCol, goalPos);
}

TransformResult TransformOptimizer::optimizePureDeletion(
    const Lines& initialLines,
    const TransformBoundary& transformBoundary,
  TransformOptimizerParams params,
  int bufferBeginLine,
  int bufferBeginCol,
  CursorPos goalPos) {
  assert(!initialLines.empty());
  return optimizeImpl<true>(
      initialLines, Lines{}, transformBoundary, params,
      bufferBeginLine, bufferBeginCol, goalPos);
}
