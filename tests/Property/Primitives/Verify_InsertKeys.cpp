// Oracle property test for the keys that delete or move inside Insert mode, in any
// order: where the insert began and whether the indent is pending carry between keys.

#include <fuzztest/fuzztest.h>
#include <gtest/gtest.h>

import std.compat;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

namespace {

class VerifyInsertKeys {
 public:
  void InsertKeysMatchOracle(const vector<string>& input, int cursorIndex,
                             const string& entry, const vector<string>& keys) {
    const Lines lines(input);
    string sequence = entry;
    for (const string& key : keys) sequence += key;
    OracleReplay::expectModelMatchesOracle(
        oracle_, lines, lines.cursorFromFlatIndexClamped(cursorIndex),
        sequence + "<Esc>", "insert key primitive");
  }

 private:
  NeovimOracle oracle_{};
};

}  // namespace

FUZZ_TEST_F(VerifyInsertKeys, InsertKeysMatchOracle)
    .WithDomains(
        fuzztest::VectorOf(fuzztest::StringOf(fuzztest::ElementOf<char>({'a', 'b', ' ', '.'}))
                               .WithMaxSize(8)).WithMinSize(1).WithMaxSize(4),
        fuzztest::InRange(0, 40),
        fuzztest::ElementOf<string>({"i", "a", "I", "A", "o", "O", "s", "C", "cc", "cw"}),
        fuzztest::VectorOf(fuzztest::ElementOf<string>(
            {"b", ".", " ", "<CR>", "<BS>", "<C-w>", "<C-u>", "<Del>",
             "<Left>", "<Right>", "<Up>", "<Down>"})).WithMaxSize(6));
