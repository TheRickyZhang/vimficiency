// Adapted from Neovim's operator-pending word motions and current_word, using
// Vimficiency's cursor steppers and slice boundaries.
// https://github.com/neovim/neovim/blob/7fea6d0e7c2e5929733a5bcc7b478fd8544a873b/src/nvim/textobject.c#L285-L702
// https://github.com/neovim/neovim/blob/7fea6d0e7c2e5929733a5bcc7b478fd8544a873b/src/nvim/insert.c#L2493
// https://github.com/vim/vim/blob/v9.1.0000/src/textobject.c#L307-L767

module vf.VimCore.VimMotionUtils;

import std.compat;
import vf.VimCore.VimCore;

namespace VimCore {

namespace {

[[gnu::used, gnu::retain]] const char neovimLicense[] =
#include "NeovimLicense.inc"
;

bool atEmptyLine(const Lines& lines, CursorPos pos) {
  return pos.col == 0 && gchar(lines, pos) == 0;
}

// Skip a row of characters of the same class in the given direction.
// Returns true if hit buffer edge (cursor stays at edge).
bool wordSkipChars(int cclass, bool forward, const Lines& lines, CursorPos& pos, bool big) {
  while (wordCharClassAt(lines, pos, big) == cclass) {
    int i = forward ? inc(lines, pos) : dec(lines, pos);
    if (i == -1) return true;
  }
  return false;
}

}  // namespace

// Port of fwd_word(count, bigword, eol=true) — operator-pending forward `w`.
//
// Deliberate divergence: Neovim's eol checks are `i >= 1`, so landing on the
// NUL slot (inc == 2) also stops the last word there, and nv_wordcmd's
// adjust_cursor then backs onto the last char inclusive. We test `i == 1` so
// the scan keeps going and reports the line crossing instead unless the caller
// requests the literal line end for exclusive operator resolution. The interpreter
// (shouldStopAtEndOfLine) relies on seeing goalPos on the next line to apply
// the "dw on last word of line doesn't take the newline" rule.
bool fwdWordOperator(CursorPos& pos, const Lines& lines, bool big, int count, bool stopAtLineEnd) {
  const auto atLineEnd = [stopAtLineEnd](int i) { return i == 1 || (stopAtLineEnd && i == 2); };
  while (--count >= 0) {
    int sclass = wordCharClassAt(lines, pos, big);
    bool lastLine = (pos.line == lines.lastLine());
    int i = inc(lines, pos);
    if (i == -1 || (atLineEnd(i) && lastLine)) return false;
    if (atLineEnd(i) && count == 0) return true;

    if (sclass != 0) {
      while (wordCharClassAt(lines, pos, big) == sclass) {
        i = inc(lines, pos);
        if (i == -1 || (atLineEnd(i) && count == 0)) return true;
      }
    }

    while (wordCharClassAt(lines, pos, big) == 0) {
      if (atEmptyLine(lines, pos)) break;
      i = inc(lines, pos);
      if (i == -1 || (atLineEnd(i) && count == 0)) return true;
    }
  }
  return true;
}

// Port of bck_word(count, bigword, stop=false) — operator-pending backward `b`.
// Vim calls bck_word with stop=false from nv_bck_word for both motion and
// operator-pending use.
bool bckWordOperator(CursorPos& pos, const Lines& lines, bool big, int count) {
  bool stop = false;  // matches nv_bck_word(cap->count1, cap->arg, false)
  while (--count >= 0) {
    int sclass = wordCharClassAt(lines, pos, big);
    if (dec(lines, pos) == -1) return false;

    if (!stop || sclass == wordCharClassAt(lines, pos, big) || sclass == 0) {
      // Skip whitespace before the word. Stop on empty line.
      while (wordCharClassAt(lines, pos, big) == 0) {
        if (atEmptyLine(lines, pos)) goto finished;
        if (dec(lines, pos) == -1) return true;
      }
      // Move backward to start of this word.
      if (wordSkipChars(wordCharClassAt(lines, pos, big), false, lines, pos, big)) return true;
    }
    inc(lines, pos);  // overshot — forward one
finished:
    stop = false;
  }
  return true;
}

// Port of bckend_word(count, bigword, eol=false) — `ge`/`gE`. Vim's nv_g_cmd
// calls bckend_word with eol=false always (the early i==1 line-cross return
// inside the function does not fire).
bool bckEndWordOperator(CursorPos& pos, const Lines& lines, bool big, int count) {
  while (--count >= 0) {
    int sclass = wordCharClassAt(lines, pos, big);
    if (dec(lines, pos) == -1) return false;

    if (sclass != 0) {
      while (wordCharClassAt(lines, pos, big) == sclass) {
        if (dec(lines, pos) == -1) return true;
      }
    }

    while (wordCharClassAt(lines, pos, big) == 0) {
      if (atEmptyLine(lines, pos)) break;
      if (dec(lines, pos) == -1) return true;
    }
  }
  return true;
}

namespace {

// Port of `back_in_line` from textobject.c: move backward within the current
// line to the start of the current character class run. Does NOT cross lines.
void backInLine(CursorPos& pos, const Lines& lines, bool big) {
  int sclass = wordCharClassAt(lines, pos, big);
  while (pos.col > 0) {
    const int current = pos.col;
    pos.col = VimChar::previous(lines[pos.line], current);
    if (wordCharClassAt(lines, pos, big) != sclass) {
      pos.col = current;
      return;
    }
  }
}

// The non-virtual branch of Neovim's oneleft.
// Returns true if cursor moved (col was > 0), false otherwise.
bool oneLeftCursor(CursorPos& pos, const Lines& lines) {
  if (pos.col == 0) return false;
  pos.col = VimChar::previous(lines[pos.line], pos.col);
  return true;
}

}  // namespace

// General port of end_word from textobject.c. Parameterized over `stop` and
// `empty`. current_word uses (stop=true, empty=true); plain `e`/`E`/`de`/`dE`
// use (stop=false, empty=false). nv_wordcmd sets stop=true only for `cw`→`ce`.
bool endWord(CursorPos& pos, const Lines& lines, bool big, int count,
             bool stopAtCurrentWord, bool stopAtEmptyLine) {
  while (--count >= 0) {
    int sclass = wordCharClassAt(lines, pos, big);
    if (inc(lines, pos) == -1) return false;

    bool finished = false;
    if (wordCharClassAt(lines, pos, big) == sclass && sclass != 0) {
      if (wordSkipChars(sclass, true, lines, pos, big)) return false;
    } else if (!stopAtCurrentWord || sclass == 0) {
      while (wordCharClassAt(lines, pos, big) == 0) {
        if (stopAtEmptyLine && atEmptyLine(lines, pos)) {
          finished = true;
          break;
        }
        if (inc(lines, pos) == -1) return false;
      }
      if (!finished) {
        if (wordSkipChars(wordCharClassAt(lines, pos, big), true, lines, pos, big)) return false;
      }
    }
    if (!finished) dec(lines, pos);
    stopAtCurrentWord = false;
  }
  return true;
}

CurrentWordResult currentWord(CursorPos cursor, const Lines& lines, bool include,
                              bool big, bool hasLinesAbove, bool hasLinesBelow, int count, int stopAtEndCol) {
  backInLine(cursor, lines, big);
  CursorPos start = cursor;
  bool includeWhite = false;
  bool inclusive = true;
  if ((wordCharClassAt(lines, cursor, big) == 0) == include) {
    if (!endWord(cursor, lines, big, 1, /*stop=*/true, /*empty=*/true)) {
      return {CHAR_RANGE_OUTSIDE_BOUNDARY, cursor};
    }
  } else {
    bool advanced = fwdWordOperator(cursor, lines, big, 1, true);
    if (cursor.col > 0) {
      oneLeftCursor(cursor, lines);
    } else if (advanced || !hasLinesBelow) {
      if (decl(lines, cursor) == -1 && hasLinesAbove) {
        return {CHAR_RANGE_OUTSIDE_BOUNDARY, start};
      }
    }
    // At an empty bottom row with more lines below, fwd_word crosses to the
    // hidden row and decl returns to this empty row.
    includeWhite = include;
  }

  int selected = 1;
  while (selected < count &&
         (stopAtEndCol < 0 || (cursor.line == start.line && (inclusive ? VimChar::next(lines[cursor.line], cursor.col) : cursor.col) < stopAtEndCol))) {
    if (incl(lines, cursor) == -1) return {CHAR_RANGE_OUTSIDE_BOUNDARY, cursor};
    inclusive = true;
    if (include != (wordCharClassAt(lines, cursor, big) == 0)) {
      if (!fwdWordOperator(cursor, lines, big, 1, true) && selected + 1 < count &&
          !(stopAtEndCol >= 0 && cursor.col >= stopAtEndCol)) {
        return {CHAR_RANGE_OUTSIDE_BOUNDARY, cursor};
      }
      inclusive = oneLeftCursor(cursor, lines);
      if (!inclusive && hasLinesBelow && cursor.line == lines.lastLine()) {
        return {CHAR_RANGE_OUTSIDE_BOUNDARY, cursor};
      }
    } else if (!endWord(cursor, lines, big, 1, true, true)) {
      return {CHAR_RANGE_OUTSIDE_BOUNDARY, cursor};
    }
    ++selected;
  }
  if (includeWhite && (wordCharClassAt(lines, cursor, big) != 0 || !inclusive)) {
    CursorPos prev = start;
    if (oneLeftCursor(prev, lines)) {
      backInLine(prev, lines, big);
      if (wordCharClassAt(lines, prev, big) == 0 && prev.col > 0) start = prev;
    }
  }

  auto [begin, last] = std::minmax(start, cursor);
  return {CharRange(begin, CursorPos(last.line, inclusive ? VimChar::next(lines[last.line], last.col) : last.col)),
          {}, selected, inclusive};
}

}  // namespace VimCore
