export module vf.VimCore.VimMotionUtils;

import std.compat;
export import vf.Types.Lines;
export import vf.Types.CharRange;

export {

namespace VimCore {

// =============================================================================
// CursorPos Helpers
// =============================================================================

// Clamp column to valid range for given line
int clampCol(const Lines& lines, int col, int lineIdx);

// Move column by dx, clamping to valid range
void moveCol(CursorPos& pos, const Lines& lines, int dx);

// Move line by dy, clamping to valid range and updating column
void moveLine(CursorPos& pos, const Lines& lines, int dy);

void moveVisualLine(CursorPos& pos, const Lines& lines, int dy);

// =============================================================================
// Word Motions
// =============================================================================

// Named word motion forwarders
void motionW(CursorPos& pos, const Lines& lines, bool big);
void motionB(CursorPos& pos, const Lines& lines, bool big);
void motionE(CursorPos& pos, const Lines& lines, bool big);
void motionGe(CursorPos& pos, const Lines& lines, bool big);

// =============================================================================
// Paragraph Motions
// =============================================================================

// A count that runs past the buffer fails and leaves the cursor in place.
bool motionParagraphPrev(CursorPos& pos, const Lines& lines, int count = 1);
bool motionParagraphNext(CursorPos& pos, const Lines& lines, int count = 1);

// Port of Neovim's startPS: an empty line, a form feed, or an nroff macro.
bool startsParagraph(const Lines& lines, int line);

// =============================================================================
// Sentence Motions
// =============================================================================

bool motionSentencePrev(CursorPos& pos, const Lines& lines, int count = 1);
bool motionSentenceNext(CursorPos& pos, const Lines& lines, int count = 1);

// Port of Neovim's findsent: leaves cursor at the raw motion target
// (potentially col == lines[line].size() to represent the NUL/past-EOL
// position). Returns true on success, false if findsent would FAIL (operator
// should not apply). Motions clamp the result; sentenceOperatorEndpoint and
// the sentence text object use it raw.
bool findSentenceForOperator(CursorPos& cursor, const Lines& lines, bool forward, int count);

// Count-aware operator-pending word motions. Mirror Vim's bck_word /
// bckend_word / fwd_word / end_word with a count; return `false` when the
// motion FAILs (Vim's `do_pending_operator` clearopbeep), `true` when it
// completes successfully even if the cursor stopped at a boundary mid-count.
bool fwdWordOperator(CursorPos& pos, const Lines& lines, bool big, int count);
bool endWord(CursorPos& pos, const Lines& lines, bool big, int count,
             bool stopAtCurrentWord, bool stopAtEmptyLine = false);
bool bckWordOperator(CursorPos& pos, const Lines& lines, bool big, int count);
bool bckEndWordOperator(CursorPos& pos, const Lines& lines, bool big, int count);

// Operator-pending word object. On failure Vim leaves the cursor
// at the failed scan, even though the operator itself does not run.
struct CurrentWordResult {
  CharRange range;
  CursorPos cursorOnFailure;
  int count = 0;
  bool inclusive = true;
};
CurrentWordResult currentWord(CursorPos cursor, const Lines& lines,
                             bool include, bool big, bool hasLinesAbove = false,
                             bool hasLinesBelow = false, int count = 1, int stopAtEndCol = -1);

// =============================================================================
// Character Find Motions (f/F/t/T)
// =============================================================================

// Returns the motion's byte endpoint (possibly inside a cluster for T), or -1 on failure.
// forward: true for f/t, false for F/T
// till: true for t/T (stop one short), false for f/F (land on target)
int findCharInLine(char target, std::string_view line, int startCol,
                   bool forward, bool till, int count, bool repeat);

template<bool Forward>
std::vector<std::tuple<char, int, int>> generateFMotions(int currCol, int targetCol, std::string_view line, int threshold);

} // namespace VimCore

}  // export
