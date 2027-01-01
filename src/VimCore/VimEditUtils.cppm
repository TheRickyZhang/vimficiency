module;
#include <cstdio>

export module vf.VimCore.VimEditUtils;

import std.compat;
export import vf.Types.Mode;
export import vf.Types.CursorPos;
export import vf.Types.CharRange;
export import vf.Types.LineRange;
export import vf.Types.Lines;
export import vf.VimCore.VimCore;
export import vf.VimCore.VimEndpointUtils;
export import vf.VimCore.VimOptions;
import vf.VimCore.CharMask;

export {

// Edit operations that modify buffer content.
//
// Design principles:
// - Assume valid state (use assertions, not defensive clamping)
// - Minimal API (single-line ops take string& + int&, not Lines& + CursorPos&)
// - No redundant wrappers (inline trivial operations at call sites)

namespace VimCore {

// Linewise change with autoindent: shared mechanics for cc/S, cj, and ck.
//
// Replaces the inclusive line range [firstLine, lastLine] with a single new
// line carrying `sourceLine`'s leading indent (preserved verbatim via
// `IndentOptions::leadingIndent`, including tabs), positions the cursor at the end of that
// indent, and switches mode to Insert. Mirrors what Neovim does on a linewise
// change operator: collapse to one autoindented line and drop into insert.
//
// Callers:
//   - cc/S: the counted lines starting at pos.line, sourceLine == lines[pos.line]
//   - cj:   firstLine == pos.line, lastLine == pos.line + count, sourceLine == lines[pos.line]
//   - ck:   firstLine == pos.line - count, lastLine == pos.line, sourceLine == lines[firstLine]
//   - motions and text objects promoted to linewise: sourceLine == lines[firstLine]
//
// Caller is responsible for validating the range (the operator-level
// preconditions like "cj requires count lines below") before invoking.
inline void linewiseChangeWithAutoindent(Lines& lines,
                                         CursorPos& pos,
                                         Mode& mode,
                                         int firstLine,
                                         int lastLine,
                                         std::string_view sourceLine, const IndentOptions& options = {}) {
  std::string indent;
  if (options.autoindent) {
    indent = std::string(IndentOptions::leadingIndent(sourceLine));
  }
  lines.erase(lines.begin() + firstLine, lines.begin() + lastLine + 1);
  lines.insert(lines.begin() + firstLine, indent);
  pos.line = firstLine;
  pos.setCol(static_cast<int>(indent.size()));
  mode = Mode::Insert;
}

// =============================================================================
// Exclusive Motion CharRange Resolution  (see :help exclusive-linewise)
// =============================================================================
//
// Vim's exclusive motions (), (), {, }) produce half-open ranges [begin, end)
// where `end` is the character NOT included in the operation.  When that
// exclusive end lands at column 0 of a different line, Vim applies special
// rules before executing the operator (d, c, y, …):
//
//   Rule 1 – LINEWISE
//     Condition: begin at or before the first non-blank  AND  end.col == 0,
//                on different lines
//     Effect:    the operator is promoted to linewise — whole lines are
//                removed including their trailing newlines.
//     Vim docs:  "An exclusive motion used for deletion that starts in
//                column 1 and ends at column 1 of another line, will be
//                made linewise."
//     Example:   d) from (0,0) on ["End.", "Start"]
//                  motion endpoint = (1,0)  →  linewise delete of line 0
//                  result: ["Start"],  cursor (0,0)
//
//   Rule 2 – BACKED UP
//     Condition: begin after the first non-blank  AND  end.col == 0,
//                on different lines
//     Effect:    end moves backward to end-of-previous-line.  The newline
//                between the two lines is NOT deleted (it is preserved).
//     Vim docs:  "If the motion is exclusive and the end of the motion is
//                in column 1, the end of the motion is moved to the end of
//                the previous line and the motion becomes inclusive."
//     Example:   d) from (0,2) on ["be.df.", ".ee  cb"]
//                  motion endpoint = (1,0)  →  backed up to (0,6)
//                  deletes ".df." (cols 2–5), newline stays
//                  result: ["be", ".ee  cb"],  cursor (0,1)
//
// For BACKWARD motions (d(, d{), the exclusive end is the CURSOR position
// (the higher end of the range), not the motion destination.
//     Example:   d( from (1,0) on ["End. xyz", "abc"]
//                  ( goes to (0,5),  range = [(0,5), (1,0))
//                  cursor (1,0) is at col 0  →  backed up to (0,8)
//                  deletes "xyz" (cols 5–7), newline stays
//                  result: ["End. ", "abc"],  cursor (0,4)
//     Exception:  if that kept prefix is only whitespace, Vim removes the
//                 line break too and the operation becomes linewise.
//
// Oracle-verified tests: ExclusiveLineAdjust_* and ChangeMotionsTest.
//

enum class ResolvedDeleteRangeKind {
  Characterwise,
  Linewise,
};

struct ResolvedDeleteRange {
  ResolvedDeleteRangeKind kind;
  CharRange charRange;
  LineRange lineRange;
  // Neovim's `oap->end_adjusted`: an exclusive motion ended at column 0 and its
  // end moved back a line. Such a linewise delete lands on the first non-blank;
  // any other returns to the column the cursor wanted before the command.
  bool endAdjusted;

  inline static ResolvedDeleteRange characterwise(CharRange range) {
    return {ResolvedDeleteRangeKind::Characterwise, range, LineRange(0, 0), false};
  }

  inline static ResolvedDeleteRange linewise(LineRange range, bool endAdjusted = false) {
    return {ResolvedDeleteRangeKind::Linewise, CharRange(), range, endAdjusted};
  }
};

bool preservesEditBoundary(const ResolvedDeleteRange& resolved, const Lines& lines,
                           int leftColOffset, int rightColOffset);

// op_delete: a multi-line characterwise delete that would leave a blank line
// becomes linewise. Applies to `d` only, never to `c`. Call it directly for an
// inclusive motion, whose end is never adjusted.
ResolvedDeleteRange resolveBlankLinePromotion(CharRange range, const Lines& lines);

// do_pending_operator: the end adjustment alone, which is all a change gets.
ResolvedDeleteRange resolveExclusiveChangeRange(CharRange range, const Lines& lines);

// do_pending_operator followed by op_delete.
ResolvedDeleteRange resolveExclusiveDeleteRange(CharRange range, const Lines& lines);

// Resolve a word-operator motion. `motionRange` comes from wordOperatorRange.
inline ResolvedDeleteRange resolveWordOperatorMotion(
    WordOperatorTarget target, const CharRange& motionRange,
    const CursorPos& cursor, const Lines& lines) {
  switch (target) {
    case WordOperatorTarget::DeleteToWordEnd:
      return resolveBlankLinePromotion(motionRange, lines);
    case WordOperatorTarget::DeleteBackToWordBegin:
      return resolveExclusiveDeleteRange(CharRange(motionRange.begin, cursor), lines);
    case WordOperatorTarget::DeleteBackToWordEnd:
      return resolveBlankLinePromotion(
          CharRange(motionRange.begin, VimCore::onePastOnSameLine(lines, cursor)), lines);
    case WordOperatorTarget::DeleteToNextWord:
      return ResolvedDeleteRange::characterwise(motionRange);
  }
  __builtin_unreachable();
}

inline ResolvedDeleteRange resolveWordOperatorChangeMotion(
    WordOperatorTarget target, const CharRange& motionRange,
    const CursorPos& cursor, const Lines& lines) {
  switch (target) {
    case WordOperatorTarget::DeleteBackToWordBegin:
      return resolveExclusiveChangeRange(CharRange(motionRange.begin, cursor), lines);
    case WordOperatorTarget::DeleteBackToWordEnd:
      return ResolvedDeleteRange::characterwise(
          CharRange(motionRange.begin, VimCore::onePastOnSameLine(lines, cursor)));
    case WordOperatorTarget::DeleteToWordEnd:
    case WordOperatorTarget::DeleteToNextWord:
      return ResolvedDeleteRange::characterwise(motionRange);
  }
  __builtin_unreachable();
}

// =============================================================================
// Multi-Line Buffer Operations
// =============================================================================

struct LineDeleteContext {
  bool hasLinesAbove = false;
  bool hasLinesBelow = false;
};

// Delete text in character range. Modifies lines and updates pos.
// CharRange is half-open [begin, end).
// Mode determines position clamping: Normal clamps to last char, Insert allows after last char
void deleteRangeAndUpdatePos(
    Lines& lines, const CharRange& range, CursorPos& pos, Mode mode = Mode::Normal);
void deleteVisualSelection(Lines& lines, CursorPos anchor, CursorPos& pos, Mode mode);
void deleteResolvedRangeAndUpdatePos(
    Lines& lines, const ResolvedDeleteRange& resolved, CursorPos& pos,
    Mode mode = Mode::Normal, LineDeleteContext context = {});

// Delete entire lines in [beginLine, endLine). Modifies lines and updates pos.
// Hidden context is represented by out-of-range cursor lines when deleting all
// remaining visible lines: -1 for hidden lines above, size() for hidden below.
void deleteLineRangeAndUpdatePos(Lines& lines, const LineRange& range, CursorPos& pos,
                                 LineDeleteContext context = {}, bool endAdjusted = false);

// Insert text at position. Handles newlines (splits into multiple lines).
// After insert, pos is at end of inserted text.
void insertText(Lines& lines, CursorPos& pos, std::string_view text);

// {count}J/gJ - join `lineCount` (>= 2) lines starting at pos.line
// addSpace=true: strip next-line indent, preserving existing trailing whitespace
// addSpace=false: simple concatenation (gJ)
void joinLineRange(Lines& lines, CursorPos& pos, int lineCount, bool addSpace);

// o/O - open a line below/above the current one, autoindented from the current
// line; pos moves to the end of that indent.
// Precondition: lines not empty
void openLineBelow(Lines& lines, CursorPos& pos, const IndentOptions& options = {});
void openLineAbove(Lines& lines, CursorPos& pos, const IndentOptions& options = {});

} // namespace VimCore

}  // export
