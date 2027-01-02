export module vf.Optimizer.TransformOptimizer.TransformState;

import std.compat;
import vf.Utils.HashCombine;
export import vf.Keyboard.Config;
export import vf.Effort.RunningEffort;
export import vf.Interpreter.EditInterpreter;
export import vf.Keyboard.KeyedSequence;
export import vf.Optimizer.Result;
export import vf.Optimizer.SequenceBinding;
export import vf.Types.LineRange;
export import vf.Types.Mode;
export import vf.Types.CursorPos;
export import vf.Types.CharRange;
export import vf.Types.Lines;
export import vf.VimCore.VimCore;
export import vf.VimCore.VimEditUtils;

export {

// =============================================================================
// TransformStateKey - for visited state tracking in A* search
// =============================================================================
//
// `targetCol` (Vim's curswant — the column the user wanted before vertical
// motion) is *deliberately omitted* from this key. See SuffixKey for the
// parallel omission; the invariant below is shared. A caller's curswant at
// entry is handled separately, by EntryCurswant on each Result.
//
// The invariant. No two reachable states share the same
// (linesHash, lineCount, line, col, mode, startIndex) tuple while differing
// in `targetCol`. This holds today because every search arm either:
//   (a) re-anchors the cursor through an operator immediately after vertical
//       motion (which sets targetCol == col), or
//   (b) never lets the cursor sit at a clamped column (col < targetCol).
// The omission keeps the key compact and the visited set well-behaved.
//
// Trip wires — adding any of these makes targetCol load-bearing, and the
// key (and its hash) must be widened to include it:
//
//   1. A search arm that emits curswant-preserving motion (j/k/gg/G/<C-d>/
//      <C-u>/<C-f>/<C-b>) and then yields exploration at a state immediately
//      after the motion — exposing a column where col < targetCol — *without*
//      re-anchoring through an operator. Today the prefix- and suffix-
//      boundary-escape paths in TransformOptimizer.cpp emit j/k with
//      `pos.targetCol` preserved, but they always continue into an operator-
//      anchored state, so the invariant holds. Candidates that would break
//      it: a new "vertical scan to find a paragraph boundary" arm, or any
//      planned-edit kind that walks vertically between fenceposts.
//
//   2. SuffixCache replaying a stored suffix that starts (or contains) a
//      curswant-preserving motion. Today suffixes are dominated by <Esc> +
//      insert-text patterns where the column is fully determined by the
//      suffix itself, so caller `targetCol` is irrelevant. If a stored
//      suffix ever begins with j/k/gg/G/<C-d>/<C-u>/<C-f>/<C-b> — or
//      includes one mid-way — the cache key omits a value the replay
//      depends on. Symptom: replay column diverges from cache-promised
//      column on a hit.
//
//   3. CompositionOptimizer planned edits that walk vertically across
//      width-varying lines. Today no planned-edit kind does this.
//
//   4. Allowing the cursor to sit at a clamped column (col < targetCol)
//      mid-search without an operator re-anchor. This is the general form
//      of #1-#3; any change of that shape invalidates the invariant.
//
// Where the bug would surface first. The property suite in tests/Property/
// (especially Verify_NavOptimizerResults and Verify_TransformOptimizerResults)
// generates prose-like buffers with varying line widths — the soil this
// kind of divergence grows in. Tabular fixtures rarely expose it because
// all lines are similar width and clamping rarely happens. If you add a
// trip wire above and the affected fuzz property starts failing with two
// paths producing different columns from "identical" states, this is why.

struct TransformStateKey {
  uint64_t linesHash;
  int lineCount;
  int line;
  int col;
  Mode mode;
  int startIndex;  // Include startIndex so each starting position has independent search

  inline TransformStateKey(uint64_t lh, int lc, CursorPos p, Mode m, int idx)
      : linesHash(lh), lineCount(lc), line(p.line), col(p.col), mode(m),
        startIndex(idx) {}

  inline bool operator==(const TransformStateKey& other) const {
    return linesHash == other.linesHash && lineCount == other.lineCount
        && line == other.line && col == other.col
        && mode == other.mode && startIndex == other.startIndex;
  }
};

struct TransformStateKeyHash {
  inline size_t operator()(const TransformStateKey& k) const {
    size_t h = k.linesHash;
    hashCombine(h, k.lineCount);
    hashCombine(h, k.line);
    hashCombine(h, k.col);
    hashCombine(h, static_cast<int>(k.mode));
    hashCombine(h, k.startIndex);
    return h;
  }
};

// Editor-only snapshot: Vim buffer, cursor, mode, and cached content hash.
// Search path, effort, and queue cost are deliberately kept out.
class TransformEditorState {
  friend class TransformSimulator;

  Lines lines_;
  CursorPos pos_;
  Mode mode_ = Mode::Normal;
  uint64_t linesHash_ = 0;

  inline void refreshHash() { linesHash_ = hashLines(lines_); }

public:
  inline TransformEditorState(Lines lines, CursorPos pos, Mode mode = Mode::Normal)
      : lines_(std::move(lines)), pos_(pos), mode_(mode), linesHash_(hashLines(lines_)) {}

  inline const Lines& getLines() const { return lines_; }
  inline CursorPos getPos() const { return pos_; }
  inline Mode getMode() const { return mode_; }
  inline uint64_t getLinesHash() const { return linesHash_; }
  inline TransformStateKey getKey(int startIndex) const { return getKey(startIndex, pos_); }
  // The key with the cursor moved to `pos`.
  inline TransformStateKey getKey(int startIndex, CursorPos pos) const {
    return TransformStateKey(
        linesHash_, static_cast<int>(lines_.size()), pos, mode_, startIndex);
  }
};

// What a goal's path is remembered by once the goal pops: the plain completion,
// also for a goal that itself ends in a dot repeat. The typed text stays with
// the goal handler.
struct GoalCompletion {
  KeyedSequence command;
  double penalty;
  const KeyedSequence& typed;
  const RunningEffort& typedEffort;
};

struct TransformPathStep {
  std::shared_ptr<const TransformPathStep> prev;
  uint64_t linesHashAfter = 0;
  int lineCountAfter = 0;
  CursorPos posAfter;
  Mode modeAfter = Mode::Normal;
  DotRepeat lastEditAfter;
  std::string command;
  bool isDotRepeat = false;
  bool updatesDotRepeat = false;
  // Set only on the step that completes the edit.
  std::shared_ptr<const GoalCompletion> goalCompletion;

  inline TransformPathStep(std::shared_ptr<const TransformPathStep> prev,
                    const TransformEditorState& editorAfter,
                    DotRepeat lastEditAfter,
                    std::string command,
                    bool isDotRepeat,
                    bool updatesDotRepeat)
      : prev(std::move(prev)),
        linesHashAfter(editorAfter.getLinesHash()),
        lineCountAfter(static_cast<int>(editorAfter.getLines().size())),
        posAfter(editorAfter.getPos()),
        modeAfter(editorAfter.getMode()),
        lastEditAfter(std::move(lastEditAfter)),
        command(std::move(command)),
        isDotRepeat(isDotRepeat),
        updatesDotRepeat(updatesDotRepeat) {}
};

// Editor mutations used by optimizer exploration and replay verification. Each
// takes the state by value: move one in to reuse its storage.
class TransformSimulator {
public:
  [[nodiscard]] inline static TransformEditorState withPos(
      TransformEditorState state, CursorPos newPos) {
    state.pos_ = newPos;
    return state;
  }

  [[nodiscard]] inline static TransformEditorState afterLinewiseDeletion(
    TransformEditorState state, int line,
    VimCore::LineDeleteContext context = {}) {
    VimCore::deleteLineRangeAndUpdatePos(
        state.lines_, LineRange(line, line + 1), state.pos_, context);
    state.refreshHash();
    return state;
  }

  // A linewise change keeps one empty line, with the cursor on it.
  [[nodiscard]] inline static TransformEditorState afterLinewiseChange(
      TransformEditorState state, LineRange range) {
    state.lines_[range.beginLine] = "";
    state.lines_.erase(state.lines_.begin() + range.beginLine + 1,
                       state.lines_.begin() + range.endLine);
    state.pos_ = CursorPos(range.beginLine, 0);
    state.refreshHash();
    return state;
  }

  [[nodiscard]] inline static TransformEditorState afterMultiLinewiseDeletion(
      TransformEditorState state, LineRange range,
      VimCore::LineDeleteContext context = {}) {
    VimCore::deleteLineRangeAndUpdatePos(state.lines_, range, state.pos_, context);
    state.refreshHash();
    return state;
  }

  [[nodiscard]] inline static TransformEditorState afterResolvedDeletion(
      TransformEditorState state,
      const VimCore::ResolvedDeleteRange& resolved,
      VimCore::LineDeleteContext context = {}) {
    VimCore::deleteResolvedRangeAndUpdatePos(
        state.lines_, resolved, state.pos_, Mode::Normal, context);
    state.refreshHash();
    return state;
  }

  [[nodiscard]] inline static TransformEditorState afterResolvedChangeDeletion(
      TransformEditorState state,
      const VimCore::ResolvedDeleteRange& resolved,
      VimCore::LineDeleteContext context = {}) {
    VimCore::deleteResolvedRangeAndUpdatePos(
        state.lines_, resolved, state.pos_, Mode::Insert, context);
    state.refreshHash();
    return state;
  }

  [[nodiscard]] inline static TransformEditorState afterJoin(
      TransformEditorState state, bool addSpace) {
    VimCore::joinLineRange(state.lines_, state.pos_, 2, addSpace);
    state.refreshHash();
    return state;
  }

  [[nodiscard]] inline static TransformEditorState afterMultiJoin(
      TransformEditorState state, int count, bool addSpace) {
    int lineCount = std::max(count, 2);
    if (lineCount == 2) {
      VimCore::joinLineRange(state.lines_, state.pos_, 2, addSpace);
    } else {
      VimCore::joinLineRange(
          state.lines_, state.pos_, lineCount, addSpace);
    }
    state.refreshHash();
    return state;
  }
};

// =============================================================================
// TransformState - A* search state for transform optimization
// =============================================================================

// Queue-ready search state. It wraps a TransformEditorState with sequence,
// effort, cost, and dot-repeat metadata; callers advance it through
// TransformStateFactory so those fields stay synchronized.
class TransformState {
  friend class TransformStateFactory;

  TransformEditorState editor;
  int startIndex;                 // Which starting position this search is for

  std::string seq_{};             // Sequence of operations taken
  DotRepeat lastEdit_;            // Last edit for dot repeat (not in TransformStateKey)
  EntryCurswant entryCurswant_ = EntryCurswant::Ignored;
  std::shared_ptr<const TransformPathStep> pathTail_;
  RunningEffort runningEffort{};  // Typing effort tracker (internal)
  double effort_ = 0.0;           // Cached effort value
  double cost_ = 0.0;             // Priority = effort + heuristic

  inline TransformState(TransformEditorState editor, int startIndex, double initialCost)
      : editor(std::move(editor)), startIndex(startIndex), cost_(initialCost) {}

  // `base` advanced by `command` to `editor`.
  inline TransformState(const TransformState& base, TransformEditorState editor,
                        std::string_view command, DotRepeat lastEdit)
      : editor(std::move(editor)), startIndex(base.startIndex),
        lastEdit_(std::move(lastEdit)), runningEffort(base.runningEffort) {
    seq_.reserve(base.seq_.size() + command.size());
    seq_ += base.seq_;
    seq_ += command;
  }

public:
  // For priority queue ordering (min-heap) - default uses cost (A*)
  inline bool operator>(const TransformState& other) const { return cost_ > other.cost_; }
  inline bool operator<(const TransformState& other) const { return cost_ < other.cost_; }

  // -----------------------------------------------------------------------------
  // Getters
  // -----------------------------------------------------------------------------
  inline const TransformEditorState& getEditorState() const { return editor; }
  inline const Lines& getLines() const { return editor.getLines(); }
  inline CursorPos getPos() const { return editor.getPos(); }
  inline Mode getMode() const { return editor.getMode(); }
  inline int getStartIndex() const { return startIndex; }
  inline size_t getLinesHash() const { return editor.getLinesHash(); }

  inline TransformStateKey getKey() const { return editor.getKey(startIndex); }
  inline double getEffort() const { return effort_; }
  inline double getCost() const { return cost_; }
  inline const std::string& getSeq() const { return seq_; }
  inline const DotRepeat& getLastEdit() const { return lastEdit_; }
  inline bool hasLastEdit() const { return !lastEdit_.empty(); }
  inline EntryCurswant getEntryCurswant() const { return entryCurswant_; }
  inline const RunningEffort& getRunningEffort() const { return runningEffort; }
  inline const std::shared_ptr<const TransformPathStep>& getPathTail() const { return pathTail_; }

  inline friend std::ostream& operator<<(std::ostream& os, const TransformState& state) {
    os << state.seq_ << " (cost=" << state.cost_ << ")";
    return os;
  }
};

// Couples an editor snapshot with command effort and heuristic cost to create
// queue-ready TransformState values.
class TransformStateFactory {
  const Config& config;
  double effortWeight;

  inline static void recordPathStep(TransformState& state,
                             const TransformState& base,
                             std::string command,
                             bool updatesDotRepeat) {
    bool isDotRepeat = command == ".";
    state.pathTail_ = std::make_shared<TransformPathStep>(
        base.pathTail_, state.editor, state.lastEdit_,
        std::move(command), isDotRepeat, updatesDotRepeat);
  }

  // A command after a curswant-following delete acts on the column it produced.
  // A first delete that lands on a line no longer than the entry column clamps
  // every curswant to the same column, so it does not follow it.
  inline static EntryCurswant extendEntryCurswant(const TransformState& base,
                                                  EntryCurswant command,
                                                  const TransformEditorState& next) {
    if (!base.pathTail_) {
      const int line = next.getPos().line;
      const Lines& lines = next.getLines();
      const bool clampsAlike = command == EntryCurswant::Followed &&
          line >= 0 && line <= lines.lastLine() &&
          lines[line].lastCol() <= base.getPos().col;
      return clampsAlike ? EntryCurswant::Ignored : command;
    }
    return base.entryCurswant_ == EntryCurswant::Followed
        ? EntryCurswant::Required : base.entryCurswant_;
  }

  inline TransformState advance(const TransformState& base, TransformEditorState editor,
                                std::string_view command, const RunningEffort& precomputed,
                                DotRepeat lastEdit, double heuristicCost,
                                EntryCurswant entryCurswant) const {
    TransformState state(base, std::move(editor), command, std::move(lastEdit));
    state.entryCurswant_ = extendEntryCurswant(base, entryCurswant, state.editor);
    state.effort_ = state.runningEffort.appendFrom(precomputed, config);
    state.cost_ = effortWeight * state.effort_ + heuristicCost;
    return state;
  }

public:
  inline TransformStateFactory(const Config& config, double effortWeight)
      : config(config), effortWeight(effortWeight) {}

  [[nodiscard]] inline TransformState initial(
      Lines lines, CursorPos pos, int startIndex, double initialCost) const {
    return initial(TransformEditorState(std::move(lines), pos), startIndex, initialCost);
  }

  [[nodiscard]] inline TransformState initial(
      TransformEditorState editor, int startIndex, double initialCost) const {
    return TransformState(std::move(editor), startIndex, initialCost);
  }

  // The cost of the state that a command typed after `base` leads to.
  [[nodiscard]] inline double costAfter(const TransformState& base,
                                        const RunningEffort& precomputed,
                                        double heuristicCost) const {
    return effortWeight *
               RunningEffort::merge(base.runningEffort, precomputed, config).getEffort() +
           heuristicCost;
  }

  [[nodiscard]] inline TransformState afterCommand(
      const TransformState& base,
      TransformEditorState editor,
      std::string_view cmd,
      const RunningEffort& precomputed,
      double heuristicCost,
      EntryCurswant entryCurswant) const {
    TransformState state = advance(base, std::move(editor), cmd, precomputed, base.lastEdit_,
                                   heuristicCost, entryCurswant);
    recordPathStep(state, base, std::string(cmd), false);
    return state;
  }

  [[nodiscard]] inline TransformState afterEditCommand(
      const TransformState& base,
      TransformEditorState editor,
      int count,
      std::string_view baseCmd,
      const RunningEffort& precomputed,
      double heuristicCost,
      EntryCurswant entryCurswant) const {
    std::string command = countedCommandString(count, baseCmd);
    TransformState state = advance(base, std::move(editor), command, precomputed,
                                   DotRepeat{std::string(baseCmd), count}, heuristicCost,
                                   entryCurswant);
    recordPathStep(state, base, std::move(command), true);
    return state;
  }

  // A state whose `cmd` completes the edit, so nothing is left to estimate.
  [[nodiscard]] inline TransformState afterGoalCommand(
      const TransformState& base,
      TransformEditorState editor,
      std::string_view cmd,
      const RunningEffort& precomputed,
      DotRepeat lastEdit,
      EntryCurswant entryCurswant,
      std::shared_ptr<const GoalCompletion> completion) const {
    bool hasEdit = !lastEdit.empty();
    TransformState state = advance(base, std::move(editor), cmd, precomputed,
                                   std::move(lastEdit), 0.0, entryCurswant);
    auto step = std::make_shared<TransformPathStep>(
        base.pathTail_, state.editor, state.lastEdit_,
        std::string(cmd), cmd == ".", hasEdit);
    step->goalCompletion = std::move(completion);
    state.pathTail_ = std::move(step);
    return state;
  }
};

}  // export
