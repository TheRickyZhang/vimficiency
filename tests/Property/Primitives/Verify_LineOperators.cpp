// Oracle property tests for operators that stay within one line (`D`, `d$`, `d0`, `d^`
// and their change forms) and for the commands that enter Insert mode.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

class VerifyLineOperators {
 public:
  void LineOperatorsMatchOracle(
      const vector<string>& input, int cursorIndex, const string& command, const string& typed) {
    const Lines lines(input);
    const bool inserts = !command.starts_with('d') && command != "D";
    OracleReplay::expectModelMatchesOracle(
        oracle_, lines, lines.cursorFromFlatIndexClamped(cursorIndex),
        command + (inserts ? typed + "<Esc>" : ""), "line operator primitive");
  }

 private:
  NeovimOracle oracle_{};
};

}  // namespace

FUZZ_TEST_F(VerifyLineOperators, LineOperatorsMatchOracle)
    .WithDomains(
        fuzztest::VectorOf(fuzztest::StringOf(fuzztest::ElementOf<char>({'a', 'b', ' ', '.'}))
                               .WithMaxSize(8)).WithMinSize(1).WithMaxSize(4),
        fuzztest::InRange(0, 40),
        fuzztest::ElementOf<string>({"D", "d$", "d0", "d^", "C", "c$", "c0", "c^",
                                     "s", "i", "a", "I", "A", "o", "O"}),
        fuzztest::ElementOf<string>({"", "x", " x ", "<CR>", "<CR>x", "x<BS>"}));
