module;
#include <cassert>
#include <cstdio>

module vf.Interpreter.EditInterpreter;

import std.compat;
import vf.Interpreter.EditHash;
import vf.Interpreter.ParserChar;
import vf.Interpreter.MovementInterpreter;
import vf.VimCore.Upstream.VimChar;
import vf.VimCore.CharMask;
import vf.VimCore.VimCore;
import vf.VimCore.VimEditUtils;
import vf.VimCore.VimEndpointUtils;
import vf.VimCore.VimMotionUtils;
import vf.VimCore.VimOptions;
import vf.Types.KeyNotation;
import vf.Utils.Debug;
import vf.Types.Lines;

using namespace std;

namespace Edit {

string formatEditParseError(const EditParseError& error) {
  switch (error.kind) {
    case EditParseErrorKind::InvalidOperatorOperand:
      return "invalid operator operand at offset " + to_string(error.offset);
    case EditParseErrorKind::MalformedSpecialKey:
      return "Malformed special key at byte offset " + to_string(error.offset);
  }
  assert(false && "Unhandled EditParseErrorKind");
  return "unknown parse error";
}

namespace {

inline int clampedToLastChar(const Line& line, int col) {
  return min(col, line.lastCol());
}

void applyMotionEdit(Lines& lines,
                     CursorPos& pos,
                     Mode& mode,
                     CharRange range,
                     bool inclusive,
                     VimCore::LineDeleteContext lineDeleteContext,
                     bool change, const IndentOptions& options,
                     InsertState& insert,
                     int leftColOffset = 0, int rightColOffset = 0) {
  const auto resolved = change
      ? (inclusive ? VimCore::ResolvedDeleteRange::characterwise(range)
                   : VimCore::resolveExclusiveChangeRange(range, lines))
      : (inclusive ? VimCore::resolveBlankLinePromotion(range, lines)
                   : VimCore::resolveExclusiveDeleteRange(range, lines));
  if (!VimCore::preservesEditBoundary(resolved, lines, leftColOffset, rightColOffset)) return;
  if (change && resolved.kind == VimCore::ResolvedDeleteRangeKind::Linewise) {
    const LineRange lineRange = resolved.lineRange;
    VimCore::linewiseChangeWithAutoindent(
        lines, pos, mode,
        lineRange.beginLine, lineRange.endLine - 1, lines[lineRange.beginLine], options);
    insert.didAutoindent = options.autoindent;
    return;
  }
  VimCore::deleteResolvedRangeAndUpdatePos(
      lines, resolved, pos, change ? Mode::Insert : Mode::Normal,
      lineDeleteContext);
  if (change) mode = Mode::Insert;
}

// Check if position is "past end" (col == line.size())
// Word motions return this when they reach EOF, distinguishing:
// - landed on valid word boundary (col < line.size())
// - wanted to go further but hit EOF (col == line.size())
bool isPastEndPosition(const Lines& lines, const CursorPos& pos) {
  // Lines invariant: buffer always has at least one line
  if (pos.line > lines.lastLine()) return false;
  // For empty lines, col 0 IS the cursor position (not past end). Only treat
  // col == size as past-end when size > 0.
  int size = lines.getSize(pos.line);
  return size > 0 && pos.col == size;
}

bool inBoundaryRegion(const CursorPos& pos, const Lines& lines,
                      int leftColOffset, int rightColOffset) {
  if (pos.line < 0 || pos.line > lines.lastLine()) return true;
  if (pos.line == 0 && pos.col < leftColOffset) return true;
  if (pos.line == lines.lastLine() && rightColOffset > 0 &&
      pos.col >= lines.getSize(pos.line) - rightColOffset) {
    return true;
  }
  return false;
}

VimCore::WordBoundaryContext makeWordBoundaryContext(
    int leftColOffset, int rightColOffset,
    bool hasLinesAbove, bool hasLinesBelow) {
  VimCore::WordBoundaryContext boundary;
  boundary.leftColOffset = leftColOffset;
  boundary.rightColOffset = rightColOffset;
  boundary.hasLinesAbove = hasLinesAbove;
  boundary.hasLinesBelow = hasLinesBelow;
  boundary.clampOutside = false;
  return boundary;
}

bool updatesDotRepeat(Mode mode, string_view e) {
  if (mode != Mode::Normal || e == ".") return false;

  if (e.size() == 1) {
    switch (e[0]) {
      case 'j': case 'k': case 'h': case 'l':
      case 'w': case 'W': case 'b': case 'B':
      case 'e': case 'E': case '0': case '^': case '$':
      case '}': case '{': case ')': case '(':
        return false;
      default:
        return true;
    }
  }

  return e != "ge" && e != "gE";
}

bool isFindOperator(string_view edit) {
  return edit.size() >= 2 && (edit[0] == 'c' || edit[0] == 'd') && isFindCommand(edit[1]);
}

bool isValidNormalEditOnEmptyLine(string_view e) {
  switch (hash(e)) {
    case hash("i"): case hash("a"): case hash("I"): case hash("A"):
    case hash("o"): case hash("O"): case hash("dd"): case hash("cc"): case hash("S"):
    case hash("c$"): case hash("C"): case hash("d$"): case hash("D"):
    case hash("J"): case hash("gJ"):
    // Char-delete operators on empty line: Vim no-ops, doesn't beep.
    case hash("x"): case hash("X"): case hash("s"):
    case hash("d0"): case hash("d^"): case hash("c0"): case hash("c^"):
    // Dot-repeat: only valid if there's something to repeat. We assert at
    // dot-handling time; on empty line `.` itself is fine to dispatch.
    case hash("."):
    case hash("w"): case hash("W"): case hash("b"): case hash("B"):
    case hash("e"): case hash("E"): case hash("ge"): case hash("gE"):
    case hash("dw"): case hash("dW"): case hash("db"): case hash("dB"):
    case hash("de"): case hash("dE"): case hash("dge"): case hash("dgE"):
    case hash("d}"): case hash("d{"): case hash("d)"): case hash("d("):
    case hash("dj"): case hash("dk"): case hash("cj"): case hash("ck"):
    case hash("cw"): case hash("cW"): case hash("cb"): case hash("cB"):
    case hash("ce"): case hash("cE"): case hash("cge"): case hash("cgE"):
    case hash("c}"): case hash("c{"): case hash("c)"): case hash("c("):
    case hash("diw"): case hash("daw"): case hash("diW"): case hash("daW"):
    case hash("ciw"): case hash("caw"): case hash("ciW"): case hash("caW"):
    // Quote text objects: no-op on empty line (no quote to find).
    case hash("da\""): case hash("di\""): case hash("da'"): case hash("di'"):
    case hash("da`"): case hash("di`"):
    case hash("ca\""): case hash("ci\""): case hash("ca'"): case hash("ci'"):
    case hash("ca`"): case hash("ci`"):
    // Bracket text objects: no-op on empty line (no bracket to find).
    case hash("da("): case hash("di("): case hash("da)"): case hash("di)"):
    case hash("da{"): case hash("di{"): case hash("da}"): case hash("di}"):
    case hash("da["): case hash("di["): case hash("da]"): case hash("di]"):
    case hash("da<"): case hash("di<"): case hash("da>"): case hash("di>"):
    case hash("daB"): case hash("diB"): case hash("dab"): case hash("dib"):
    case hash("ca("): case hash("ci("): case hash("ca)"): case hash("ci)"):
    case hash("ca{"): case hash("ci{"): case hash("ca}"): case hash("ci}"):
    case hash("ca["): case hash("ci["): case hash("ca]"): case hash("ci]"):
    case hash("ca<"): case hash("ci<"): case hash("ca>"): case hash("ci>"):
    case hash("caB"): case hash("ciB"): case hash("cab"): case hash("cib"):
    // Sentence text objects: no-op on empty line (no sentence content).
    case hash("das"): case hash("dis"): case hash("cas"): case hash("cis"):
    // Paragraph text objects: handled linewise; safe to invoke on empty line.
    case hash("dap"): case hash("dip"): case hash("cap"): case hash("cip"):
    case hash("0"): case hash("^"): case hash("$"):
    case hash("j"): case hash("k"): case hash("h"): case hash("l"):
    case hash("}"): case hash("{"): case hash(")"): case hash("("):
    case hash("<Esc>"):
      return true;
    default:
      return false;
  }
}

// -----------------------------------------------------------------------------
// Shared d/c operator helpers - compute range and delete with given mode
// These ensure d and c operators have identical range computation.
// -----------------------------------------------------------------------------

// de/dE/ce/cE: delete to end of word (inclusive motion)
void deleteToWordEnd(Lines& lines, CursorPos& pos, int count, bool big, Mode mode,
                     bool stopAtCurrentWord = false) {
  CursorPos goalPos = pos;
  VimCore::endWord(goalPos, lines, big, count, stopAtCurrentWord);

  if (isPastEndPosition(lines, goalPos)) {
    // e motion wanted to go past EOF - delete to last char inclusive
    goalPos.setCol(lines[goalPos.line].lastCol());
  }

  // Inclusive delete: goalPos >= pos means we have something to delete
  // This handles the case where motion didn't move (single char at EOF)
  if (goalPos.line > pos.line || goalPos.col >= pos.col) {
    CharRange r(pos, VimCore::onePastOnSameLine(lines, goalPos));
    auto resolved = mode == Mode::Insert
        ? VimCore::resolveWordOperatorChangeMotion(
              VimCore::WordOperatorTarget::DeleteToWordEnd, r, pos, lines)
        : VimCore::resolveWordOperatorMotion(
              VimCore::WordOperatorTarget::DeleteToWordEnd, r, pos, lines);
    VimCore::deleteResolvedRangeAndUpdatePos(lines, resolved, pos, mode);
  }
}

// A counted dd, cc or $ needs at least one line below to extend its range.
int countedLines(int requested, int available) {
  return requested > 1 && available == 1 ? 0 : min(requested, available);
}

// dge/dgE: delete backward to previous word end (inclusive motion)
// Returns false when the motion fails, which cancels the operator.
bool deleteBackToWordEnd(Lines& lines, CursorPos& pos, int count, bool big, Mode mode) {
  CursorPos initialPos = pos;
  // `bckEndWordOperator` returns false only on Vim's bckend_word FAIL — i.e.,
  // the initial dec_cursor at the start of an iteration hits start of buffer.
  // Mid-iteration `dec_cursor()==-1` returns OK, so partial counts succeed.
  if (!VimCore::bckEndWordOperator(initialPos, lines, big, count)) {
    pos = initialPos;
    return false;
  }

  if (initialPos < pos) {
    auto resolved = mode == Mode::Insert
        ? VimCore::resolveWordOperatorChangeMotion(
              VimCore::WordOperatorTarget::DeleteBackToWordEnd,
              CharRange(initialPos, pos), pos, lines)
        : VimCore::resolveWordOperatorMotion(
              VimCore::WordOperatorTarget::DeleteBackToWordEnd,
              CharRange(initialPos, pos), pos, lines);
    VimCore::deleteResolvedRangeAndUpdatePos(lines, resolved, pos, mode);
  }
  return true;
}

// Application
// -----------------------------------------------------------------------------

// Error on actions that don't do anything - these should be pruned by search logic.
// Note: something like 3dw on a line may do nothing on 2nd/3rd dw, but since
// we can't prune that easily without doing equivalent work as the action, it's fine.
// TODO: we can apply the same technique to Motions as well
// Neovim's insert_check, before each key.
void beginInsertKey(InsertState& insert) {
  if (insert.updateStartOrig) insert.startOrig = insert.start;
}

// Neovim's stop_arrow, before each change.
void beginInsertChange(InsertState& insert, CursorPos pos) {
  if (insert.moved) {
    insert.start = pos;
    if (insert.start.col > insert.startOrig.col && !insert.needUndo) insert.updateStartOrig = false;
  } else if (insert.needUndo) {
    insert.start = min<Pos>(insert.start, pos);
  }
  insert.moved = false;
  insert.needUndo = false;
}

// The did_ai part of Neovim's stop_insert.
void stripAutoindent(Lines& lines, CursorPos& pos) {
  string& line = lines[pos.line];
  const auto blank = [](char c) { return c == ' ' || c == '\t'; };
  const size_t from = pos.col == ssize(line) && pos.col > 0 ? pos.col - 1 : pos.col;
  if (!ranges::all_of(string_view(line).substr(from), blank)) return;
  while (!line.empty() && blank(line.back())) line.pop_back();
  pos.setCol(min(pos.col, lines.getSize(pos.line)));
}

void applyEditKeys(Lines& lines, CursorPos& pos, Mode& mode, const ParsedEdit& edit,
                   DotRepeat* lastEdit, bool hasLinesBelow,
                   int leftColOffset, int rightColOffset,
                   bool hasLinesAbove, InsertState& insert, const IndentOptions& options) {
  // Lines invariant: buffer always has at least one line (minimum: {""})
  assert(!lines.empty());

  const auto changeLines = [&](int firstLine, int lastLine) {
    VimCore::linewiseChangeWithAutoindent(
        lines, pos, mode, firstLine, lastLine, lines[firstLine], options);
    insert.didAutoindent = options.autoindent;
  };

  string storage;
  const string_view e = edit.base(storage);
  int count = edit.effectiveCount();
  size_t h = hash(e);

  // Dot repeat: replay the last buffer-modifying command. With nothing to
  // repeat (`.` after no prior edit, or after edits that all no-oped), Vim
  // beeps and does nothing — match that by returning.
  if (mode == Mode::Normal && e == ".") {
    if (!lastEdit || lastEdit->empty()) return;
    if (edit.hasCount()) lastEdit->count = count;
    ParsedEdit repeat = lastEdit->asEdit();
    applyEdit(lines, pos, mode, repeat, nullptr, hasLinesBelow,
              leftColOffset, rightColOffset, hasLinesAbove, &insert, options);  // don't update lastEdit
    return;
  }

  // Update dot repeat register for buffer-modifying Normal mode commands.
  // Vim doesn't update the redo register for no-op edits (`x` on an empty
  // line, `Ndd` when fewer than N lines remain, etc.). We approximate that
  // by snapshotting the buffer/cursor here and only committing the new
  // dot-cmd if the execution actually changed something. The proposed update
  // is staged here; commit happens at end of applyEdit.
  optional<DotRepeat> stagedDot;
  Lines preLines;
  CursorPos prePos = pos;
  if (lastEdit && updatesDotRepeat(mode, e)) {
    stagedDot = DotRepeat{string(e), edit.rawCount()};
    preLines = lines;
  }
  struct DotCommitGuard {
    DotRepeat* slot;
    optional<DotRepeat>& staged;
    const Lines& pre;
    const Lines& post;
    const CursorPos& prePos;
    const CursorPos& postPos;
    const Mode& mode;
    ~DotCommitGuard() {
      if (!slot || !staged) return;
      if (mode != Mode::Insert && pre == post && prePos.line == postPos.line &&
          prePos.col == postPos.col) {
        return;
      }
      *slot = std::move(*staged);
    }
  } dotGuard{lastEdit, stagedDot, preLines, lines, prePos, pos, mode};

  int n = lines.lastLine() + 1;

  // Past-end cursor: only valid after linewise deletion with hasLinesBelow.
  // The only valid command from here is 'k' to move back into the buffer.
  if (pos.line >= n) {
    assert(hasLinesBelow && "cursor past end only valid with hasLinesBelow");
    assert(e == "k" && "only 'k' is valid from past-end cursor");
    pos.line = max(0, pos.line - count);
    pos.clampColPreservingTarget(VimCore::clampCol(lines, pos.targetCol, pos.line));
    return;
  }

  Line& line = lines[pos.line];
  int m = lines.getSize(pos.line);
  bool hasBoundaryContext =
      leftColOffset > 0 || rightColOffset > 0 || hasLinesAbove || hasLinesBelow;
  VimCore::LineDeleteContext lineDeleteContext{
      .hasLinesAbove = hasLinesAbove,
      .hasLinesBelow = hasLinesBelow,
  };

  if (mode == Mode::Normal && isFindOperator(e)) {
    const auto target = parseDisplayChar(e.substr(2));
    if (!target) return;
    const bool forward = e[1] == 'f' || e[1] == 't';
    const bool till = e[1] == 't' || e[1] == 'T';
    const int col = VimCore::findCharInLine(*target, line, pos.col, forward, till, count, false);
    if (col < 0) return;
    const CharRange range = forward ? CharRange{pos, {pos.line, VimChar::next(line, col)}}
                                    : CharRange{{pos.line, col}, pos};
    if (e.front() == 'c') mode = Mode::Insert;
    VimCore::deleteRangeAndUpdatePos(lines, range, pos, mode);
    return;
  }

  // Handle visual mode sequences first (before empty line check)
  // These are parsed as complete tokens like "vjd", "v}d", "vwhjd"
  if (mode == Mode::Normal && e.size() >= 2 && e[0] == 'v') {
    char op = e.back();  // 'd' or 'c'
    if (op != 'd' && op != 'c') {
      assert(false && "Visual mode sequence must end with 'd' or 'c'");
    }

    // Extract motion part (between 'v' and operator)
    string movementSeq(e.substr(1, e.size() - 2));

    // Record anchor position
    CursorPos anchor = pos;

    // Apply motions to get end position
    auto motions = parseEdits(movementSeq);
    assert(motions);
    for (const auto& motion : *motions) {
      const int steps = motion.effectiveCount();
      if (motion.edit == "j" || motion.edit == "k") {
        VimCore::moveVisualLine(pos, lines, motion.edit == "j" ? steps : -steps);
      } else if (motion.edit == "h" || motion.edit == "l") {
        const int delta = motion.edit == "h" ? -steps : steps;
        pos.setCol(pos.col + clamp(delta, -pos.col, lines.getSize(pos.line) - pos.col));
      } else {
        applyEdit(lines, pos, mode, motion, nullptr, false, 0, 0, false, nullptr, options);
      }
    }
    VimCore::deleteVisualSelection(lines, anchor, pos, op == 'c' ? Mode::Insert : Mode::Visual);
    if (op == 'c') mode = Mode::Insert;
    return;
  }

  // Empty line: only switch to insert mode, vertical motion, navigation, and word motions
  // (empty line is considered a "word" for dw/dW purposes)
  if (line.empty() && mode == Mode::Normal) {
    if (!isValidNormalEditOnEmptyLine(e)) {
      std::string msg = "Edit " + std::string(e) + " invalid on empty line";
      const char* res = msg.c_str();
      assert(false && res);
    }
  }

  if (mode == Mode::Normal) {
    // <Esc> in Normal mode is a no-op (matches Vim: clears any pending
    // operator but otherwise does nothing). Reached when a c-operator
    // text-object motion failed and didn't transition to Insert mode.
    if (e == "<Esc>") {
      return;
    }
    // Handle r{char} specially. Recall this fails if not enough characters.
    if (e.size() >= 2 && e[0] == 'r') {
      optional<char> target;
      if (e.size() == 2) {
        target = e[1];
      } else if (e[1] == '<') {
        target = parseDisplayChar(e.substr(1));
        if (!target.has_value() && (e == "r<Esc>" || e == "r<Escape>")) {
          return;
        }
      }
      if (!target.has_value()) {
        assert(false && "unsupported r{char} target");
      }
      if (pos.col + count > m) {
        // Not enough chars to replace — Vim no-ops with a beep.
        return;
      }
      for (int i = 0; i < count; i++) {
        line[pos.col + i] = *target;
      }
      pos.setCol(pos.col + count - 1);
      return;
    }

    switch (hash(e)) {
      case hash("x"): {
        const int end = VimCore::advanceColumn(line, pos.col, count);
        line.erase(pos.col, end - pos.col);
        pos.setCol(clampedToLastChar(line, pos.col));
        return;
      }

      case hash("X"): {
        const int begin = VimCore::advanceColumn(line, pos.col, -count);
        line.erase(begin, pos.col - begin);
        pos.setCol(begin);
        return;
      }

      case hash("~"):
        // Vim clamps count to chars remaining at or after cursor.
        count = std::min(count, m - pos.col);
        for (int i = 0; i < count; i++) {
          char& c = line[pos.col + i];
          if (isupper(c)) c = tolower(c);
          else if (islower(c)) c = toupper(c);
        }
        pos.setCol(clampedToLastChar(line, pos.col + count));
        return;

      case hash("J"):
      case hash("gJ"): {
        const int lineCount = min(max(count, 2), n - pos.line);
        if (lineCount == 1) {
          // nv_join clamps counts above two to a one-line join at column zero.
          if (count > 2) pos.setCol(0);
          return;
        }
        VimCore::joinLineRange(lines, pos, lineCount, e == "J");
        return;
      }

      case hash("dd"):
        count = countedLines(count, n - pos.line);
        if (count == 0) return;
        VimCore::deleteLineRangeAndUpdatePos(
            lines, LineRange(pos.line, pos.line + count), pos, lineDeleteContext);
        return;

      case hash("cc"): case hash("S"): {
        count = countedLines(count, n - pos.line);
        if (count == 0) return;
        changeLines(pos.line, pos.line + count - 1);
        return;
      }

      case hash("o"): case hash("O"): {
        if (e == "o") VimCore::openLineBelow(lines, pos, options);
        else VimCore::openLineAbove(lines, pos, options);
        insert.didAutoindent = options.autoindent;
        mode = Mode::Insert;
        return;
      }

      case hash("s"):
        line.erase(pos.col, count);
        mode = Mode::Insert;
        return;

      case hash("i"):
        mode = Mode::Insert;
        return;

      case hash("I"):
        // Vim's `I` lands at first non-blank; on an all-whitespace line it
        // instead moves past the indent (col == line size).
        pos.setCol(VimCore::isBlankLine(lines[pos.line])
                       ? lines.getSize(pos.line)
                       : VimCore::firstNonBlankColInLine(lines[pos.line]));
        mode = Mode::Insert;
        return;

      case hash("a"):
        pos.setCol(min(pos.col + 1, m));
        mode = Mode::Insert;
        return;

      case hash("A"):
        pos.setCol(m);
        mode = Mode::Insert;
        return;

      // --- Word deletion motions (d + motion) ---
      case hash("dw"):
      case hash("dW"):
        if (hasBoundaryContext && count == 1) {
          CharRange range = VimCore::wordOperatorRange(
              pos, lines, VimCore::WordOperatorTarget::DeleteToNextWord,
              e == "dW",
              makeWordBoundaryContext(leftColOffset, rightColOffset,
                                      hasLinesAbove, hasLinesBelow));
          if (range.begin == POSITION_OUTSIDE_BOUNDARY ||
              range.end == POSITION_OUTSIDE_BOUNDARY) {
            assert(false && "dw/dW has no effect or crosses boundary");
          }
          auto resolved = VimCore::resolveWordOperatorMotion(
              VimCore::WordOperatorTarget::DeleteToNextWord,
              range, pos, lines);
          VimCore::deleteResolvedRangeAndUpdatePos(
              lines, resolved, pos, Mode::Normal, lineDeleteContext);
          return;
        }
        {
          CursorPos end = pos;
          VimCore::fwdWordOperator(end, lines, e == "dW", count);
          applyMotionEdit(lines, pos, mode, {pos, end}, false, lineDeleteContext, false, options,
                          insert);
        }
        return;

      case hash("de"):
      case hash("dE"):
        if (hasBoundaryContext && count == 1) {
          CharRange range = VimCore::wordOperatorRange(
              pos, lines, VimCore::WordOperatorTarget::DeleteToWordEnd,
              e == "dE",
              makeWordBoundaryContext(leftColOffset, rightColOffset,
                                      hasLinesAbove, hasLinesBelow));
          if (range.begin == POSITION_OUTSIDE_BOUNDARY ||
              range.end == POSITION_OUTSIDE_BOUNDARY) {
            assert(false && "de/dE has no effect or crosses boundary");
          }
          auto resolved = VimCore::resolveWordOperatorMotion(
              VimCore::WordOperatorTarget::DeleteToWordEnd,
              range, pos, lines);
          VimCore::deleteResolvedRangeAndUpdatePos(
              lines, resolved, pos, Mode::Normal, lineDeleteContext);
          return;
        }
        deleteToWordEnd(lines, pos, count, e == "dE", Mode::Normal);
        return;

      case hash("db"):
      case hash("dB"):
        if (hasBoundaryContext && count == 1) {
          CharRange range = VimCore::wordOperatorRange(
              pos, lines, VimCore::WordOperatorTarget::DeleteBackToWordBegin,
              e == "dB",
              makeWordBoundaryContext(leftColOffset, rightColOffset,
                                      hasLinesAbove, hasLinesBelow));
          if (range.begin == POSITION_OUTSIDE_BOUNDARY ||
              range.end == POSITION_OUTSIDE_BOUNDARY) {
            assert(false && "db/dB has no effect or crosses boundary");
          }

          auto resolved = VimCore::resolveWordOperatorMotion(
              VimCore::WordOperatorTarget::DeleteBackToWordBegin,
              range, pos, lines);
          VimCore::deleteResolvedRangeAndUpdatePos(
              lines, resolved, pos, Mode::Normal, lineDeleteContext);
          return;
        }
        {
          CursorPos begin = pos;
          if (!VimCore::bckWordOperator(begin, lines, e == "dB", count)) {
            pos = begin;
            return;
          }
          applyMotionEdit(lines, pos, mode, {begin, pos}, false, lineDeleteContext, false, options,
                          insert);
        }
        return;

      case hash("dge"):
      case hash("dgE"):
        if (hasBoundaryContext && count == 1) {
          bool big = (e == "dgE");
          if (inBoundaryRegion(pos, lines, leftColOffset, rightColOffset)) {
            assert(false && "dge/dgE has no effect in boundary region");
          }

          CharRange range = VimCore::wordOperatorRange(
              pos, lines, VimCore::WordOperatorTarget::DeleteBackToWordEnd,
              big,
              makeWordBoundaryContext(leftColOffset, rightColOffset,
                                      hasLinesAbove, hasLinesBelow));
          if (range.begin == POSITION_OUTSIDE_BOUNDARY ||
              range.end == POSITION_OUTSIDE_BOUNDARY) {
            assert(false && "dge/dgE has no effect or crosses boundary");
          }
          auto resolved = VimCore::resolveWordOperatorMotion(
              VimCore::WordOperatorTarget::DeleteBackToWordEnd,
              range, pos, lines);
          VimCore::deleteResolvedRangeAndUpdatePos(
              lines, resolved, pos, Mode::Normal, lineDeleteContext);
          return;
        }
        if (pos.line == 0 && pos.col == 0) {
          // No word before cursor at buffer start; matches Vim's no-op.
          return;
        }
        deleteBackToWordEnd(lines, pos, count, e == "dgE", Mode::Normal);
        return;

      // dj: linewise delete current line + count lines below.
      // Vim's rule: requires at least 1 line below (j motion); count clamped
      // to lines remaining.
      case hash("dj"):
        {
          if (pos.line >= n - 1) return;  // j motion fails → no-op
          int linesBelow = n - 1 - pos.line;
          int actualCount = std::min(count, linesBelow);
          int endLine = pos.line + actualCount + 1;
          VimCore::deleteLineRangeAndUpdatePos(lines, LineRange(pos.line, endLine), pos, lineDeleteContext);
        }
        return;

      // dk: linewise delete current line + count lines above.
      case hash("dk"):
        {
          if (pos.line == 0) return;  // k motion fails → no-op
          int actualCount = std::min(count, pos.line);
          int beginLine = pos.line - actualCount;
          VimCore::deleteLineRangeAndUpdatePos(lines, LineRange(beginLine, pos.line + 1), pos, lineDeleteContext);
        }
        return;

      // cj: change current line + count lines below (linewise)
      case hash("cj"):
        {
          if (pos.line >= n - 1) return;  // j motion fails → no-op
          int linesBelow = n - 1 - pos.line;
          int actualCount = std::min(count, linesBelow);
          int lastLine = pos.line + actualCount;
          changeLines(pos.line, lastLine);
        }
        return;

      // ck: change current line + count lines above (linewise)
      case hash("ck"):
        {
          if (pos.line == 0) return;  // k motion fails → no-op
          int actualCount = std::min(count, pos.line);
          int beginLine = pos.line - actualCount;
          changeLines(beginLine, pos.line);
        }
        return;

      case hash("d0"):
        if (count > 1) {
          debug("d0: count", count, "ignored (0 motion doesn't use count)");
        }
        {
          CharRange r(CursorPos(pos.line, 0), CursorPos(pos.line, pos.col));
          VimCore::deleteRangeAndUpdatePos(lines, r, pos);
        }
        return;

      case hash("d^"):
        if (count > 1) {
          debug("d^: count", count, "ignored (^ motion doesn't use count)");
        }
        {
          CharRange r(CursorPos(pos.line, VimCore::firstNonBlankCursorCol(lines[pos.line])), pos);
          r.normalize();
          VimCore::deleteRangeAndUpdatePos(lines, r, pos);
        }
        return;

      // --- Change motions (c + motion) ---
      case hash("cw"):
      case hash("cW"): {
        const bool big = e == "cW";
        if (!line.empty() && !VimCore::CharMask::isBlank(line[pos.col])) {
          deleteToWordEnd(lines, pos, count, big, Mode::Insert, true);
        } else {
          CursorPos end = pos;
          VimCore::fwdWordOperator(end, lines, big, count);
          applyMotionEdit(lines, pos, mode, {pos, end}, false, lineDeleteContext, true, options,
                          insert);
        }
        mode = Mode::Insert;
        return;
      }

      case hash("ce"):
      case hash("cE"):
        deleteToWordEnd(lines, pos, count, e == "cE", Mode::Insert);
        mode = Mode::Insert;
        return;

      case hash("cb"):
      case hash("cB"):
        {
          CursorPos begin = pos;
          if (!VimCore::bckWordOperator(begin, lines, e == "cB", count)) {
            pos = begin;
            return;
          }
          applyMotionEdit(lines, pos, mode, {begin, pos}, false, lineDeleteContext, true, options,
                          insert);
        }
        return;

      case hash("cge"):
      case hash("cgE"):
        if (deleteBackToWordEnd(lines, pos, count, e == "cgE", Mode::Insert)) mode = Mode::Insert;
        return;

      case hash("c0"):
        if (count > 1) {
          debug("c0: count", count, "ignored (0 motion doesn't use count)");
        }
        {
          CharRange r(CursorPos(pos.line, 0), CursorPos(pos.line, pos.col));
          VimCore::deleteRangeAndUpdatePos(lines, r, pos, Mode::Insert);
        }
        mode = Mode::Insert;
        return;

      case hash("c^"):
        if (count > 1) {
          debug("c^: count", count, "ignored (^ motion doesn't use count)");
        }
        {
          CharRange r(CursorPos(pos.line, VimCore::firstNonBlankCursorCol(lines[pos.line])), pos);
          r.normalize();
          VimCore::deleteRangeAndUpdatePos(lines, r, pos, Mode::Insert);
        }
        mode = Mode::Insert;
        return;

      case hash("C"):
      case hash("c$"):
      case hash("D"):
      case hash("d$"): {
        count = countedLines(count, n - pos.line);
        if (count == 0) return;
        const int last = pos.line + count - 1;
        applyMotionEdit(lines, pos, mode, {pos, {last, lines.getSize(last)}}, true, lineDeleteContext,
                        e == "C" || e == "c$", options, insert);
        return;
      }

      // --- Paragraph motions ---
      // Both } and { are exclusive motions resolved to characterwise or linewise.
      // See VimEditUtils.h for the full rule description and examples.
      case hash("d}"):
      case hash("c}"):
        {
          CursorPos end = pos;
          if (!VimCore::motionParagraphNext(end, lines, count)) return;
          // On the last line } lands on the last character and is inclusive.
          const bool inclusive = end.line == lines.lastLine() && !lines[end.line].empty();
          if (inclusive) end = {end.line, lines.getSize(end.line)};
          applyMotionEdit(lines, pos, mode, {pos, end}, inclusive, lineDeleteContext, e[0] == 'c',
                          options, insert);
        }
        return;

      case hash("d{"):
      case hash("c{"):
        {
          CursorPos begin = pos;
          if (!VimCore::motionParagraphPrev(begin, lines, count)) return;
          applyMotionEdit(lines, pos, mode, {begin, pos}, false, lineDeleteContext, e[0] == 'c',
                          options, insert);
        }
        return;

      // --- Sentence motions ---
      // Both ) and ( are exclusive motions resolved to characterwise or linewise.
      // See VimEditUtils.h for the full rule description and examples.
      case hash("d)"):
      case hash("c)"):
      case hash("d("):
      case hash("c("):
        {
          // findsent's backward scan through closers can land before the cursor
          // even for `)`, so the range is [min, max).
          const bool forward = e[1] == ')';
          const CursorPos endpoint = VimCore::sentenceOperatorEndpoint(
              pos, lines, forward, count,
              hasBoundaryContext ? (forward ? rightColOffset : leftColOffset) : 0,
              hasBoundaryContext && (forward ? hasLinesBelow : hasLinesAbove));
          if (endpoint == POSITION_OUTSIDE_BOUNDARY) return;
          applyMotionEdit(lines, pos, mode, {min(pos, endpoint), max(pos, endpoint)}, false,
                          lineDeleteContext, e[0] == 'c', options, insert);
        }
        return;

      // Bare navigation motions reach applyEdit from TransformOptimizer result
      // sequences and `v{motion}d` recursion; plain cursor semantics apply.
      case hash("j"): case hash("k"): case hash("h"): case hash("l"):
      case hash("w"): case hash("W"): case hash("b"): case hash("B"):
      case hash("e"): case hash("E"): case hash("ge"): case hash("gE"):
      case hash("0"): case hash("^"): case hash("$"):
      case hash("}"): case hash("{"): case hash(")"): case hash("("):
        applyParsedMovement(pos, ParsedMovement(e, edit.rawCount()), lines,
                            NavContext());
        return;
    }

    // --- Text object operations: operator + modifier + object ---
    // Pattern: [d|c] + [i|a] + [w|W|"|'|(|)|{|}|[|]|<|>|b|B]
    if (e.size() == 3 && (e[0] == 'd' || e[0] == 'c') && (e[1] == 'i' || e[1] == 'a')) {
      char op = e[0];
      bool inner = (e[1] == 'i');
      char obj = e[2];

      if (obj == 'w' || obj == 'W') {
        const auto word = VimCore::currentWord(pos, lines, !inner, obj == 'W',
                                               hasLinesAbove, hasLinesBelow, count);
        if (!word.range.isValid()) {
          pos = lines.clamp(word.cursorOnFailure);
          return;
        }
        applyMotionEdit(lines, pos, mode, word.range, word.inclusive, lineDeleteContext, op == 'c',
                        options, insert, leftColOffset, rightColOffset);
        return;
      }

      VimCore::TextObjectRange object;
      const auto bracket = [&](char open, char close) {
        object = VimCore::bracketTextObjectRange(
            pos, lines, inner, open, close, count, leftColOffset, rightColOffset);
      };
      if (obj == '"' || obj == '\'' || obj == '`') {
        object = {VimCore::quoteTextObjectRange(
                      pos, lines, inner, obj, count, leftColOffset, rightColOffset), true};
      } else if (obj == '(' || obj == ')' || obj == 'b') {
        bracket('(', ')');
      } else if (obj == '{' || obj == '}' || obj == 'B') {
        bracket('{', '}');
      } else if (obj == '[' || obj == ']') {
        bracket('[', ']');
      } else if (obj == '<' || obj == '>') {
        bracket('<', '>');
      } else if (obj == 's') {
        object = VimCore::sentenceTextObjectRange(pos, lines, inner, count);
      } else if (obj == 'p') {
        // Paragraph text object: always linewise. Handle directly here and
        // return — the generic CharRange dispatch below doesn't fit.
        LineRange lineRange = VimCore::paragraphTextObjectRange(
            pos.line, lines, inner, count);
        if (lineRange.beginLine < 0 || lineRange.endLine < 0 ||
            lineRange.beginLine >= lineRange.endLine) {
          // Vim's current_par FAIL: operator is cleared, cursor unchanged,
          // no mode transition (even for `cap`/`cip`).
          return;
        }
        if (op == 'd') {
          VimCore::deleteLineRangeAndUpdatePos(lines, lineRange, pos, lineDeleteContext);
        } else {
          changeLines(lineRange.beginLine, lineRange.endLine - 1);
        }
        return;
      }

      if (!object.range.isValid()) return;
      if (object.range.isEmpty()) pos = object.range.begin;
      applyMotionEdit(lines, pos, mode, object.range, object.inclusive, lineDeleteContext, op == 'c',
                      options, insert);
      return;
    }
  }

  if (mode == Mode::Insert) {
    switch (hash(e)) {
      case hash("<Esc>"):
        if (insert.didAutoindent) stripAutoindent(lines, pos);
        insert.didAutoindent = false;
        if (pos.col > 0) pos.setCol(pos.col - 1);
        mode = Mode::Normal;
        return;

      // Port of Neovim's ins_bs (insert.c). 'backspace' holds "start", not
      // "nostop": <C-w> and <C-u> stop where the insert began, then go past it.
      case hash("<BS>"): case hash("<C-w>"): case hash("<C-u>"): {
        if (pos.col == 0 && pos.line == 0) return;
        beginInsertChange(insert, pos);
        if (pos.col == 0) {
          const int previousLen = lines.getSize(pos.line - 1);
          CursorPos joinPos(pos.line - 1, 0);
          VimCore::joinLineRange(lines, joinPos, 2, false);
          if (pos.line == insert.start.line) insert.start = {pos.line - 1, previousLen};
          pos = CursorPos(pos.line - 1, previousLen);
          insert.didAutoindent = false;
          return;
        }
        if (e == "<BS>") {
          // `smarttab` + `bs=indent`: when cursor sits inside leading
          // whitespace, `<BS>` deletes back to the previous shiftwidth boundary
          // in one press (not one char). Mirrors ChangeGoalHandler's
          // `bsCountForIndent` accounting. Trip wire: `Verify_InsertNewline`
          // (`i<BS>  <BS><Esc>` on `[" ", " ", ""]` — the final `<BS>` must
          // delete the whole `"  "` indent, not one space).
          const std::string& line = lines[pos.line];
          const auto before = std::string_view(line).substr(0, pos.col);
          int deleteToCol = pos.col - 1;
          int fill = 0;
          if (IndentOptions::leadingIndent(before).size() == before.size()) {
            const int step = options.backspaceWidth();
            const int target = ((options.columns(before) - 1) / step) * step;
            int width = 0;
            for (deleteToCol = 0; width < target; ++deleteToCol) {
              const int next = width + (before[deleteToCol] == '\t' ? options.tabstop - width % options.tabstop : 1);
              if (next > target) break;
              width = next;
            }
            fill = target - width;
          }
          lines[pos.line].replace(deleteToCol, pos.col - deleteToCol, fill, ' ');
          pos.setCol(deleteToCol + fill);
        } else {
          int stop = pos.line == insert.startOrig.line && insert.startOrig.col < pos.col
              ? insert.startOrig.col : 0;
          if (e == "<C-u>" && options.autoindent) {
            const int indent = static_cast<int>(IndentOptions::leadingIndent(line).size());
            if (indent < pos.col) stop = max(stop, indent);
          }
          int col = pos.col;
          int wordClass = 0;
          do {
            const int previous = VimChar::previous(line, col);
            if (e == "<C-w>") {
              const int previousClass = VimChar::wordClass(line, previous);
              if (wordClass != 0 && previousClass != wordClass) break;
              wordClass = previousClass;
            }
            col = previous;
          } while (col > stop);
          line.erase(col, pos.col - col);
          pos.setCol(col);
        }
        if (pos.col <= 1) insert.didAutoindent = false;
        // Neovim nightlies from vim-patch 9.2.1538 on also move `start` back here.
        if (pos.line == insert.startOrig.line) {
          insert.startOrig.col = min(insert.startOrig.col, pos.col);
        }
        return;
      }

      case hash("<Del>"):
        beginInsertChange(insert, pos);
        insert.didAutoindent = false;
        if (pos.col < m) {
          line.erase(pos.col, VimChar::next(line, pos.col) - pos.col);
          pos.setCol(pos.col);
        } else if (pos.line < lines.lastLine()) {
          VimCore::joinLineRange(lines, pos, 2, false);
          pos.setCol(m);
        }
        return;

      case hash("<CR>"): {
        // Vim's insert-mode `<CR>` with autoindent (Neovim default):
        //   1. Compute split: `left=[0,col)`, `right=[col,EOL)`.
        //   2. Compute autoindent = leading whitespace of `left`.
        //   3. Strip leading whitespace from `right` (the moved chars).
        //   4. If `did_ai` is still set (pending autoindent from a previous
        //      `<CR>` with no user typing since), TRUNCATE the old line to
        //      "" — Vim's `trunc_line` path in change.c open_line. The
        //      moved-content `right` and the new autoindent are unaffected.
        //   5. New line = autoindent + stripped_right; cursor at column
        //      `len(autoindent)`.
        // Trip wires: `Verify_InsertNewline` (`ib<CR><Esc>` strips moved
        // trailing whitespace; `i<CR><CR><Esc>` truncates the first
        // autoindented line on the second `<CR>`).
        beginInsertChange(insert, pos);
        if (!options.autoindent) {
          VimCore::insertText(lines, pos, "\n");
          return;
        }
        const std::string& srcLine = lines[pos.line];
        int splitCol = std::min(pos.col, lines.getSize(pos.line));
        std::string leftPart = srcLine.substr(0, splitCol);
        std::string rightPart = srcLine.substr(splitCol);
        size_t rightStart = 0;
        while (rightStart < rightPart.size() &&
               (rightPart[rightStart] == ' ' ||
                rightPart[rightStart] == '\t')) {
          rightStart++;
        }
        rightPart.erase(0, rightStart);
        std::string autoindent = options.openedIndent(leftPart);
        bool truncateOldLine = insert.didAutoindent;
        std::string newLineContent = autoindent + rightPart;
        lines[pos.line] = truncateOldLine ? std::string{} : leftPart;
        lines.insert(lines.begin() + pos.line + 1, newLineContent);
        pos.line += 1;
        pos.setCol(static_cast<int>(autoindent.size()));
        insert.didAutoindent = true;
        return;
      }

      // An arrow at the buffer or line edge beeps and changes nothing.
      case hash("<Left>"):
        if (pos.col == 0) return;
        pos.setCol(VimChar::previous(line, pos.col));
        insert.moved = true;
        insert.didAutoindent = false;
        return;

      case hash("<Right>"):
        if (pos.col >= m) return;
        pos.setCol(VimChar::next(line, pos.col));
        insert.moved = true;
        insert.didAutoindent = false;
        return;

      case hash("<Up>"): case hash("<Down>"): {
        const int target = pos.line + (e == "<Up>" ? -1 : 1);
        if (target < 0 || target > lines.lastLine()) return;
        if (insert.didAutoindent) {
          CursorPos left = pos;
          stripAutoindent(lines, left);
        }
        pos.line = target;
        pos.clampColPreservingTarget(min(pos.targetCol, lines.getSize(target)));
        insert.moved = true;
        insert.didAutoindent = false;
        return;
      }
    }
  }

  assert(false && "Unknown edit");
}

}  // namespace

void applyEdit(Lines& lines, CursorPos& pos, Mode& mode, const ParsedEdit& edit,
               DotRepeat* lastEdit, bool hasLinesBelow,
               int leftColOffset, int rightColOffset,
               bool hasLinesAbove, InsertState* insertState, const IndentOptions& options) {
  InsertState local;
  InsertState& insert = insertState ? *insertState : local;
  const bool wasInsert = mode == Mode::Insert;
  if (wasInsert) beginInsertKey(insert);
  applyEditKeys(lines, pos, mode, edit, lastEdit, hasLinesBelow, leftColOffset, rightColOffset,
                hasLinesAbove, insert, options);
  // A dot repeat already recorded its start through the nested call.
  if (!wasInsert && mode == Mode::Insert && edit.edit != ".") {
    const bool openLine = edit.edit == "o" || edit.edit == "O";
    const Pos start(pos.line, openLine ? 0 : pos.col);
    insert = {.didAutoindent = insert.didAutoindent, .start = start, .startOrig = start};
  }
}

void typeText(Lines& lines, CursorPos& pos, InsertState& insert, string_view text) {
  beginInsertKey(insert);
  beginInsertChange(insert, pos);
  VimCore::insertText(lines, pos, text);
  insert.didAutoindent = false;
}

// =============================================================================
// Edit Sequence Parsing
// =============================================================================

expected<vector<ParsedEdit>, EditParseError> parseEdits(string_view sv) {
  vector<ParsedEdit> result;
  size_t i = 0;

  while (i < sv.size()) {
    int cnt = parseCount(sv, i);
    if (i == sv.size()) break;
    char c = sv[i];

    // Handle <...> notation for special keys
    if (c == '<') {
      size_t close = sv.find('>', i);
      if (close != string_view::npos) {
        string_view special = sv.substr(i, close - i + 1);
        result.push_back(ParsedEdit{special, cnt});
        i = close + 1;
        continue;
      }
      return unexpected(EditParseError{
          .kind = EditParseErrorKind::MalformedSpecialKey,
          .offset = i,
      });
    }

    // Handle r{char} - replace with specific character
    if (c == 'r' && i + 1 < sv.size()) {
      if (sv[i + 1] == '<') {
        size_t close = sv.find('>', i + 1);
        if (close != string_view::npos) {
          result.push_back(ParsedEdit{sv.substr(i, close - i + 1), cnt});
          i = close + 1;
          continue;
        }
      }
      result.push_back(ParsedEdit{sv.substr(i, 2), cnt});
      i += 2;
      continue;
    }

    // Operators that take motions: d, c
    if (c == 'd' || c == 'c') {
      const size_t start = i;
      if (auto op = parseOperator(sv, i, cnt)) {
        result.emplace_back(sv.substr(start, i - start), *op);
        continue;
      }
      if (i + 1 < sv.size()) {
        return unexpected(EditParseError{EditParseErrorKind::InvalidOperatorOperand, i + 1});
      }
      // A bare operator token also occurs when replaying a Visual selection.
    }

    // g-prefix commands: ge, gE, gJ
    if (c == 'g' && i + 1 < sv.size()) {
      char next = sv[i + 1];
      if (next == 'e' || next == 'E' || next == 'J') {
        result.push_back(ParsedEdit{sv.substr(i, 2), cnt});
        i += 2;
        continue;
      }
    }

    // Visual mode: v + motion(s) + operator (d or c)
    // Parse entire visual sequence as single token
    if (c == 'v') {
      size_t start = i;
      i++;  // Skip 'v'
      // Find the ending operator (d or c)
      while (i < sv.size() && sv[i] != 'd' && sv[i] != 'c') {
        i++;
      }
      if (i < sv.size()) {
        i++;  // Include the operator
      }
      result.push_back(ParsedEdit{sv.substr(start, i - start), cnt});
      continue;
    }

    // Single character (for insert mode typed characters, navigation, etc.)
    result.push_back(ParsedEdit{sv.substr(i, 1), cnt});
    i++;
  }

  return result;
}

} // namespace Edit
