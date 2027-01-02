module;
#include <cassert>
#include "Utils/CheckMacro.h"

module vf.Optimizer.TransformOptimizer.ChangeGoalHandler;

import std.compat;
import vf.Keyboard.ToKeys.MovementToKeys;
import vf.Optimizer.BuildTypedCommands;
import vf.Optimizer.TransformOptimizer.TransformPostExplorerEmissions;
import vf.Utils.Debug;

using namespace std;

namespace {

int firstDotBeforeDotContextReset(
    const vector<ChangeGoalHandler::SuffixCommandInfo>& commands,
    int start) {
  for (int i = start; i < static_cast<int>(commands.size()); i++) {
    if (commands[i].isDotRepeat) return i;
    if (commands[i].updatesDotRepeat) return -1;
  }
  return -1;
}

vector<const TransformPathStep*> collectPath(const TransformPathStep* tail) {
  vector<const TransformPathStep*> path;
  for (const TransformPathStep* node = tail; node; node = node->prev.get()) {
    path.push_back(node);
  }
  reverse(path.begin(), path.end());
  return path;
}

KeyedSequence buildExpandedDotPrefix(const SuffixProgram& program,
                                     int startIndex,
                                     int dotIndex,
                                     string_view expandedDotCmd) {
  KeyedSequence prefix;
  for (int i = startIndex; i < dotIndex; i++) {
    prefix += program.editCmds[i];
  }
  prefix += KeyedSequence(
      expandedDotCmd, globalSequenceToKeys().tokenize(expandedDotCmd));
  return prefix;
}

}  // namespace

ChangeGoalHandler::ChangeGoalHandler(
    const Lines& effectiveLines, int leftColOffset, int,
    double effortWeight, const Config& config,
    const TransformBoundary& transformBoundary, const Lines& initialLines,
    const Lines& goalLines, const string& pre,
    const string& suf, const string& preSuf, const IndentOptions& indent)
    : effectiveLines(effectiveLines),
      leftColOffset(leftColOffset),
      effortWeight(effortWeight),
      config(config),
      initialLines(initialLines),
      goalLines(goalLines),
      pre(pre),
      suf(suf),
      preSuf(preSuf), indent(indent) {
  typed = buildTypedCommands(goalLines, "", pre, suf, indent);
  typedEffort = RunningEffort(typed.keys, config);

  if (indent.autoindent) {
    goalFirstIndent = IndentOptions::leadingIndent(goalLines[0]);
    if (!goalFirstIndent.empty()) {
      typedAfterIndent = buildTypedCommands(
          goalLines, goalFirstIndent, pre, suf, indent);
      afterIndentEffort = RunningEffort(typedAfterIndent.keys, config);
    }
  }

  if (transformBoundary.knowsLandingLine() && preSuf.empty()) {
    openLine = transformBoundary.hasLinesBelow() ? &KeyedSequence::O : &KeyedSequence::o;
    typedOnOpenedLine = buildTypedCommands(
        goalLines, indent.openedIndent(transformBoundary.landingIndent()), "", "", indent);
    onOpenedLineEffort = RunningEffort(typedOnOpenedLine.keys, config);
  }
}

bool ChangeGoalHandler::isGoalReached(const Lines& lines) const {
  if (lines.size() == 1) return lines[0] == preSuf;
  if (lines[0] != pre) return false;
  if (lines.back() != suf) return false;
  for (size_t i = 1; i < lines.size() - 1; i++) {
    if (!lines[i].empty()) return false;
  }
  return true;
}

bool ChangeGoalHandler::isGoalReached(const TransformEditorState& state) const {
  const Lines& lines = state.getLines();
  if (!isGoalReached(lines)) return false;
  if (lines.size() != 1) return true;

  CursorPos pos = state.getPos();
  return pos.line == 0 && pos.col == static_cast<int>(pre.size());
}

bool ChangeGoalHandler::isGoalReachedByLineChange(const Lines& lines, LineRange range) const {
  const int lineCount = std::ssize(lines);
  const auto blank = [](const auto& line) { return line.empty(); };
  const bool prefixKept = range.beginLine == 0 ? pre.empty() : lines[0] == pre;
  const bool suffixKept = range.endLine == lineCount ? suf.empty() : lines.back() == suf;
  return prefixKept && suffixKept &&
         all_of(lines.begin() + min(1, range.beginLine), lines.begin() + range.beginLine, blank) &&
         all_of(lines.begin() + range.endLine, lines.begin() + max(range.endLine, lineCount - 1), blank);
}

bool ChangeGoalHandler::isDotRepeat(const TransformState& base, const SequenceBinding& sourceCmd) const {
  const DotRepeat& last = base.getLastEdit();
  return !last.empty() &&
         last.count == sourceCmd.count &&
         last.base == sourceCmd.base.seq.view();
}

// Static helpers

// In a multiline shell <Del> joins only after the prefix, and <BS> joins only at column zero.
vector<KeyedSequence> ChangeGoalHandler::clearedShellEntries(
    const Lines& lines, CursorPos pos, int prefixSize, bool columnKnown) {
  const string_view line = lines[pos.line];
  const int lineSize = line.size();
  const int insertCol = lines.size() == 1 ? prefixSize : pos.line == 0 ? lineSize : 0;
  const KeyedSequence collapse = buildCollapseSequence(lines.size(), pos.line);
  if (lineSize <= 1) columnKnown = true;

  vector<KeyedSequence> entries;
  auto add = [&](KeyedSequence entry) {
    entry += collapse;
    entries.push_back(std::move(entry));
  };
  if (columnKnown && pos.col == insertCol && (insertCol < lineSize || lineSize == 0)) add(KeyedSequence::i);
  if (insertCol == lineSize) add(KeyedSequence::A);
  if (insertCol == 0 && (pos.col != 0 || !columnKnown)) {
    KeyedSequence fromStart = KeyedSequence::Zero;
    fromStart += KeyedSequence::i;
    add(std::move(fromStart));
  }
  const int indentEnd = VimCore::isBlankLine(line) ? lineSize : VimCore::firstNonBlankColInLine(line);
  if (insertCol == indentEnd) add(KeyedSequence::I);
  if (lineSize == 0 || (columnKnown && insertCol > 0 && pos.col == VimChar::previous(line, insertCol))) {
    add(KeyedSequence::a);
  }
  return entries;
}

void ChangeGoalHandler::appendOptionalCount(KeyedSequence& out, int count, const KeyedSequence& base) {
  assert(count >= 0 && count <= CountPrefixLimits::MAX_PREFIX_COUNT);
  if (count <= 1) {
    out += base;
  } else {
    out.appendCounted(count, base);
  }
}

KeyedSequence ChangeGoalHandler::withOptionalCount(int count, const KeyedSequence& base) {
  assert(count >= 0 && count <= CountPrefixLimits::MAX_PREFIX_COUNT);
  if (count <= 1) {
    return base;
  }
  return KeyedSequence(count, base);
}

KeyedSequence ChangeGoalHandler::deleteToChangeChar(const SequenceBinding& sourceCmd) {
  int count = sourceCmd.count;
  const KeyedSequence& baseKS = sourceCmd.base;
  string_view baseCmd = baseKS.seq.view();
  KeyedSequence result;

  if (baseCmd == "D") {
    result = KeyedSequence::C;
  } else if (baseCmd == "x") {
    result = KeyedSequence::s;
  } else if (baseCmd == "X") {
    result = KeyedSequence::hs;
  } else if (baseCmd == "dw" || baseCmd == "dW") {
    appendOptionalCount(result, count, baseKS);
    result += KeyedSequence::i;
    return result;
  } else if (baseCmd.size() > 1 && baseCmd[0] == 'd') {
    result = baseKS.asChange();
  } else {
    assert(false && "unsupported command in TransformOptimizer!");
    return {};
  }
  return withOptionalCount(count, result);
}

KeyedSequence ChangeGoalHandler::deleteToChangeLine(const SequenceBinding& sourceCmd,
                                                    string_view lineContent, bool autoindent) {
  int count = sourceCmd.count;
  const KeyedSequence& baseKS = sourceCmd.base;
  string_view baseCmd = baseKS.seq.view();

  if (baseCmd == "dd") {
    if (count == 0) {
      if (autoindent && !IndentOptions::leadingIndent(lineContent).empty()) return KeyedSequence::ZeroC;
      return KeyedSequence::cc;
    }
    return withOptionalCount(count, KeyedSequence::cc);
  }

  return withOptionalCount(count, baseKS.asChange());
}

RunningEffort ChangeGoalHandler::mergeGoalSuffixEffort(
    const KeyedSequence& prefix,
    const RunningEffort& typedSuffixEffort,
    double completionPenalty,
    const Config& config) {
  RunningEffort prefixEffort(prefix.keys, config);
  if (completionPenalty > 0.0) {
    prefixEffort.addPenalty(completionPenalty);
  }
  return RunningEffort::merge(prefixEffort, typedSuffixEffort, config);
}

CursorPos ChangeGoalHandler::seedPositionForStart(int startIndex, const Lines& initialLines,
                                                  int leftColOffset) {
  CursorPos pos = initialLines.cursorFromFlatIndexClamped(startIndex);
  if (pos.line == 0) pos.setCol(pos.col + leftColOffset);
  return pos;
}

// Suffix cache methods

vector<RunningEffort> ChangeGoalHandler::buildRawSuffixEfforts(
    const SuffixProgram& program,
    const RunningEffort& terminalSuffixEffort,
    int extraPenaltyIndex,
    double extraPenalty) const {
  int n = program.size();
  vector<RunningEffort> suffixEfforts(n + 1);
  suffixEfforts[n] = terminalSuffixEffort;

  for (int i = n - 1; i >= 0; i--) {
    RunningEffort editEffort(program.editCmds[i].keys, config);
    if (i == extraPenaltyIndex && extraPenalty > 0.0) {
      editEffort.addPenalty(extraPenalty);
    }
    suffixEfforts[i] = RunningEffort::merge(editEffort, suffixEfforts[i + 1], config);
  }
  return suffixEfforts;
}

SuffixValue ChangeGoalHandler::buildSuffixValueForNextIndex(
    const shared_ptr<const SuffixProgram>& suffixProgram,
    const vector<SuffixCommandInfo>& commandInfos,
    const vector<RunningEffort>& rawSuffixEfforts,
    int nextIndex,
    const DotRepeat& lastEdit) const {
  int programSize = suffixProgram->size();
  assert(nextIndex >= 0 && nextIndex <= programSize);

  int dotIndex = firstDotBeforeDotContextReset(commandInfos, nextIndex);
  if (dotIndex < 0 || lastEdit.empty()) {
    return SuffixValue(suffixProgram, nextIndex, rawSuffixEfforts[nextIndex]);
  }

  string expectedDotCmd = countedCommandString(lastEdit.count, lastEdit.base);
  KeyedSequence expandedPrefix = buildExpandedDotPrefix(
      *suffixProgram, nextIndex, dotIndex, expectedDotCmd);
  RunningEffort expandedPrefixEffort(expandedPrefix.keys, config);

  RunningEffort expandedEffort =
      RunningEffort::merge(expandedPrefixEffort, rawSuffixEfforts[dotIndex + 1], config);

  return SuffixValue(
      suffixProgram, dotIndex + 1, std::move(expandedPrefix), expandedEffort,
      expectedDotCmd, nextIndex, rawSuffixEfforts[nextIndex]);
}

void ChangeGoalHandler::cacheSuffixesOfGoal(const TransformState& goal) {
  const TransformPathStep* goalStep = goal.getPathTail().get();
  // A state already on the cleared shell is a goal no completion produced.
  if (!goalStep || !goalStep->goalCompletion) return;
  const GoalCompletion& completion = *goalStep->goalCompletion;

  vector<const TransformPathStep*> path = collectPath(goalStep->prev.get());
  // Suffix cache is populated only from completed Normal-mode goal paths.
  // The path-step chain's initial state is the search start (no preceding
  // command), which is always Normal.
  CHECK(path.empty() || path.back()->modeAfter == Mode::Normal,
        "cacheSuffixesOfGoal called for a goal completed from a non-Normal state");
  cachePopulations++;

  vector<KeyedSequence> commands;
  vector<SuffixCommandInfo> commandInfos;
  commands.reserve(path.size() + 1);
  commandInfos.reserve(path.size() + 1);
  for (const TransformPathStep* step : path) {
    commands.emplace_back(
        step->command, globalSequenceToKeys().tokenize(step->command));
    commandInfos.push_back(SuffixCommandInfo{
        step->isDotRepeat, step->updatesDotRepeat});
  }
  commands.push_back(completion.command);
  commandInfos.push_back(SuffixCommandInfo{
      false, true});

  int prefixCommandCount = static_cast<int>(path.size());
  int programCommandCount = static_cast<int>(commands.size());
  auto suffixProgram = make_shared<SuffixProgram>(std::move(commands), completion.typed);

  vector<RunningEffort> rawSuffixEfforts =
      buildRawSuffixEfforts(*suffixProgram, completion.typedEffort,
                            prefixCommandCount, completion.penalty);

  uint64_t initialHash = hashLines(effectiveLines);
  int initialLineCount = static_cast<int>(effectiveLines.size());
  CursorPos initialPos =
      seedPositionForStart(goal.getStartIndex(), initialLines, leftColOffset);
  for (int nextIndex = 0; nextIndex < programCommandCount; nextIndex++) {
    uint64_t linesHash = initialHash;
    int lineCount = initialLineCount;
    CursorPos replayPos = initialPos;
    Mode replayMode = Mode::Normal;
    DotRepeat lastEdit;
    if (nextIndex > 0) {
      const TransformPathStep* previous = path[static_cast<size_t>(nextIndex - 1)];
      linesHash = previous->linesHashAfter;
      lineCount = previous->lineCountAfter;
      replayPos = previous->posAfter;
      replayMode = previous->modeAfter;
      lastEdit = previous->lastEditAfter;
    }

    SuffixKey sk(linesHash, lineCount, replayPos, replayMode);
    if (suffixCache.find(sk) == suffixCache.end()) {
      suffixCache[sk] = buildSuffixValueForNextIndex(
          suffixProgram, commandInfos, rawSuffixEfforts, nextIndex, lastEdit);
    }
  }
}

// Goal emission methods

void ChangeGoalHandler::keepCheaper(
    Ending& cheapest, const TransformState& base, KeyedSequence command,
    const KeyedSequence& typedText, const RunningEffort& typedTextEffort, double penalty) const {
  RunningEffort effort = mergeGoalSuffixEffort(command, typedTextEffort, penalty, config);
  const double total = RunningEffort::merge(base.getRunningEffort(), effort, config).getEffort();
  if (total > cheapest.total - 1e-9) return;
  cheapest = Ending{std::move(command), &typedText, &typedTextEffort, penalty, effort, total};
}

void ChangeGoalHandler::offerChange(
    Ending& cheapest, const TransformState& base, const SequenceBinding& sourceCmd,
    const ClearingDelete& clearing) const {
  const double penalty = sourceCmd.effort.getPenalty();
  const TransformEditorState& after = *clearing.afterChange;
  const int line = after.getPos().line;
  const KeyedSequence collapse = buildCollapseSequence(after.getLines().size(), line);

  if (clearing.changeEffect->kind == VimCore::ResolvedDeleteRangeKind::Characterwise) {
    const string_view baseCmd = sourceCmd.base.seq.view();
    // `cw` leaves the blanks after the word; offerChangeWord handles them.
    if (baseCmd == "dw" || baseCmd == "dW") return;
    KeyedSequence command = deleteToChangeChar(sourceCmd);
    command += collapse;
    keepCheaper(cheapest, base, std::move(command), typed, typedEffort, penalty);
    return;
  }

  const string_view sourceLine = base.getLines()[clearing.changeEffect->lineRange.beginLine];
  KeyedSequence command = deleteToChangeLine(sourceCmd, sourceLine, indent.autoindent);
  if (command.seq.view() == "0C") {
    command += collapse;
    keepCheaper(cheapest, base, std::move(command), typed, typedEffort, penalty);
    command = deleteToChangeLine(sourceCmd, sourceLine, false);
  }
  const bool useAfterIndent = indent.autoindent && line == 0 && !goalFirstIndent.empty();
  if (indent.autoindent) {
    command += computeIndentAdjustment(IndentOptions::leadingIndent(sourceLine),
                                       useAfterIndent ? goalFirstIndent : "", indent);
  }
  command += collapse;
  keepCheaper(cheapest, base, std::move(command), useAfterIndent ? typedAfterIndent : typed,
              useAfterIndent ? afterIndentEffort : typedEffort, penalty);
}

void ChangeGoalHandler::offerDeleteThenInsert(
    Ending& cheapest, const TransformState& base, const KeyedSequence& deleteKeys, double penalty,
    const ClearingDelete& clearing) const {
  const TransformEditorState& after = *clearing.afterDelete;
  const CursorPos pos = after.getPos();
  if (pos.line < 0 || pos.line > after.getLines().lastLine()) {
    if (!clearing.deletesEveryLine || !openLine) return;
    KeyedSequence command = deleteKeys;
    command += *openLine;
    keepCheaper(cheapest, base, std::move(command), typedOnOpenedLine, onOpenedLineEffort, penalty);
    return;
  }
  for (const KeyedSequence& entry : clearedShellEntries(
           after.getLines(), pos, pre.size(), clearing.landingColumnKnown)) {
    KeyedSequence command = deleteKeys;
    command += entry;
    keepCheaper(cheapest, base, std::move(command), typed, typedEffort, penalty);
  }
}

// `cw` stops before the blanks that `dw` deletes, so <Del> takes them.
void ChangeGoalHandler::offerChangeWord(
    Ending& cheapest, const TransformState& base, const SequenceBinding& sourceCmd,
    const ClearingDelete& clearing) const {
  const string_view baseCmd = sourceCmd.base.seq.view();
  if (baseCmd != "dw" && baseCmd != "dW") return;
  const VimCore::ResolvedDeleteRange& effect = *clearing.deleteEffect;
  const CharRange& range = effect.charRange;
  if (effect.kind != VimCore::ResolvedDeleteRangeKind::Characterwise ||
      range.begin.line != range.end.line) return;

  const string_view line = base.getLines()[range.begin.line];
  const string_view deleted = line.substr(range.begin.col, range.end.col - range.begin.col);
  // On a blank, `cw` does not stop at the end of the word.
  if (deleted.find_first_of(" \t") == 0) return;
  const int blanks = std::ssize(deleted) - 1 - static_cast<int>(deleted.find_last_not_of(" \t"));
  KeyedSequence command = withOptionalCount(sourceCmd.count, sourceCmd.base.asChange());
  command.append(KeyedSequence::Del, blanks);
  command += buildCollapseSequence(clearing.afterDelete->getLines().size(), range.begin.line);
  keepCheaper(cheapest, base, std::move(command), typed, typedEffort, sourceCmd.effort.getPenalty());
}

TransformEditorState ChangeGoalHandler::clearedState(const TransformEditorState& afterDelete) const {
  if (afterDelete.getLines().size() > 1) return afterDelete;
  return TransformSimulator::withPos(afterDelete, CursorPos(0, pre.size()));
}

GoalStates ChangeGoalHandler::onClearingDelete(
    const TransformState& base, const SequenceBinding& sourceCmd,
    const ClearingDelete& clearing) const {
  Ending cheapest;
  if (clearing.afterChange) offerChange(cheapest, base, sourceCmd, clearing);
  if (clearing.afterDelete) {
    offerDeleteThenInsert(cheapest, base, withOptionalCount(sourceCmd.count, sourceCmd.base),
                          sourceCmd.effort.getPenalty(), clearing);
    if (clearing.deleteEffect) offerChangeWord(cheapest, base, sourceCmd, clearing);
  }

  GoalStates result;
  if (!cheapest.typed) return result;

  auto completion = make_shared<const GoalCompletion>(GoalCompletion{
      cheapest.command, cheapest.penalty, *cheapest.typed, *cheapest.typedEffort});
  TransformStateFactory states(config, effortWeight);
  Sequence seq = cheapest.command.seq;
  seq.append(cheapest.typed->seq.view());
  result.primary = states.afterGoalCommand(
      base, clearing.afterChange ? *clearing.afterChange : clearedState(*clearing.afterDelete),
      seq.view(), cheapest.effort, DotRepeat{string(sourceCmd.base.seq.view()), sourceCmd.count},
      EntryCurswant::Ignored, completion);

  if (!clearing.afterDelete || !isDotRepeat(base, sourceCmd)) return result;
  Ending cheapestDot;
  offerDeleteThenInsert(cheapestDot, base, KeyedSequence::Period, 0.0, clearing);
  if (!cheapestDot.typed) return result;
  Sequence dotSeq = cheapestDot.command.seq;
  dotSeq.append(cheapestDot.typed->seq.view());
  result.dotVariant = states.afterGoalCommand(
      base, clearedState(*clearing.afterDelete), dotSeq.view(), cheapestDot.effort,
      base.getLastEdit(), EntryCurswant::Ignored, completion);
  return result;
}

Result ChangeGoalHandler::resultFromClearedGoal(const TransformState& base) const {
  Ending cheapest;
  const TransformEditorState& editor = base.getEditorState();
  offerDeleteThenInsert(cheapest, base, {}, 0.0, {.afterDelete = &editor});
  CHECK(cheapest.typed, "a cleared goal has no way to enter Insert");

  Sequence seq = Sequence(base.getSeq());
  seq.append(cheapest.command.seq.view());
  seq.append(cheapest.typed->seq.view());
  return Result(seq, RunningEffort::merge(base.getRunningEffort(), cheapest.effort, config));
}

SuffixCacheHit ChangeGoalHandler::findCachedSuffix(const TransformState& s) {
  SuffixKey sk(
      s.getLinesHash(), static_cast<int>(s.getLines().size()), s.getPos(),
      s.getMode());
  auto cacheIt = suffixCache.find(sk);
  if (cacheIt == suffixCache.end()) return {};

  cacheHits++;
  const SuffixValue& sv = cacheIt->second;
  bool useDot = sv.canUseDot(s.getLastEdit());
  const KeyedSequence& suffix = sv.suffix(useDot);
  debug("suffixCache hit:", "prefixSeq:", s.getSeq(), "suffix:", suffix.seq.view(),
        "pos:", s.getPos(), "useDot:", useDot);
  return {&suffix, &sv.suffixEffort(useDot)};
}

TransformResult ChangeGoalHandler::finalize(
    vector<vector<Result>>&& resultsByStart, const Lines& initialLines,
    const Lines& goalLines, const TransformOptimizerParams&,
    int bufferBeginLine, int bufferBeginCol, CursorPos goalPos,
    TransformSearchStats stats,
    vector<vector<CursorPos>>&& resultGoalPositions) {
  auto& bucket = resultsByStart[0];
  if (!bucket.empty() &&
      initialLines.size() == 1 && goalLines.size() == 1 &&
      initialLines[0].size() == goalLines[0].size()) {
    double bestCost = min_element(bucket.begin(), bucket.end(),
        [](const Result& a, const Result& b) { return a.getCost() < b.getCost(); })->getCost();
    auto replacementResult = TransformPostExplorer::tryReplacement(
        initialLines[0], goalLines[0], config, bestCost);
    if (replacementResult.has_value()) {
      bucket.push_back(*replacementResult);
    }
  }

  stats.setCacheStats(cacheHits,
                      static_cast<int>(suffixCache.size()),
                      cachePopulations);

  return TransformResult(
      std::move(resultsByStart), std::move(stats), initialLines,
      bufferBeginLine, bufferBeginCol, goalPos, std::move(resultGoalPositions));
}
