export module vf.tests.Utils.InterpreterModelReplay;

import std.compat;
export import vf.Types.CursorPos;
export import vf.Types.Lines;
export import vf.Types.Mode;
export import vf.VimCore.VimOptions;

export {

struct InterpreterReplayResult {
  Lines lines;
  CursorPos cursor;
  Mode mode;
};

InterpreterReplayResult applyUserSequence(
    Lines lines, CursorPos cursor, std::string_view sequence, const IndentOptions& options = {});

InterpreterReplayResult applyUserActions(
    Lines lines, CursorPos cursor, std::span<const std::string> actions, const IndentOptions& options = {});

}  // export
