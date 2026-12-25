module;
#include <cassert>

module vf.Explore.Explore;

import std.compat;
import vf.VimCore.Upstream.ScreenMotion;
import vf.Optimizer.Analyze;
import vf.Effort.RunningEffort;
import vf.Keyboard.ToKeys.MovementToKeys;
import vf.Optimizer.BuildTypedCommands;
import vf.Optimizer.DiffPlanner.DiffState;
import vf.Optimizer.CompositionOptimizer.CompositionFrontier;
import vf.Optimizer.CompositionOptimizer.CompositionStrategies;
import vf.Optimizer.NavOptimizer.NavFrontier;
import vf.Optimizer.OptimizerParamOverrides;
import vf.Optimizer.CompositionOptimizer.TransformFrontier;
import vf.Optimizer.TransformOptimizer.TransformOptimizerParams;

using namespace std;

namespace Explore {

namespace {

// Raw keys are evidence of how Vim reached the observed state; they are not
// allowed to veto a state Vim already produced.
void appendRawKeys(State& next,
                   std::string_view rawKeys,
                   const Config& config) {
  if (rawKeys.empty())
    return;
  next.seq.append(rawKeys);
  next.cost = getEffort(next.seq, config);
}

bool isHistoryCheckpoint(const State& state) {
  return !std::holds_alternative<Insert>(state.phase) &&
         !state.hasPartialEditSpan;
}

std::string deriveInsertModeTypedText(const DiffState& diff,
                                    const Lines& lines,
                                    std::string_view autoindent, const IndentOptions& options) {
  if (diff.isPureDeletion()) return "";

  KeyedSequence ks = diff.isPureInsertion()
      ? CompositionStrategies::typedInsertion(diff, lines, options).typed
      : buildTypedCommands(
            diff.insertedLines(), autoindent,
            lines[diff.beginPos.line].substr(0, diff.beginPos.col),
            lines[diff.endPos.line].substr(diff.endPos.col), options);

  std::string_view raw = ks.seq.view();
  static constexpr std::string_view ESC_STR = "<Esc>";
  if (raw.ends_with(ESC_STR)) raw.remove_suffix(ESC_STR.size());
  return std::string(raw);
}

bool containsInsertCursor(const Lines& lines, CursorPos pos) {
  if (pos.line < 0 || pos.line > lines.lastLine())
    return false;
  return pos.col >= 0 && pos.col <= lines.getSize(pos.line);
}

std::optional<DiffState> insertResidualBetween(
    const Lines& from,
    const Lines& to,
    std::optional<CursorPos> insertCursor = std::nullopt) {
  auto diff = DiffText::calculateContiguousResidualDiff(from, to);
  if (!diff) return std::nullopt;
  if (diff->isPureInsertion()) return diff;
  if (!insertCursor || diff->beginPos.line != diff->endPos.line ||
      diff->endPos != *insertCursor || !containsInsertCursor(from, *insertCursor))
    return std::nullopt;
  const Line& line = from[insertCursor->line];
  if (insertCursor->col != line.size() || IndentOptions::leadingIndent(line).size() != line.size())
    return std::nullopt;
  const CursorPos begin(insertCursor->line, 0);
  return DiffState(begin, diff->endPos, line,
                   line.substr(0, diff->beginPos.col) + diff->insertedText,
                   TransformBoundary(from, begin, diff->endPos));
}

DiffState remainingEdit(const PlannedEditView& edit, const Lines& lines) {
  if (lines != edit.preFencepost) {
    if (auto residual = DiffText::calculateContiguousResidualDiff(lines, edit.postFencepost))
      return std::move(*residual);
  }
  return edit.diff;
}

bool advancesSingleLineReplacement(const Lines& before, const Lines& after, const DiffState& remaining) {
  if (!remaining.isReplacement() || remaining.beginPos.line != remaining.endPos.line ||
      remaining.deletedText.size() != remaining.insertedText.size() ||
      remaining.insertedText.contains('\n') || before.size() != after.size()) return false;
  const auto changed = DiffText::calculateContiguousResidualDiff(before, after);
  if (!changed || changed->beginPos < remaining.beginPos || changed->endPos > remaining.endPos ||
      changed->deletedText.size() != changed->insertedText.size()) return false;
  const int offset = changed->beginPos.col - remaining.beginPos.col;
  return string_view(remaining.insertedText).substr(offset, changed->deletedText.size()) == changed->insertedText;
}

DiffState deletionPrefixDiff(const DiffState& diff) {
  return DiffState(
      diff.beginPos,
      diff.endPos,
      diff.deletedText,
      "",
      diff.boundary);
}

CharRange cursorPointRange(CursorPos pos) {
  return CharRange{pos, CursorPos(pos.line, pos.col + 1)};
}

void appendUniqueSuggestions(vector<Suggestion>& dest, vector<Suggestion>&& src) {
  for (auto& suggestion : src) {
    const bool duplicate = any_of(dest.begin(), dest.end(),
        [&](const Suggestion& item) { return item.token == suggestion.token; });
    if (!duplicate) dest.push_back(std::move(suggestion));
  }
}

bool sameTransformResult(const TransformResult& a, const TransformResult& b) {
  if (a.getGoalPos() != b.getGoalPos()) return false;
  if (a.startPositions() != b.startPositions()) return false;
  if (a.hasResultGoals() != b.hasResultGoals()) return false;
  if (a.getResults() != b.getResults()) return false;
  for (CursorPos start : a.startPositions()) {
    auto aBucket = a.resultsAt(start.line, start.col);
    auto bBucket = b.resultsAt(start.line, start.col);
    if (aBucket.size() != bBucket.size()) return false;
    for (size_t j = 0; j < aBucket.size(); j++) {
      if (a.goalPosAt(start.line, start.col, j) !=
          b.goalPosAt(start.line, start.col, j)) {
        return false;
      }
    }
  }
  return true;
}

bool sameDiff(const DiffState& a, const DiffState& b) {
  return a.beginPos == b.beginPos &&
         a.endPos == b.endPos &&
         a.deletedText == b.deletedText &&
         a.insertedText == b.insertedText;
}

bool sameCompositionResult(const CompositionResult& a,
                           const CompositionResult& b) {
  const CompositionPlan& ap = a.getPlan();
  const CompositionPlan& bp = b.getPlan();
  if (ap.finalGoalPos != bp.finalGoalPos) return false;
  if (ap.fenceposts != bp.fenceposts) return false;
  if (ap.diffs.size() != bp.diffs.size()) return false;
  for (int i = 0; i < ssize(ap.diffs); ++i) {
    if (!sameDiff(ap.diffs[i], bp.diffs[i])) return false;
    if (!sameTransformResult(a.plannedEditAt(i).transformResult,
                             b.plannedEditAt(i).transformResult)) {
      return false;
    }
  }
  return a.getResults() == b.getResults();
}

} // namespace

// =============================================================================
// View construction
// =============================================================================

View::View(PlanRequest request, CompositionTraceResult precomputedPlan)
    : inputs_(std::move(request.inputs)), compositionParams_(std::move(request.params)),
      bank_(inputs_->config) {
  resetToInitial();
  installPlan(std::move(precomputedPlan));
  state_.phase = phaseForCursor(0, state_.lines, state_.cursor);
}

// =============================================================================
// Query
// =============================================================================

CharRange View::currentTargetRange() const {
  return plan_.getPlan().navTarget(phaseIndex(state_.phase));
}

bool View::isCompleted() const {
  auto* nav = std::get_if<Navigate>(&state_.phase);
  return nav && nav->index == totalEdits_ && state_.cursor == inputs_->goalPos;
}

View::HeaderRows View::headerRows() const {
  HeaderRows out;
  out.explored = rowsFromEditSpans(
      state_.seq,
      std::span<const EditSequenceSpan>(
          state_.editSpans.spans.data(), state_.editSpans.size));

  const auto& results = plan_.getResults();
  assert(results.size() == optimalEditSpans_.size() &&
         "optimal results must align with traced edit spans");
  out.optimal.reserve(results.size());
  for (size_t i = 0; i < results.size(); ++i) {
    out.optimal.push_back(rowsFromEditSpans(
        results[i].getSequence().view(), optimalEditSpans_[i]));
  }
  return out;
}

vector<Suggestion> View::recommendations(
    int maxCount,
    const OptimizerParamOverrides* overrides,
    SuggestionSortMode sortMode) const {
  if (maxCount <= 0) return {};
  return std::visit(overload{
      [&](const Navigate& nav) {
        return recommendNavigate(nav.index, maxCount, overrides, sortMode);
      },
      [&](const Transform& transform) {
        auto diff = remainingEdit(plan_.plannedEditAt(transform.index), state_.lines);
        auto items = transformEdits(diff, makeFrontierQuery(overrides));
        sortAndCapSuggestions(items, maxCount, sortMode);
        return items;
      },
      [&](const Insert& insert) {
        return recommendInsert(insert.index, maxCount);
      },
  }, state_.phase);
}

PlanRequest View::planRequest(CompositionOptimizerParams params, optional<ScreenLayout> screen) const {
  params.transform.indent = compositionParams_.transform.indent;
  if (screen) *screen = screenForSearch(inputs_->initialLines, inputs_->goalLines, *screen);
  if (!screen || *screen == inputs_->navContext.screen) return {inputs_, std::move(params)};
  auto inputs = make_shared<PlanInputs>(*inputs_);
  inputs->navContext.screen = *screen;
  auto& pos = inputs->initialPos;
  if (!screen->known()) pos.targetCol = pos.col;
  else if (!inputs_->navContext.screen.known()) {
    pos.targetCol = VimCore::cursorDisplayCol(inputs->initialLines[pos.line], pos.col, *screen).value_or(pos.col);
  }
  return {std::move(inputs), std::move(params)};
}

bool View::applyPlan(PlanRequest request, CompositionTraceResult traced) {
  const ScreenLayout& before = inputs_->navContext.screen;
  const ScreenLayout& after = request.inputs->navContext.screen;
  const bool resetState = before.tabstop != after.tabstop || before.list != after.list ||
                          !sameCompositionResult(plan_, traced.result);

  installPlan(std::move(traced));
  inputs_ = std::move(request.inputs);
  compositionParams_ = std::move(request.params);

  if (resetState) {
    resetToInitial();
    state_.phase = phaseForCursor(0, state_.lines, state_.cursor);
  }
  return resetState;
}

// =============================================================================
// Internal helpers
// =============================================================================

CompositionTraceResult PlanRequest::compute(const SearchControl& control) const {
  CompositionOptimizer opt(inputs->config);
  return opt.optimizeWithEditSpans(
      inputs->initialLines, inputs->initialPos, inputs->goalLines, inputs->goalPos,
      params, inputs->userSequence, inputs->boundary, inputs->navContext, control);
}

void View::installPlan(CompositionTraceResult traced) {
  if (traced.result.totalEdits() > CompositionOptimizer::MAX_PLANNED_EDITS) {
    throw length_error(format("Explore supports at most {} planned edits; this plan has {}",
                              CompositionOptimizer::MAX_PLANNED_EDITS, traced.result.totalEdits()));
  }
  plan_ = std::move(traced.result);
  optimalEditSpans_ = std::move(traced.editSpansByResult);
  totalEdits_ = plan_.totalEdits();
}

void View::resetToInitial() {
  state_ = State{};
  state_.lines = inputs_->initialLines;
  state_.cursor = inputs_->initialPos;
  undo_.clear();
  redo_.clear();
}

Outcome View::commit(State next) {
  // Insert and partial edit states are internal pieces of one Vim change.
  if (isHistoryCheckpoint(state_)) {
    undo_.push_back(state_);
  }
  redo_.clear();
  state_ = std::move(next);
  return {};
}

FrontierQuery View::makeFrontierQuery(const OptimizerParamOverrides* overrides) const {
  return FrontierQuery{
      .lines = state_.lines,
      .cursor = state_.cursor,
      .seq = state_.seq,
      .overrides = overrides,
  };
}

vector<Suggestion> View::recommendNavigate(
    int navIndex,
    int maxCount,
    const OptimizerParamOverrides* overrides,
    SuggestionSortMode sortMode) const {
  FrontierQuery frontierQuery = makeFrontierQuery(overrides);
  vector<Suggestion> nav;

  if (navIndex < totalEdits_) {
    for (CursorPos start : executableEditStartPositions(navIndex, state_.lines)) {
      appendUniqueSuggestions(nav, rankNavFrontier(
          NavFrontierQuery{
            frontierQuery,
            cursorPointRange(start),
            inputs_->boundary,
            inputs_->navContext,
            maxCount,
            sortMode,
        }, inputs_->config, bank_));
    }

    auto diff = remainingEdit(plan_.plannedEditAt(navIndex), state_.lines);
    appendUniqueSuggestions(nav, compositionEdits(diff, frontierQuery));
  } else {
    CharRange target = plan_.getPlan().navTarget(navIndex);
    nav = rankNavFrontier(
        NavFrontierQuery{
          frontierQuery,
          target.isEmpty() ? cursorPointRange(target.begin) : target,
          inputs_->boundary,
          inputs_->navContext,
          maxCount,
          sortMode,
      }, inputs_->config, bank_);
  }

  sortAndCapSuggestions(nav, maxCount, sortMode);
  return nav;
}

vector<Suggestion> View::compositionEdits(const DiffState& diff, const FrontierQuery& query) const {
  const auto params = query.overrides
      ? query.overrides->resolved(compositionParams_)
      : compositionParams_;
  return collectCompositionEdits({query, diff, inputs_->boundary, inputs_->navContext}, params, inputs_->config);
}

vector<Suggestion> View::transformEdits(const DiffState& diff, const FrontierQuery& query) const {
  auto primary = collectTransformEdits({query, diff, inputs_->boundary.hasLinesAbove(), compositionParams_.transform.indent}, inputs_->config, bank_);
  if (!diff.isReplacement()) return primary;

  auto alternatives = collectTransformEdits(
      {query, deletionPrefixDiff(diff), inputs_->boundary.hasLinesAbove(), compositionParams_.transform.indent}, inputs_->config, bank_);
  const auto transformParams = query.overrides
      ? query.overrides->resolved(TransformOptimizerParams{})
      : TransformOptimizerParams{};
  const double residualInsertDistance =
      textDistanceEstimate(diff.insertedLines());
  for (auto& alt : alternatives) {
    const bool duplicate = any_of(primary.begin(), primary.end(),
        [&](const Suggestion& item) { return item.token == alt.token; });
    if (duplicate) continue;
    updateSuggestionMetrics(
        alt, alt.costDiff, alt.distance + residualInsertDistance,
        transformParams.effortWeight, transformParams.distanceWeight);
    primary.push_back(std::move(alt));
  }
  return primary;
}

vector<Suggestion> View::recommendInsert(int editIndex, int maxCount) const {
  if (maxCount <= 0) return {};
  assert(editIndex >= 0 && editIndex < totalEdits_ &&
         "Insert editIndex out of range");

  // Mode entry can change the text, including copying an opened line's indent.
  const auto plannedEdit = plan_.plannedEditAt(editIndex);
  if (state_.lines == plannedEdit.postFencepost) return {};
  auto currentResidual = insertResidualBetween(
      state_.lines, plannedEdit.postFencepost, state_.cursor);
  const DiffState& insertDiff = currentResidual
      ? *currentResidual
      : plannedEdit.diff;
  std::string typedText =
      deriveInsertModeTypedText(insertDiff, state_.lines,
                                currentResidual ? currentResidual->deletedText : "", compositionParams_.transform.indent);
  if (typedText.empty()) return {};

  // Running effort is contextual across the accepted-sequence boundary.
  RunningEffort acceptedEffort(
      globalSequenceToKeys().tokenize(state_.seq), inputs_->config);
  const double acceptedCost = acceptedEffort.getEffort();
  RunningEffort candidate(globalSequenceToKeys().tokenize(typedText), inputs_->config);
  RunningEffort merged = RunningEffort::merge(acceptedEffort, candidate, inputs_->config);
  const double costDiff = merged.getEffort() - acceptedCost;

  Suggestion suggestion{
      .token = Token{typedText},
      .landingPos = currentResidual
          ? (insertDiff.isPureInsertion()
                 ? CompositionStrategies::typedInsertion(insertDiff, state_.lines, compositionParams_.transform.indent).exitCursor
                 : typedCommandsExitCursor(insertDiff.beginPos, insertDiff.insertedLines()))
          : plannedEdit.transformResult.getGoalPos(),
  };
  suggestion.literalText = insertDiff.insertedText;
  updateSuggestionMetrics(suggestion, costDiff, 0.0, 1.0, 1.0);
  return {std::move(suggestion)};
}

bool View::hasExecutableEditStartAt(
    int editIndex,
    const Lines& lines,
    CursorPos cursor) const {
  assert(editIndex >= 0 && editIndex <= totalEdits_ &&
         "edit-start query index out of plan range");
  if (editIndex == totalEdits_) return false;

  const auto plannedEdit = plan_.plannedEditAt(editIndex);
  auto currentResidual = insertResidualBetween(
      lines, plannedEdit.postFencepost);
  if (currentResidual && currentResidual->isPureInsertion()) {
    return cursor == currentResidual->beginPos &&
           containsInsertCursor(lines, cursor);
  }
  return !plannedEdit.transformResult.resultsAt(cursor.line, cursor.col).empty();
}

vector<CursorPos> View::executableEditStartPositions(
    int editIndex,
    const Lines& lines) const {
  assert(editIndex >= 0 && editIndex <= totalEdits_ &&
         "edit-start query index out of plan range");
  if (editIndex == totalEdits_) return {};

  const auto plannedEdit = plan_.plannedEditAt(editIndex);
  auto currentResidual = insertResidualBetween(
      lines, plannedEdit.postFencepost);
  if (currentResidual && currentResidual->isPureInsertion()) {
    return {currentResidual->beginPos};
  }
  return plannedEdit.transformResult.startPositions();
}

Phase View::phaseForCursor(int editIndex, const Lines& lines, CursorPos cursor) const {
  assert(editIndex >= 0 && editIndex <= totalEdits_ &&
         "phaseForCursor index out of plan range");
  if (hasExecutableEditStartAt(editIndex, lines, cursor))
    return Transform{editIndex};
  return Navigate{editIndex};
}

Outcome View::finishEdit(int editIndex, CursorPos cursor, string_view keys) {
  State next = state_;
  next.cursor = cursor;
  const uint32_t spanBegin = next.spanBegin();
  appendRawKeys(next, keys, inputs_->config);
  next.editSpans.push(EditSequenceSpan{spanBegin, next.seqEnd()});
  next.hasPartialEditSpan = false;
  next.lines = plan_.getPlan().fencepostAt(editIndex + 1);
  next.phase = phaseForCursor(editIndex + 1, next.lines, cursor);
  return commit(std::move(next));
}

Outcome View::acceptSnapshot(const Lines& liveLines, CursorPos liveCursor,
                             string_view rawKeys, bool insertMode) {
  if (insertMode ? !containsInsertCursor(liveLines, liveCursor) : !liveLines.contains(liveCursor)) {
    return unexpected(Rejected{"snapshot reported an invalid cursor position"});
  }
  const int editIndex = phaseIndex(state_.phase);
  if (std::holds_alternative<Insert>(state_.phase)) {
    if (insertMode) return {};
    if (liveLines == plan_.plannedEditAt(editIndex).postFencepost)
      return finishEdit(editIndex, liveCursor, rawKeys);
    const bool abandoned = liveLines == state_.lines;
    cancelInsert(editIndex);
    if (abandoned) return {};
    return unexpected(Rejected{"buffer state after insert doesn't match planned fencepost"});
  }

  const bool hasPlannedEdit = editIndex < totalEdits_;

  if (hasPlannedEdit) {
    const auto plannedEdit = plan_.plannedEditAt(editIndex);
    if (liveLines == plannedEdit.postFencepost && liveLines != state_.lines) {
      if (!insertMode) return finishEdit(editIndex, liveCursor, rawKeys);
      State next = state_;
      next.cursor = liveCursor;
      next.lines = liveLines;
      next.phase = Insert{editIndex};
      return commit(std::move(next));
    }
    auto residualInsertion = insertResidualBetween(
        liveLines, plannedEdit.postFencepost,
        insertMode ? std::optional(liveCursor) : std::nullopt);

    if (insertMode && liveLines == state_.lines && residualInsertion &&
        liveCursor == residualInsertion->endPos) {
      State next = state_;
      next.cursor = liveCursor;
      next.phase = Insert{editIndex};
      return commit(std::move(next));
    }

    if (liveLines != plannedEdit.postFencepost) {
      const bool inPlannedRange = residualInsertion &&
          residualInsertion->beginPos >= plannedEdit.diff.beginPos &&
          DiffText::advancePositionByText(residualInsertion->beginPos, residualInsertion->insertedText) <=
              DiffText::advancePositionByText(plannedEdit.diff.beginPos, plannedEdit.diff.insertedText);
      const bool validInsertCursor = residualInsertion && liveCursor == residualInsertion->endPos &&
          (inPlannedRange || !residualInsertion->isPureInsertion());
      bool partialEdit = inPlannedRange && holds_alternative<Transform>(state_.phase) &&
          plannedEdit.diff.isReplacement();
      if (!insertMode && !partialEdit && liveLines.size() == state_.lines.size() &&
          liveLines != state_.lines && holds_alternative<Transform>(state_.phase)) {
        partialEdit = advancesSingleLineReplacement(
            state_.lines, liveLines, remainingEdit(plannedEdit, state_.lines));
      }
      if (!insertMode && !partialEdit && liveLines.size() + 1 == state_.lines.size()) {
        const auto join = progressJoin(state_.lines, state_.cursor, remainingEdit(plannedEdit, state_.lines));
        partialEdit = join && join->lines == liveLines;
      }
      if ((insertMode && validInsertCursor) ||
          (!insertMode && partialEdit)) {
        State next = state_;
        next.lines = liveLines;
        next.cursor = liveCursor;
        if (insertMode) {
          next.phase = Insert{editIndex};
        } else {
          if (!next.hasPartialEditSpan) {
            next.hasPartialEditSpan = true;
            next.partialEditSpanBegin = next.seqEnd();
          }
          appendRawKeys(next, rawKeys, inputs_->config);
          next.phase = phaseForCursor(editIndex, next.lines, next.cursor);
        }
        return commit(std::move(next));
      }
    }
  }

  if (liveLines == state_.lines) {
    if (insertMode) {
      State next = state_;
      next.cursor = liveCursor;
      next.phase = phaseForCursor(editIndex, next.lines, next.cursor);
      if (hasPlannedEdit && std::holds_alternative<Transform>(next.phase)) {
        next.phase = Insert{editIndex};
        return commit(std::move(next));
      }
      return unexpected(
          Rejected{"insert-mode entry outside planned edit range"});
    }

    if (!inputs_->boundary.isPositionInBounds(liveCursor, liveLines.lastLine(), liveLines.back().size())) {
      return unexpected(Rejected{"motion landed outside the allowed boundary"});
    }
    if (liveCursor == state_.cursor && rawKeys.empty()) {
      state_.cursor.targetCol = liveCursor.targetCol;
      return {};
    }

    State next = state_;
    next.cursor = liveCursor;
    appendRawKeys(next, rawKeys, inputs_->config);
    next.phase = phaseForCursor(editIndex, next.lines, next.cursor);
    return commit(std::move(next));
  }

  if (!hasPlannedEdit)
    return unexpected(Rejected{"buffer state changes not accepted post-final-edit"});
  if (liveLines != plan_.plannedEditAt(editIndex).preFencepost)
    return unexpected(Rejected{"buffer state drifted outside the planned edit scope"});

  State next = state_;
  next.lines = liveLines;
  next.cursor = liveCursor;
  next.hasPartialEditSpan = false;
  appendRawKeys(next, rawKeys, inputs_->config);
  next.phase = phaseForCursor(editIndex, next.lines, next.cursor);
  return commit(std::move(next));
}

void View::cancelInsert(int editIndex) {
  if (state_.hasPartialEditSpan) {
    state_.cursor = state_.lines.clamp(state_.cursor);
    state_.phase = phaseForCursor(editIndex, state_.lines, state_.cursor);
    return;
  }

  assert(!undo_.empty() && "Insert without an undo snapshot");
  state_ = undo_.back();
  undo_.pop_back();
}

Outcome View::undo() {
  if (undo_.empty())
    return unexpected(Rejected{"nothing to undo"});
  if (isHistoryCheckpoint(state_)) {
    redo_.push_back(state_);
  }
  state_ = undo_.back();
  undo_.pop_back();
  return {};
}

Outcome View::redo() {
  if (redo_.empty())
    return unexpected(Rejected{"nothing to redo"});
  if (isHistoryCheckpoint(state_)) {
    undo_.push_back(state_);
  }
  state_ = redo_.back();
  redo_.pop_back();
  return {};
}

} // namespace Explore
