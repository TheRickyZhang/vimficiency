export module vf.Optimizer.TransformOptimizer.ChangeGoalHandler;

import std.compat;
export import vf.Optimizer.TransformOptimizer.TransformOptimizerParams;
export import vf.Optimizer.TransformOptimizer.TransformResult;
export import vf.Optimizer.SearchStats;
export import vf.Boundary.TransformBoundary;
export import vf.Effort.RunningEffort;
export import vf.Keyboard.Config;
export import vf.Keyboard.KeyedSequence;
export import vf.Optimizer.Result;
export import vf.Optimizer.SequenceBinding;
export import vf.Optimizer.TransformOptimizer.TransformState;
export import vf.Optimizer.TransformOptimizer.GoalHandlerTypes;
export import vf.Optimizer.TransformOptimizer.SuffixCache;
export import vf.Types.CharRange;
export import vf.Types.CursorPos;
export import vf.Types.LineRange;
export import vf.Types.Lines;

export {


struct ChangeGoalHandler {
  const Lines& effectiveLines;
  int leftColOffset;
  double effortWeight;
  const Config& config;
  const Lines& initialLines;
  const Lines& goalLines;
  const std::string& pre;
  const std::string& suf;
  const std::string& preSuf;

  KeyedSequence typed;
  RunningEffort typedEffort;
  SuffixCacheMap suffixCache;
  int cacheHits = 0;
  int cachePopulations = 0;

  IndentOptions indent;
  std::string_view goalFirstIndent;
  KeyedSequence typedAfterIndent;
  RunningEffort afterIndentEffort;

  // The line `o`/`O` opens once every line of the edit is gone.
  const KeyedSequence* openLine = nullptr;
  KeyedSequence typedOnOpenedLine;
  RunningEffort onOpenedLineEffort;

  ChangeGoalHandler(const Lines& effectiveLines, int leftColOffset, int rightColOffset,
                    double effortWeight, const Config& config,
                    const TransformBoundary& transformBoundary, const Lines& initialLines,
                    const Lines& goalLines, const std::string& pre,
                    const std::string& suf, const std::string& preSuf, const IndentOptions& indent);

  bool isGoalReached(const Lines& lines) const;
  bool isGoalReached(const TransformEditorState& state) const;
  bool isGoalReachedByLineChange(const Lines& lines, LineRange range) const;

  SuffixCacheHit findCachedSuffix(const TransformState& s);

  // Call when `goal` pops. A goal's path is only worth remembering once the
  // search has ranked it first; see dev/optimizer/transform-optimizer.md.
  void cacheSuffixesOfGoal(const TransformState& goal);

  TransformResult finalize(std::vector<std::vector<Result>>&& resultsByStart,
                      const Lines& initialLines, const Lines& goalLines,
                      const TransformOptimizerParams& params,
                      int bufferBeginLine, int bufferBeginCol, CursorPos goalPos,
                      TransformSearchStats stats,
                      std::vector<std::vector<CursorPos>>&& resultGoalPositions);

  Result resultFromClearedGoal(const TransformState& base) const;

  // Finishes `base` with the last delete `sourceCmd`, typing the goal text in
  // the cheapest way under `config`.
  GoalStates onClearingDelete(const TransformState& base, const SequenceBinding& sourceCmd,
                              const ClearingDelete& clearing) const;

  // Stateless command-form helpers — exposed so depth-1 frontiers
  // (TransformFrontier::enumerateDepth1DeletionStructurals) can convert
  // a deletion enumerated by TransformExplorer into its change-mode
  // analog without re-running the goal handler. `deleteToChangeChar`
  // covers `D`→`C`, `x`→`s`, `X`→`hs`, `dw`→`dwi`, generic `dX`→`cX`.
  // `deleteToChangeLine` covers `dd`→`cc` (or `0C` under autoindent
  // with leading whitespace) and counted variants.
  static KeyedSequence deleteToChangeChar(const SequenceBinding& sourceCmd);
  static KeyedSequence deleteToChangeLine(const SequenceBinding& sourceCmd,
                                          std::string_view lineContent, bool autoindent);

  // Every way to enter Insert where the typed text goes and join the shell's
  // lines. `prefixSize` is the length of the text before the edit. Without
  // `columnKnown`, every entry works from any column of the line.
  static std::vector<KeyedSequence> clearedShellEntries(
      const Lines& lines, CursorPos pos, int prefixSize, bool columnKnown = true);

  struct SuffixCommandInfo {
    bool isDotRepeat = false;
    bool updatesDotRepeat = false;
  };

private:
  // Keys from the last delete up to the typed text, and that text.
  struct Ending {
    KeyedSequence command;
    const KeyedSequence* typed = nullptr;
    const RunningEffort* typedEffort = nullptr;
    double penalty = 0.0;
    RunningEffort effort;
    double total = std::numeric_limits<double>::infinity();
  };

  bool isDotRepeat(const TransformState& base, const SequenceBinding& sourceCmd) const;

  // Static helpers
  static void appendOptionalCount(KeyedSequence& out, int count, const KeyedSequence& base);
  static KeyedSequence withOptionalCount(int count, const KeyedSequence& base);
  static RunningEffort mergeGoalSuffixEffort(const KeyedSequence& prefix,
                                             const RunningEffort& typedSuffixEffort,
                                             double completionPenalty,
                                             const Config& config);

  // Suffix cache helpers
  std::vector<RunningEffort> buildRawSuffixEfforts(const SuffixProgram& program,
                                                   const RunningEffort& terminalSuffixEffort,
                                                   int extraPenaltyIndex,
                                                   double extraPenalty) const;
  SuffixValue buildSuffixValueForNextIndex(
      const std::shared_ptr<const SuffixProgram>& suffixProgram,
      const std::vector<SuffixCommandInfo>& commandInfos,
      const std::vector<RunningEffort>& rawSuffixEfforts,
      int nextIndex,
      const DotRepeat& lastEdit) const;

  void keepCheaper(Ending& cheapest, const TransformState& base, KeyedSequence command,
                   const KeyedSequence& typedText, const RunningEffort& typedTextEffort,
                   double penalty) const;
  void offerChange(Ending& cheapest, const TransformState& base,
                   const SequenceBinding& sourceCmd, const ClearingDelete& clearing) const;
  void offerDeleteThenInsert(Ending& cheapest, const TransformState& base,
                             const KeyedSequence& deleteKeys, double penalty,
                             const ClearingDelete& clearing) const;
  void offerChangeWord(Ending& cheapest, const TransformState& base,
                       const SequenceBinding& sourceCmd, const ClearingDelete& clearing) const;
  TransformEditorState clearedState(const TransformEditorState& afterDelete) const;

  static CursorPos seedPositionForStart(int startIndex, const Lines& initialLines, int leftColOffset);
};

}  // export
