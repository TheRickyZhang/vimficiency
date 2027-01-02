module;
#include <cassert>

module vf.VimCore.VimEditUtils;

import std.compat;
import vf.VimCore.CharMask;
import vf.VimCore.VimCore;
import vf.VimCore.VimOptions;

using namespace std;

namespace VimCore {

// =============================================================================
// Multi-Line Buffer Operations
// =============================================================================

bool preservesEditBoundary(const ResolvedDeleteRange& resolved, const Lines& lines,
                           int leftColOffset, int rightColOffset) {
  if (lines.empty()) return false;

  auto endPastSuffix = [&](CursorPos end) {
    if (rightColOffset == 0) return false;
    if (end.line < lines.lastLine()) return false;
    if (end.line > lines.lastLine()) return true;
    int suffixStart = static_cast<int>(lines[end.line].size()) - rightColOffset;
    return end.col > suffixStart;
  };

  switch (resolved.kind) {
    case ResolvedDeleteRangeKind::Characterwise:
      {
        CharRange range = resolved.charRange;
        range.normalize();
        if (leftColOffset > 0 && range.begin.line == 0 &&
            range.begin.col < leftColOffset) {
          return false;
        }
        return !endPastSuffix(range.end);
      }
    case ResolvedDeleteRangeKind::Linewise:
      {
        LineRange range = resolved.lineRange;
        range.normalize();
        if (leftColOffset > 0 && range.beginLine == 0) return false;
        return !(rightColOffset > 0 && range.endLine > lines.lastLine());
      }
  }
  return false;
}

ResolvedDeleteRange resolveBlankLinePromotion(CharRange range, const Lines& lines) {
  range.normalize();
  if (range.spansMultiple() && hasOnlyBlankPrefix(lines[range.begin.line], range.begin.col) &&
      hasOnlyBlankSuffix(lines[range.end.line], range.end.col)) {
    return ResolvedDeleteRange::linewise(LineRange(range.begin.line, range.end.line + 1));
  }
  return ResolvedDeleteRange::characterwise(range);
}

ResolvedDeleteRange resolveExclusiveChangeRange(CharRange range, const Lines& lines) {
  range.normalize();
  if (range.spansMultiple() && range.end.col == 0) {
    if (hasOnlyBlankPrefix(lines[range.begin.line], range.begin.col)) {
      return ResolvedDeleteRange::linewise(LineRange(range.begin.line, range.end.line), true);
    }
    range.end = CursorPos(range.end.line - 1, lines.getSize(range.end.line - 1));
  }
  return ResolvedDeleteRange::characterwise(range);
}

ResolvedDeleteRange resolveExclusiveDeleteRange(CharRange range, const Lines& lines) {
  const auto adjusted = resolveExclusiveChangeRange(range, lines);
  return adjusted.kind == ResolvedDeleteRangeKind::Linewise
      ? adjusted : resolveBlankLinePromotion(adjusted.charRange, lines);
}

void deleteRangeAndUpdatePos(Lines& lines, const CharRange& range, CursorPos& pos, Mode mode) {
  CharRange r = range;
  r.normalize();
  if (r.isEmpty()) return;
  assert(r.begin.line >= 0 && r.end.line <= lines.lastLine());
  assert(r.begin.col >= 0 && r.begin.col <= lines.getSize(r.begin.line));
  assert(r.end.col >= 0 && r.end.col <= lines.getSize(r.end.line));

  string& first = lines[r.begin.line];
  if (r.begin.line == r.end.line) {
    first.erase(r.begin.col, r.end.col - r.begin.col);
  } else {
    first.replace(r.begin.col, string::npos, lines[r.end.line], r.end.col, string::npos);
    lines.erase(lines.begin() + r.begin.line + 1, lines.begin() + r.end.line + 1);
  }
  pos = mode == Mode::Insert ? r.begin : lines.clamp(r.begin);
  pos.setCol(pos.col);
}

void deleteVisualSelection(Lines& lines, CursorPos anchor, CursorPos& pos, Mode mode) {
  assert(mode == Mode::Visual || mode == Mode::Insert);
  CursorPos first = min(anchor, pos);
  CursorPos end = max(anchor, pos);
  if (end.col < lines.getSize(end.line)) {
    end.setCol(VimChar::next(lines[end.line], end.col));
  } else if (end.line < lines.lastLine()) {
    end = CursorPos(end.line + 1, 0);
  }
  deleteRangeAndUpdatePos(lines, CharRange(first, end), pos, mode);
}

void deleteResolvedRangeAndUpdatePos(
    Lines& lines, const ResolvedDeleteRange& resolved, CursorPos& pos,
    Mode mode, LineDeleteContext context) {
  if (resolved.kind == ResolvedDeleteRangeKind::Linewise) {
    deleteLineRangeAndUpdatePos(lines, resolved.lineRange, pos, context, resolved.endAdjusted);
  } else if (!resolved.charRange.isEmpty()) {
    deleteRangeAndUpdatePos(lines, resolved.charRange, pos, mode);
  } else if (mode == Mode::Insert) {
    pos = resolved.charRange.begin;
  }
}

void deleteLineRangeAndUpdatePos(Lines& lines, const LineRange& range, CursorPos& pos,
                                 LineDeleteContext context, bool endAdjusted) {
  LineRange r = range;
  r.normalize();

  assert(r.beginLine >= 0 && r.beginLine < static_cast<int>(lines.size()));
  assert(r.endLine > r.beginLine && r.endLine <= static_cast<int>(lines.size()));

  int oldSize = static_cast<int>(lines.size());
  bool deletedAllVisibleLines = r.beginLine == 0 && r.endLine == oldSize;

  lines.erase(lines.begin() + r.beginLine, lines.begin() + r.endLine);

  // Maintain invariant: buffer always has at least one line
  if (lines.empty()) {
    lines.push_back("");
  }

  int newSize = static_cast<int>(lines.size());
  if (deletedAllVisibleLines) {
    if (context.hasLinesBelow) {
      pos.line = newSize;
      return;
    }
    if (context.hasLinesAbove) {
      pos.line = -1;
      return;
    }
  }

  // If deletion removed the last lines and there are lines below in the real
  // buffer, cursor goes to the line below (past the end of effective lines).
  // Column is left unset — caller must apply 'k' to bring it back in range.
  if (context.hasLinesBelow && r.beginLine >= newSize) {
    pos.line = r.beginLine;  // Past end of effective lines
    return;
  }

  pos.line = min(r.beginLine, newSize - 1);
  if (VimOptions::startOfLine() || endAdjusted) {
    pos.setCol(firstNonBlankCursorCol(lines[pos.line]));
  } else {
    pos.setCol(lines.clamp({pos.line, pos.targetCol}).col);
  }
}

void insertText(Lines& lines, CursorPos& pos, string_view text) {
  if (text.empty()) return;

  assert(!lines.empty() && "Lines invariant: buffer always has at least one line");
  assert(pos.line >= 0 && pos.line < static_cast<int>(lines.size()));
  assert(pos.col >= 0 && pos.col <= static_cast<int>(lines[pos.line].size()));

  // Split the text into lines
  vector<string> textLines;
  string current;
  for (char c : text) {
    if (c == '\n') {
      textLines.push_back(current);
      current.clear();
    } else {
      current += c;
    }
  }
  textLines.push_back(current);

  if (textLines.size() == 1) {
    // Simple single-line insert
    lines[pos.line].insert(pos.col, text);
    pos.setCol(pos.col + static_cast<int>(text.size()));
  } else {
    // Multi-line insert
    string& originalLine = lines[pos.line];
    string before = originalLine.substr(0, pos.col);
    string after = originalLine.substr(pos.col);

    // Modify the current line to be: before + first inserted text
    originalLine = before + textLines[0];

    // Insert middle lines and last line
    int insertPos = pos.line + 1;
    for (size_t i = 1; i < textLines.size(); i++) {
      if (i == textLines.size() - 1) {
        // Last line: insert text + after
        lines.insert(lines.begin() + insertPos, textLines[i] + after);
        pos = CursorPos(insertPos, static_cast<int>(textLines[i].size()));
      } else {
        lines.insert(lines.begin() + insertPos, textLines[i]);
      }
      insertPos++;
    }
  }
}

// Port of Neovim's `do_join` (src/nvim/ops.c). Joins `count` consecutive lines
// starting at pos.line into a single line, updating pos.col per Vim's rule:
//
//   col = sumsize - currsize - spaces[count - 1]
//
// where sumsize is the total joined length, currsize is the length of the
// last joined segment (after skipwhite for J), and spaces[i] is the number
// of spaces inserted before segment i (1 for normal J between non-empty
// content, +1 more under joinspaces+sentence-end, 0 elsewhere).
//
// **Comment-leader stripping is intentionally NOT modeled.** Real Vim's
// `'comments'` option (default: `s1:/*,mb:*,ex:*/,b:#,fb:-,:%,:#,...`) causes
// J/gJ to strip recognized leaders (`#`, `%`, `>`, `*`, etc.) and surrounding
// whitespace from the next line. We don't reproduce that here because the
// full format is flag-rich and porting it faithfully is significant work for
// limited optimizer benefit. To keep our model and the oracle consistent,
// NeovimOracle sets `comments=` (empty). Trade-off: optimizer output may
// differ from real Vim when the user's buffer joins onto a comment-leader
// line. See dev/decisions.md (J comment-leader stripping).
void joinLineRange(Lines& lines, CursorPos& pos, int count, bool insertSpace) {
  assert(count >= 2);
  assert(pos.line + count <= static_cast<int>(lines.size()));

  std::vector<int> spaces(count, 0);
  std::vector<string_view> segments(count);
  int currsize = 0;
  int sumsize = 0;
  char endcurr1 = '\0';
  char endcurr2 = '\0';

  for (int t = 0; t < count; t++) {
    string_view curr = lines[pos.line + t];

    // Skip leading whitespace on continuation segments for J (not gJ).
    if (insertSpace && t > 0) {
      while (!curr.empty() && CharMask::isWhitespace(curr.front())) {
        curr.remove_prefix(1);
      }
    }

    // Decide whether to insert a separator space before this segment.
    if (insertSpace && t > 0) {
      bool nonEmpty = !curr.empty();
      bool notCloseParen = nonEmpty && curr.front() != ')';
      bool prevNotTab = endcurr1 != '\t';
      if (nonEmpty && notCloseParen && sumsize != 0 && prevNotTab) {
        if (endcurr1 == ' ') {
          // Previous segment already ends in a space; don't add another, but
          // for sentence-end double-spacing we look one step further back.
          endcurr1 = endcurr2;
        } else {
          spaces[t]++;
        }
        if (VimOptions::joinSpaces() &&
            (endcurr1 == '.' || endcurr1 == '!' || endcurr1 == '?')) {
          spaces[t]++;
        }
      }
    }

    segments[t] = curr;
    currsize = static_cast<int>(curr.size());
    sumsize += currsize + spaces[t];

    endcurr1 = endcurr2 = '\0';
    if (insertSpace && currsize > 0) {
      endcurr1 = curr.back();
      if (currsize > 1) endcurr2 = curr[currsize - 2];
    }
  }

  // Build the joined line.
  string joined;
  joined.reserve(static_cast<size_t>(sumsize));
  for (int t = 0; t < count; t++) {
    joined.append(static_cast<size_t>(spaces[t]), ' ');
    joined.append(segments[t]);
  }

  int col = sumsize - currsize - spaces[count - 1];

  lines[pos.line] = std::move(joined);
  lines.erase(
      lines.begin() + pos.line + 1,
      lines.begin() + pos.line + count);

  pos.setCol(std::min(col, lines[pos.line].lastCol()));
}

namespace {

void openLineAt(Lines& lines, CursorPos& pos, int newLine, const IndentOptions& options) {
  assert(!lines.empty());
  assert(pos.line >= 0 && pos.line < static_cast<int>(lines.size()));

  std::string indent = options.openedIndent(lines[pos.line]);
  const int indentLen = static_cast<int>(indent.size());
  lines.insert(lines.begin() + newLine, std::move(indent));
  pos.line = newLine;
  pos.setCol(indentLen);
}

}  // namespace

void openLineBelow(Lines& lines, CursorPos& pos, const IndentOptions& options) {
  openLineAt(lines, pos, pos.line + 1, options);
}

void openLineAbove(Lines& lines, CursorPos& pos, const IndentOptions& options) {
  openLineAt(lines, pos, pos.line, options);
}

} // namespace VimCore
