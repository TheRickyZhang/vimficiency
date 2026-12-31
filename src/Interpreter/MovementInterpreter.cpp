module;
#include <cassert>
#include <cstdio>

module vf.Interpreter.MovementInterpreter;

import std.compat;
import vf.Types.NavContext;
import vf.VimCore.VimCore;
import vf.VimCore.VimMotionUtils;
import vf.VimCore.VimOptions;
import vf.VimCore.Upstream.ScreenMotion;
import vf.VimCore.Upstream.VimChar;
import vf.Interpreter.ParserChar;
import vf.Interpreter.CommandParser;
import vf.Types.KeyNotation;

using namespace std;

namespace {

struct CharFindState {
  bool valid = false;
  char target = '\0';
  bool forward = true;
  bool till = false;
};

}  // namespace

std::ostream& operator<<(std::ostream& os, const ParsedMovement& motion) {
  if(motion.hasCount()) {
    os << motion.effectiveCount();
  }
  os << motion.motion;
  return os;
}

std::string formatMovementParseError(const MovementParseError& error) {
  switch (error.kind) {
  case MovementParseErrorKind::UnknownMotion:
    return "unknown motion at offset " + std::to_string(error.offset);
  case MovementParseErrorKind::MalformedSpecialKey:
    return "malformed special key at offset " + std::to_string(error.offset);
  }
  assert(false && "Unhandled MovementParseErrorKind");
  return "unknown parse error";
}
// Does string motion parsing. See SequenceToKeys for the physical key parsing.
// IMPORTANT: Returned ParsedMovements contain string_views into seq - caller must ensure seq outlives usage.

  // TODO: Once the motions we support are stable, and if it makes sense in how we implement vim's object model, consider representing motions as an enum instead of string. Then it would be no return, as harder to read/debug, but more efficient.
std::expected<std::vector<ParsedMovement>, MovementParseError> parseMovements(std::string_view sv) {
  std::vector<ParsedMovement> result;
  size_t i = 0;
  while (i < sv.size()) {
    const int count = parseCount(sv, i);
    if (i == sv.size()) break;
    const auto motion = readMotion(sv.substr(i), false);
    if (motion.empty()) {
      return std::unexpected(MovementParseError{
          sv[i] == '<' ? MovementParseErrorKind::MalformedSpecialKey : MovementParseErrorKind::UnknownMotion,
          i});
    }
    result.emplace_back(motion, count);
    i += motion.size();
  }
  return result;
}

/*
 * Maintain this list of currently defined motions:
 * Alphabet:
 * bB, eE, fF, h j k l, wW,
 *
 * g-prefix:
 * ge, gE, gg, gj, gk
 *
 * Special:
 * G
 *
 * Top row symbol:
 * $, ^,
 *
 * Other Symbol:
 * {}, (), ;,
 */
// Directly modifies the position and mode passed in. 
// We may think of passing in BufferNavIndex to improve simulating certain count motions.
// However, I am not sure if it is worth it, as count > 1 is called only in simulateMotion(). It is helpful to compare vs repeated applications as well.
static void applyParsedMovementWithState(CursorPos& pos,
                       const ParsedMovement& parsedMotion,
                       const Lines& lines,
                       const NavContext& navContext,
                       const VimCore::ScreenLines& screen, CharFindState& charFind) {
  int n = lines.lastLine() + 1;
  std::string_view motion = parsedMotion.motion;
  bool hasCount = parsedMotion.hasCount();
  int count = parsedMotion.effectiveCount();
  const Pos origin = pos;
  auto landAtDesiredColumn = [&] {
    pos.col = screen.supported() ? screen.byteColAtDisplayCol(pos.line, pos.targetCol)
                                 : VimCore::clampCol(lines, pos.targetCol, pos.line);
  };
  // Fundamental movements
  if (motion == "h") {
    VimCore::moveCol(pos, lines, -count);
  } else if (motion == "l") {
    VimCore::moveCol(pos, lines, count);
  } else if (motion == "j" || motion == "k") {
    const int delta = motion == "j" ? std::min(count, n - 1 - pos.line) : -std::min(count, pos.line);
    if (delta != 0) {
      pos.line += delta;
      landAtDesiredColumn();
    }
    return;
  } else if (motion == "gj" || motion == "gk") {
    const auto landing = screen.motion(pos, pos.targetCol, motion == "gj" ? count : -count);
    if (!landing) throw std::invalid_argument("screen-line motion requires a supported window layout");
    pos = CursorPos(landing->pos.line, landing->pos.col, landing->desiredDisplayCol);
    return;
  } else if (motion == "0") {
    pos.setCol(0);
  } else if (motion == "$") {
    if(hasCount) {
      int targetLine = pos.line + count - 1;
      if (targetLine >= n) {
        if (pos.line == n - 1) {
          pos.targetCol = TARGETCOL_EOL;
          return;
        }
        pos.line = n - 1;
      } else {
        pos.line = targetLine;
      }
    }
    // Set col to end of line, but targetCol to TARGETCOL_EOL so subsequent
    // vertical movements keep cursor at end of each line (Vim's curswant behavior)
    pos.col = lines[pos.line].lastCol();
    pos.targetCol = TARGETCOL_EOL;
  } else if (motion == "^") {
    pos.setCol(VimCore::firstNonBlankCursorCol(lines[pos.line]));
  } else if (motion == "gg") {
    // Special: set line. Counted gg is 1-based and clamps at EOF.
    pos.line = hasCount ? min(count - 1, n - 1) : 0;
    if constexpr (VimOptions::startOfLine()) {
      pos.setCol(VimCore::firstNonBlankCursorCol(lines[pos.line]));
    } else {
      landAtDesiredColumn();
      return;
    }
  } else if (motion == "G") {
    // Special: set line. Because it's 1 based, subtract 1
    pos.line = hasCount ? min(count-1, n-1) : n-1;
    if constexpr (VimOptions::startOfLine()) {
      pos.setCol(VimCore::firstNonBlankCursorCol(lines[pos.line]));
    } else {
      landAtDesiredColumn();
      return;
    }
  }
  // Words
  // Note: motionW/motionE may return "past end" positions for delete operations.
  // For cursor movement, clamp to valid bounds.
  // TODO: Able to process faster with indices? Or at least modify underlying VimCore calls to be more efficient with multiple invocations.
  else if (motion == "w") {
    for(int i = 0; i < count; i++) VimCore::motionW(pos, lines, false);
    pos.setCol(VimCore::clampCol(lines, pos.col, pos.line));
  } else if (motion == "b") {
    for(int i = 0; i < count; i++) VimCore::motionB(pos, lines, false);
  } else if (motion == "e") {
    for(int i = 0; i < count; i++) VimCore::motionE(pos, lines, false);
    pos.setCol(VimCore::clampCol(lines, pos.col, pos.line));
  } else if (motion == "W") {
    for(int i = 0; i < count; i++) VimCore::motionW(pos, lines, true);
    pos.setCol(VimCore::clampCol(lines, pos.col, pos.line));
  } else if (motion == "B") {
    for(int i = 0; i < count; i++) VimCore::motionB(pos, lines, true);
  } else if (motion == "E") {
    for(int i = 0; i < count; i++) VimCore::motionE(pos, lines, true);
    pos.setCol(VimCore::clampCol(lines, pos.col, pos.line));
  } else if (motion == "ge") {
    for(int i = 0; i < count; i++) VimCore::motionGe(pos, lines, false);
  } else if (motion == "gE") {
    for(int i = 0; i < count; i++) VimCore::motionGe(pos, lines, true);
  }
  // Text object jumps
  else if (motion == "{") {
    for(int i = 0; i < count; i++) VimCore::motionParagraphPrev(pos, lines);
  } else if (motion == "}") {
    for(int i = 0; i < count; i++) VimCore::motionParagraphNext(pos, lines);
  } else if (motion == "(") {
    for(int i = 0; i < count; i++) VimCore::motionSentencePrev(pos, lines);
  } else if (motion == ")") {
    for(int i = 0; i < count; i++) VimCore::motionSentenceNext(pos, lines);
  }
  else if ((motion.size() >= 2 && isFindCommand(motion.front())) || motion == ";" || motion == ",") {
    const bool repeat = motion == ";" || motion == ",";
    if (!repeat) {
      const char cmd = motion.front();
      const auto target = parseDisplayChar(motion.substr(1));
      if (!target) return;
      charFind = CharFindState{
          .valid = true,
          .target = *target,
          .forward = cmd == 'f' || cmd == 't',
          .till = cmd == 't' || cmd == 'T',
      };
    }
    if (!charFind.valid) return;
    const bool forward = motion == "," ? !charFind.forward : charFind.forward;
    const string& line = lines[pos.line];
    const int newCol = VimCore::findCharInLine(
        charFind.target, line, pos.col, forward, charFind.till, count, repeat);
    if (newCol >= 0) {
      pos.setCol(VimChar::head(line, newCol));
    }
  }
  // Jumps (rely on navContext)
  // Note: In Vim, count for <C-d>/<C-u> SETS the scroll amount, not repeats
  else if (motion == "<C-d>") {
    int amount = hasCount ? count : navContext.scrollAmount;
    pos.line += min(amount, n - 1 - pos.line);
    if constexpr (VimOptions::startOfLine()) {
      pos.setCol(VimCore::firstNonBlankCursorCol(lines[pos.line]));
    } else {
      landAtDesiredColumn();
      return;
    }
  }
  else if (motion == "<C-u>") {
    int amount = hasCount ? count : navContext.scrollAmount;
    pos.line = max(pos.line - amount, 0);
    if constexpr (VimOptions::startOfLine()) {
      pos.setCol(VimCore::firstNonBlankCursorCol(lines[pos.line]));
    } else {
      landAtDesiredColumn();
      return;
    }
  }
  // Full-page scrolling also depends on the viewport. Search excludes these
  // approximations and suppresses half-page scrolling on known wrapped rows.
  else if (motion == "<C-f>") {
    for(int i = 0; i < count; i++) {
      int jump = max(0, navContext.windowHeight - 2);
      pos.line = min(pos.line + jump, n - 1);
    }
    if constexpr (VimOptions::startOfLine()) {
      pos.setCol(VimCore::firstNonBlankCursorCol(lines[pos.line]));
    } else {
      landAtDesiredColumn();
      return;
    }
  }
  else if (motion == "<C-b>") {
    for(int i = 0; i < count; i++) {
      int jump = max(0, navContext.windowHeight - 2);
      pos.line = max(pos.line - jump, 0);
    }
    if constexpr (VimOptions::startOfLine()) {
      pos.setCol(VimCore::firstNonBlankCursorCol(lines[pos.line]));
    } else {
      landAtDesiredColumn();
      return;
    }
  }
  else {
    assert(false && "Unsupported motion");
  }
  if (screen.supported() && motion != "$" && (pos.pos() != origin || motion == "0" || motion == "^")) {
    pos.targetCol = screen.cursorDisplayCol(pos);
  }
}

void applyParsedMovement(CursorPos& pos,
                         const ParsedMovement& parsedMotion,
                         const Lines& lines,
                         const NavContext& navContext) {
  const VimCore::ScreenLines screen(lines, navContext.screen);
  CharFindState charFind;
  applyParsedMovementWithState(pos, parsedMotion, lines, navContext, screen, charFind);
}

void applySingleMovement(CursorPos& pos, string_view motion, const Lines& lines, const NavContext& navContext) {
  applyParsedMovement(pos, ParsedMovement(motion), lines, navContext);
}

// Return the result if we were to simulate movementSeq at current state
// Important that pos is passed by copy! We wouldn't want to change any state.
CursorPos simulateMovements(CursorPos pos, std::string_view movementSeq, const Lines& lines,
                         const NavContext& navContext) {
  assert(!lines.empty() && "Lines can't be empty");
  // Test-only helper: inputs are hand-authored valid motion strings, so
  // `.value()` is the right precondition check. In debug it's an assert;
  // in release it throws `std::bad_expected_access` rather than UB on a
  // bare `*motions` dereference.
  auto motions = parseMovements(movementSeq).value();
  const VimCore::ScreenLines screen(lines, navContext.screen);
  CharFindState charFind;
  for (const auto& motion : motions) {
    applyParsedMovementWithState(pos, motion, lines, navContext, screen, charFind);
  }
  return pos;
}
