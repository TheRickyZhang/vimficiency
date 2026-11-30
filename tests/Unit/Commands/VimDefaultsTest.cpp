#include <gtest/gtest.h>
#include "BuildConfig.h"

import std.compat;
import vf.tests.Utils.InterpreterModelReplay;
import vf.tests.Utils.NeovimOracle;

TEST(VimDefaultsTest, BuildSelectsJumpJoinAndIndentBehavior) {
  constexpr bool legacy = VIMF_LEGACY_VIM;
  NeovimOracle oracle;
  auto verify = [&](const Lines& lines, CursorPos start, const std::string& sequence,
                    const Lines& expectedLines, CursorPos expectedPos) {
    SCOPED_TRACE(sequence);
    const auto actual = oracle.simulate(lines, start.line, start.col, sequence);
    EXPECT_EQ(actual.lines, expectedLines);
    EXPECT_EQ(CursorPos(actual.row, actual.col), expectedPos);
    EXPECT_EQ(actual.mode, Mode::Normal);
    const auto model = applyUserSequence(lines, start, sequence);
    EXPECT_EQ(model.lines, actual.lines);
    EXPECT_EQ(model.cursor.pos(), Pos(actual.row, actual.col));
    EXPECT_EQ(model.mode, actual.mode);
  };

  const Lines jumps{"  alpha", "abcdef", "0123456789"};
  verify(jumps, {2, 7}, "ggj", jumps, {1, legacy ? 2 : 5});
  verify({"End.", "Next"}, {0, 0}, "J", {legacy ? "End.  Next" : "End. Next"}, {0, 4});
  verify({"  alpha"}, {0, 2}, "oX<Esc>", {"  alpha", legacy ? "X" : "  X"},
         {1, legacy ? 0 : 2});
}
