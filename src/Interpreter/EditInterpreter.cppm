export module vf.Interpreter.EditInterpreter;

import std.compat;
export import vf.Interpreter.CommandParser;
export import vf.Types.NavContext;
export import vf.VimCore.VimOptions;
export import vf.Types.Mode;
export import vf.Types.CursorPos;
export import vf.Types.CharRange;
export import vf.Types.Lines;

export {

// Parsed edit (operator + motion/text-object, or single-key command)
class ParsedEdit {
  // 0 -> no count, OK since it is impossible for 0 to be a count.
  // important to distinguish since 1{action} sometimes != action!
  int count;
  std::size_t operandOffset = 1;

public:
  std::string_view edit;  // Source spelling after the outer count.

  inline ParsedEdit(std::string_view e, int c = 0) : count(c), edit(e) {}

  inline ParsedEdit(std::string_view spelling, ParsedOperator op)
      : count(op.count), operandOffset(op.operandOffset),
        edit(spelling.substr(spelling.size() - op.length)) {}

  inline std::string_view base(std::string& storage) const {
    if (operandOffset == 1) return edit;
    storage = edit.front();
    storage += edit.substr(operandOffset);
    return storage;
  }

  inline bool hasCount() const { return count != 0; }
  inline int effectiveCount() const { return count ? count : 1; }
  inline int rawCount() const { return count; }
};

// Dot-repeat state. `base` is the command stripped of its count prefix
// (e.g. "de"); `count` is the count prefix (0 == uncounted). Empty `base`
// means "nothing to repeat" — `.` no-ops in that case. Owns its storage so a
// `ParsedEdit` view built via `asEdit()` is valid as long as the DotRepeat is.
struct DotRepeat {
  std::string base;
  int count = 0;

  inline bool empty() const { return base.empty(); }
  inline ParsedEdit asEdit() const { return ParsedEdit{base, count}; }
};

// The part of Neovim's `Ins` that decides what later Insert keys do. Thread one
// through the edits of a sequence; an edit applied without one starts fresh.
struct InsertState {
  bool didAutoindent = false;    // did_ai: indent nobody typed, stripped if left alone
  Pos start;                     // start
  Pos startOrig;                 // start_orig: <C-w> and <C-u> stop here first
  bool updateStartOrig = true;   // update_start_orig
  bool moved = false;            // moved
  bool needUndo = true;          // need_undo
};

// Edit operations that modify the buffer.
// All functions modify lines and pos in place.
namespace Edit {

// Apply a single parsed edit. If lastEdit is non-null, '.' repeats the
// last buffer-modifying command stored there, and buffer-modifying commands
// update it. Callers that don't need dot repeat can omit the parameter.
// hasLinesBelow: when true, linewise deletions (dd, dj, dk) that remove the
// last lines leave pos.line past end instead of clamping. This models the
// edit-region context where the real buffer has lines below.
// leftColOffset/rightColOffset + hasLinesAbove/hasLinesBelow can be provided to
// make word text objects boundary-aware (used by TransformOptimizer replay).
void applyEdit(Lines& lines, CursorPos& pos, Mode& mode, const ParsedEdit& edit,
               DotRepeat* lastEdit = nullptr, bool hasLinesBelow = false,
               int leftColOffset = 0, int rightColOffset = 0,
               bool hasLinesAbove = false,
               InsertState* insertState = nullptr, const IndentOptions& options = {});

// Literal text typed in Insert mode.
void typeText(Lines& lines, CursorPos& pos, InsertState& insert, std::string_view text);

enum class EditParseErrorKind {
  MalformedSpecialKey,
  InvalidOperatorOperand,
};

struct EditParseError {
  EditParseErrorKind kind;
  size_t offset;
};

std::string formatEditParseError(const EditParseError& error);

// Parse an edit sequence string into individual ParsedEdit tokens.
// Handles operators (d, c) + motions/text objects, special keys (<Esc>, <CR>, etc.),
// and counts.
// IMPORTANT: Returned ParsedEdits contain string_views into seq - caller must ensure seq outlives usage.
std::expected<std::vector<ParsedEdit>, EditParseError> parseEdits(std::string_view seq);

} // namespace Edit

}  // export
