export module vf.Optimizer.TransformOptimizer.GoalHandlerTypes;

import std.compat;
export import vf.Boundary.TransformBoundary;
export import vf.Effort.RunningEffort;
export import vf.Keyboard.KeyedSequence;
export import vf.Optimizer.TransformOptimizer.TransformState;
export import vf.VimCore.VimEditUtils;

export {

inline VimCore::LineDeleteContext lineDeleteContext(const TransformBoundary& boundary) {
  return {
      .hasLinesAbove = boundary.hasLinesAbove(),
      .hasLinesBelow = boundary.hasLinesBelow(),
  };
}

// Protocol types for GoalHandler — shared between the dispatcher and both
// goal handler implementations (DeletionGoalHandler, ChangeGoalHandler).

// A last delete that leaves only the text around the edit.
struct ClearingDelete {
  // Null when the change form does not clear the edit.
  const TransformEditorState* afterChange = nullptr;
  const VimCore::ResolvedDeleteRange* changeEffect = nullptr;
  // Null when the delete does not, or leaves the cursor where typing cannot start.
  const TransformEditorState* afterDelete = nullptr;
  const VimCore::ResolvedDeleteRange* deleteEffect = nullptr;
  bool deletesEveryLine = false;
  // False when a line delete lands on a column set before the edit started.
  bool landingColumnKnown = true;
};

struct GoalStates {
  std::optional<TransformState> primary;
  std::optional<TransformState> dotVariant;

  // Out of line: Clang 23 crashes emitting the implicit destructor in importers.
  // The declaration would otherwise suppress the implicit moves.
  GoalStates() = default;
  GoalStates(GoalStates&&) = default;
  GoalStates& operator=(GoalStates&&) = default;
  ~GoalStates();
};

struct ResolvedEditAction {
  VimCore::ResolvedDeleteRange deleteEffect;
  std::optional<VimCore::ResolvedDeleteRange> changeEffect;
  bool deleteEffectValid = true;
  bool changeEffectValid = true;

  inline ResolvedEditAction(VimCore::ResolvedDeleteRange deleteEffect,
                     bool deleteEffectValid)
      : deleteEffect(deleteEffect),
        changeEffect(std::nullopt),
        deleteEffectValid(deleteEffectValid),
        changeEffectValid(deleteEffectValid) {}

  inline ResolvedEditAction(VimCore::ResolvedDeleteRange deleteEffect,
                     VimCore::ResolvedDeleteRange changeEffect,
                     bool deleteEffectValid,
                     bool changeEffectValid)
      : deleteEffect(deleteEffect),
        changeEffect(changeEffect),
        deleteEffectValid(deleteEffectValid),
        changeEffectValid(changeEffectValid) {}

  inline const VimCore::ResolvedDeleteRange& effectForChange() const {
    return changeEffect ? *changeEffect : deleteEffect;
  }
};

// A cached completion for the state looked up; both null on a miss.
struct SuffixCacheHit {
  const KeyedSequence* suffix = nullptr;
  const RunningEffort* effort = nullptr;
};

}  // export
