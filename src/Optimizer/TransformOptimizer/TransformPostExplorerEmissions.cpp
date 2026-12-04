module;
#include <cassert>

module vf.Optimizer.TransformOptimizer.TransformPostExplorerEmissions;

import std.compat;
import vf.Effort.RunningEffort;
import vf.Keyboard.KeyedSequence;
import vf.Keyboard.PhysicalKeys;
import vf.Types.Sequence;
import vf.VimCore.VimEditUtils;
import vf.VimCore.VimMotionUtils;

namespace TransformPostExplorer {

std::optional<Result> tryReplacement(
    std::string_view deleted,
    std::string_view inserted,
    const Config& config,
    double maxEffort) {
  if (deleted.size() != inserted.size() || deleted == inserted) return std::nullopt;

  std::vector<int> diff;
  for (size_t i = 0; i < deleted.size(); i++) {
    // The r/f shortcut emits single-byte key arguments and counts byte distances.
    if (static_cast<unsigned char>(deleted[i]) >= 0x80 ||
        static_cast<unsigned char>(inserted[i]) >= 0x80) return std::nullopt;
    if (deleted[i] != inserted[i]) diff.push_back(static_cast<int>(i));
  }

  KeyedSequence ks;

  auto appendNav = [&](int dist) {
    if (dist <= 2) ks.append(KeyedSequence::l, dist);
    else ks.appendCounted(dist, KeyedSequence::l);
  };

  if (diff[0] > 0) appendNav(diff[0]);

  size_t i = 0;
  while (i < diff.size()) {
    size_t j = i;
    while (j + 1 < diff.size() && diff[j + 1] == diff[j] + 1 &&
           inserted[diff[j + 1]] == inserted[diff[j]]) {
      j++;
    }

    int runLength = static_cast<int>(j - i + 1);
    if (runLength > 1) ks.appendCounted(runLength, KeyedSequence::r);
    else ks += KeyedSequence::r;
    ks.append(inserted[diff[i]]);

    i = j + 1;
    if (i < diff.size()) {
      int dist = diff[i] - diff[j];
      if (dist <= 2) {
        ks.append(KeyedSequence::l, dist);
      } else {
        char findChar = deleted[diff[i]];
        int occurrences = std::count(deleted.begin() + diff[j] + 1,
                                     deleted.begin() + diff[i], findChar);
        if (occurrences == 0) {
          ks += KeyedSequence::f;
          ks.append(findChar);
        } else {
          ks.appendCounted(dist, KeyedSequence::l);
        }
      }
    }
  }

  int lastDiff = diff.back();
  int endPos = static_cast<int>(inserted.size()) - 1;
  if (lastDiff < endPos) appendNav(endPos - lastDiff);

  RunningEffort effort(ks.keys, config);
  double totalEffort = effort.getEffort();
  if (totalEffort > maxEffort) return std::nullopt;

  return Result(std::move(ks.seq), effort);
}

std::optional<VisualDeleteResult> tryVisualDelete(
    const Lines& effectiveLines,
    int leftColOffset,
    int rightColOffset,
    const TransformOptimizerParams& params,
    const Config& config) {
  CursorPos beginPos(0, leftColOffset);
  if (beginPos.col > effectiveLines.front().lastCol()) return std::nullopt;
  int lastLine = effectiveLines.lastLine();
  int lastEditableEnd = effectiveLines.getSize(lastLine) - rightColOffset;
  if (lastEditableEnd <= 0) return std::nullopt;
  const auto& lastRow = effectiveLines[lastLine];
  if (!effectiveLines.contains(beginPos) || VimChar::head(lastRow, lastEditableEnd) != lastEditableEnd)
    return std::nullopt;
  CursorPos lastPos(lastLine, VimChar::previous(lastRow, lastEditableEnd));

  if (lastPos <= beginPos) return std::nullopt;

  Sequence visualSeq("v");
  KeyedSequence motion;

  // Visual mode changes endpoints for some motions (`)`/`}`/`$` cases), so
  // this shortcut uses only primitive cursor steps whose visual replay matches.
  auto appendMotion = [&](const KeyedSequence& ks, int count) {
    if (count <= 0) return;
    if (params.countPrefixesEnabled() &&
        count >= params.minPrefixCount && count <= params.maxPrefixCount) {
      motion.appendCounted(count, ks);
    } else {
      motion.append(ks, count);
    }
  };

  int lineDelta = lastPos.line - beginPos.line;
  appendMotion(lineDelta >= 0 ? KeyedSequence::j : KeyedSequence::k,
               std::abs(lineDelta));

  CursorPos endpoint = beginPos;
  VimCore::moveVisualLine(endpoint, effectiveLines, lineDelta);
  const auto [left, right] = std::minmax(endpoint.col, lastPos.col);
  int steps = 0;
  for (int col = left; col < right; col = VimChar::next(lastRow, col)) ++steps;
  appendMotion(lastPos.col >= endpoint.col ? KeyedSequence::l : KeyedSequence::h, steps);

  if (motion.seq.empty()) return std::nullopt;

  visualSeq.append(motion.seq.view());
  visualSeq.append("d");

  static const PhysicalKeys vKey = {Key::Key_V};
  static const PhysicalKeys dKey = {Key::Key_D};
  RunningEffort effort(vKey, config);
  effort.append(motion.keys, config);
  effort.append(dKey, config);

  Lines replayLines = effectiveLines;
  CursorPos replayPos = lastPos;
  VimCore::deleteVisualSelection(replayLines, beginPos, replayPos, Mode::Visual);

  return VisualDeleteResult{
      // `j`/`k` inside the selection land by the entry curswant.
      .result = Result(std::move(visualSeq), effort,
                       lineDelta != 0 ? EntryCurswant::Required : EntryCurswant::Ignored),
      .goalPos = replayPos,
  };
}

}  // namespace TransformPostExplorer
