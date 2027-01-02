// How a replacement goes from its last delete to typing. Each case makes some
// keys expensive, so only one way is cheapest whatever the real weights are.

#include <gtest/gtest.h>

import std.compat;
import vf.tests.Unit.TransformOptimizer.ManualTestHelpers;
import vf.VimCore.VimOptions;

using namespace std;

namespace {

struct LastDeleteCase {
  const char* name;
  Lines buffer;
  CursorPos begin, end;  // the edit, end exclusive
  CursorPos start;
  Lines after;
  vector<Key> expensive;
  string expected;
};

class LastDeleteTest : public TransformOptimizer_ManualTest {
protected:
  void expectBest(const LastDeleteCase& test) {
    Config custom = Config::uniform();
    for (Key key : test.expensive) custom.keyInfo[static_cast<size_t>(key)].base_cost = 50;
    TransformOptimizer optimizer{custom};
    const Lines region = test.buffer.getSpan(test.begin, test.end);
    const CursorPos local(test.start.line - test.begin.line,
                          test.start.line == test.begin.line ? test.start.col - test.begin.col : test.start.col);
    const auto result = optimizer.optimizeTransform(
        region, {"z"}, TransformBoundary(test.buffer, test.begin, test.end), params);
    const Result* best = result.resultAt(local.line, local.col);
    ASSERT_NE(best, nullptr) << test.name;
    EXPECT_EQ(best->getSequence().str(), test.expected) << test.name;
    EXPECT_TRUE(OracleReplay::matches(*oracle, test.buffer, test.start, best->getSequence().str(),
                                      test.after, nullopt, Mode::Normal, test.name));
  }
};

const vector<Key> NOT_BY_CHAR = {Key::Key_X, Key::Key_S, Key::Key_W, Key::Key_E, Key::Key_B, Key::Key_0};

vector<Key> also(vector<Key> keys, initializer_list<Key> more) {
  keys.insert(keys.end(), more);
  return keys;
}

}  // namespace

// The line `cc` leaves is the edit's last one, whatever surrounds the edit.
TEST_F(LastDeleteTest, WholeLineChangeReachesTheLastLineOfTheEdit) {
  const auto keys = also(NOT_BY_CHAR, {Key::Key_Shift});
  expectBest({"only line", {"bb bb"}, {0, 0}, {0, 5}, {0, 2}, {"z"}, keys, "ccz<Esc>"});
  expectBest({"first line", {"bb bb", "cc"}, {0, 0}, {0, 5}, {0, 2}, {"z", "cc"}, keys, "ccz<Esc>"});
  expectBest({"middle line", {"aa", "bb bb", "cc"}, {1, 0}, {1, 5}, {1, 2}, {"aa", "z", "cc"}, keys, "ccz<Esc>"});
  expectBest({"last line", {"aa", "bb bb"}, {1, 0}, {1, 5}, {1, 2}, {"aa", "z"}, keys, "ccz<Esc>"});
  expectBest({"two lines", {"aa", "bb bb", "dd dd", "cc"}, {1, 0}, {2, 5}, {1, 2}, {"aa", "z", "cc"}, keys, "cjz<Esc>"});
}

TEST_F(LastDeleteTest, JoiningTheLineAbove) {
  const LastDeleteCase test{"", {"aa", "bb bb"}, {0, 2}, {1, 5}, {1, 2}, {"aaz"}, {}, ""};
  LastDeleteCase change = test;
  change.expensive = also(NOT_BY_CHAR, {Key::Key_Shift});
  change.expected = "cc<BS>z<Esc>";
  expectBest(change);
  LastDeleteCase append = test;
  append.expensive = also(NOT_BY_CHAR, {Key::Key_Backspace, Key::Key_Delete, Key::Key_K, Key::Key_J});
  append.expected = "ddAz<Esc>";
  expectBest(append);
}

TEST_F(LastDeleteTest, JoiningTheLineBelow) {
  const LastDeleteCase test{"", {"aa", "bb bb", "cc"}, {1, 0}, {2, 0}, {1, 2}, {"aa", "zcc"}, {}, ""};
  LastDeleteCase change = test;
  change.expensive = also(NOT_BY_CHAR, {Key::Key_Shift, Key::Key_I});
  change.expected = "cc<Del>z<Esc>";
  expectBest(change);
  LastDeleteCase insert = test;
  insert.expensive = also(NOT_BY_CHAR, {Key::Key_Backspace, Key::Key_Delete, Key::Key_K, Key::Key_J});
  insert.expected = VimOptions::startOfLine() ? "ddiz<Esc>" : "ddIz<Esc>";
  expectBest(insert);
}

TEST_F(LastDeleteTest, DroppingTheIndent) {
  vector<Key> keys = also(NOT_BY_CHAR, {Key::Key_C, Key::Key_Ctrl, Key::Key_Backspace});
  expectBest({"line below", {"aa", "  bb", "cc"}, {1, 0}, {1, 4}, {1, 2}, {"aa", "z", "cc"}, keys, "ddOz<Esc>"});
  expectBest({"last line", {"aa", "  bb"}, {1, 0}, {1, 4}, {1, 2}, {"aa", "z"}, keys, "ddoz<Esc>"});
}

// An empty line the delete does not cover is still there after `O`.
TEST_F(LastDeleteTest, OpensALineOnlyOnceEveryLineIsGone) {
  const Lines buffer = {"aa", "", "  bb", "cc"};
  Config custom = Config::uniform();
  for (Key key : {Key::Key_C, Key::Key_Backspace, Key::Key_X, Key::Key_S})
    custom.keyInfo[static_cast<size_t>(key)].base_cost = 50;
  TransformOptimizer optimizer{custom};
  const Lines region = buffer.getSpan({1, 0}, {2, 4});
  const auto result = optimizer.optimizeTransform(
      region, {"z"}, TransformBoundary(buffer, {1, 0}, {2, 4}), params);
  forEachValidResult(result.getResults(), region, [&](CursorPos pos, const auto& seq) {
    EXPECT_TRUE(OracleReplay::matches(*oracle, buffer, {pos.line + 1, pos.col}, seq.str(),
                                      {"aa", "z", "cc"}, nullopt, Mode::Normal, seq.str()));
  });
}

TEST_F(LastDeleteTest, WordAndItsSpace) {
  const LastDeleteCase test{"", {"aa bb"}, {0, 0}, {0, 3}, {0, 0}, {"zbb"}, {}, ""};
  LastDeleteCase insert = test;
  insert.expensive = {Key::Key_C, Key::Key_S, Key::Key_Delete, Key::Key_X, Key::Key_L};
  insert.expected = "dwiz<Esc>";
  expectBest(insert);
  LastDeleteCase change = test;
  change.expensive = {Key::Key_A, Key::Key_I, Key::Key_S, Key::Key_D, Key::Key_X, Key::Key_L};
  change.expected = "cw<Del>z<Esc>";
  expectBest(change);
}

// `dw` on the last word of a line backs the cursor up, so `i` would type too early.
TEST_F(LastDeleteTest, WordAtTheEndOfTheLine) {
  expectBest({"", {"a bb", "", "c"}, {0, 2}, {2, 0}, {0, 2}, {"a zc"},
              {Key::Key_C, Key::Key_S, Key::Key_X, Key::Key_E, Key::Key_R, Key::Key_G, Key::Key_Shift},
              "dwa<Del><Del>z<Esc>"});
}
