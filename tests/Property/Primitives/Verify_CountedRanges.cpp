// Oracle property test for counts on the motions and objects that can run out of buffer,
// where Neovim cancels the command instead of stopping at the edge.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

class VerifyCountedRanges {
 public:
  void CountedRangesMatchOracle(const vector<string>& input, int cursorIndex, int count,
                                const string& op, const string& range) {
    const Lines lines(input);
    OracleReplay::expectModelMatchesOracle(
        oracle_, lines, lines.cursorFromFlatIndexClamped(cursorIndex),
        op + to_string(count) + range + (op == "c" ? "x<Esc>" : ""), "counted range primitive");
  }

  void CountedMotionsMatchOracle(const vector<string>& input, int cursorIndex, int count,
                                 const string& motion) {
    const Lines lines(input);
    OracleReplay::expectModelMatchesOracle(
        oracle_, lines, lines.cursorFromFlatIndexClamped(cursorIndex),
        to_string(count) + motion, "counted motion primitive");
  }

 private:
  NeovimOracle oracle_{};
};

auto BufferDomain() {
  return fuzztest::VectorOf(fuzztest::StringOf(fuzztest::ElementOf<char>(
                                {'a', 'b', ' ', '.', '(', ')', '{', '}', '"'}))
                                .WithMaxSize(8)).WithMinSize(1).WithMaxSize(7);
}

}  // namespace

FUZZ_TEST_F(VerifyCountedRanges, CountedRangesMatchOracle)
    .WithDomains(
        BufferDomain(), fuzztest::InRange(0, 60), fuzztest::InRange(1, 4),
        fuzztest::ElementOf<string>({"d", "c"}),
        fuzztest::ElementOf<string>({
            "w", "W", "b", "B", "$", "}", "{", ")", "(", "iw", "aw", "iW", "aW", "is", "as",
            "ip", "ap", "i\"", "a\"", "i(", "a(", "i{", "a{"}));

FUZZ_TEST_F(VerifyCountedRanges, CountedMotionsMatchOracle)
    .WithDomains(
        BufferDomain(), fuzztest::InRange(0, 60), fuzztest::InRange(1, 4),
        fuzztest::ElementOf<string>({"}", "{", ")", "("}));
