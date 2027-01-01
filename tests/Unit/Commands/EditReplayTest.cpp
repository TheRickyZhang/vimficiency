#include <gtest/gtest.h>

import std.compat;
import vf.Interpreter.EditInterpreter;
import vf.Interpreter.SequenceParser;
import vf.tests.Utils.InterpreterModelReplay;
import vf.tests.Utils.OracleReplay;

using namespace std;

TEST(NeovimOracleTest, CharFindStateIsLocalToEachReplay) {
  NeovimOracle oracle;
  const Lines lines{"ababab"};
  EXPECT_EQ(oracle.simulateTokens(lines, 0, 0, {"fb", ";"}).col, 3);
  EXPECT_EQ(oracle.simulateTokens(lines, 0, 0, {";"}).col, 0);
}

TEST(NeovimOracleTest, NamedReplacementKeysReachNeovim) {
  NeovimOracle oracle;
  const Lines lines{"abcde"};
  EXPECT_EQ(oracle.simulate(lines, 0, 1, "2r<Bar>").lines, Lines{"a||de"});
  EXPECT_EQ(oracle.simulate(lines, 0, 1, "2r<Bslash>").lines, Lines{"a\\\\de"});
  EXPECT_EQ(oracle.simulate(lines, 0, 1, "2r<NL>").lines, (Lines{"a", "de"}));
}

TEST(EditReplayTest, WordObjectsMultiplyOperatorAndObjectCounts) {
  const auto edits = Edit::parseEdits("2dawd2aw2d2awx");
  ASSERT_TRUE(edits);
  ASSERT_EQ(edits->size(), 4u);
  for (int i = 0; i < 3; ++i) {
    string storage;
    EXPECT_EQ((*edits)[i].base(storage), "daw");
    EXPECT_EQ((*edits)[i].rawCount(), i == 2 ? 4 : 2);
  }
  EXPECT_EQ(edits->back().edit, "x");

  NeovimOracle oracle;
  const Lines lines{"keep alpha-beta gamma delta after"};
  for (string_view seq : {"2daw", "d2aw", "2d2aw", "2ciwX<Esc>", "c2aWX<Esc>", "2c2iWX<Esc>"}) {
    OracleReplay::expectModelMatchesOracle(oracle, lines, {0, 7}, seq);
  }
}

TEST(EditReplayTest, FindOperatorsConsumeTheTargetAndKeepTheFollowingCommand) {
  const auto edits = Edit::parseEdits("2dfxdt<Space>cFxcT<x");
  ASSERT_TRUE(edits);
  ASSERT_EQ(edits->size(), 5u);
  EXPECT_EQ((*edits)[0].rawCount(), 2);
  EXPECT_EQ((*edits)[0].edit, "dfx");
  EXPECT_EQ((*edits)[1].edit, "dt<Space>");
  EXPECT_EQ((*edits)[2].edit, "cFx");
  EXPECT_EQ((*edits)[3].edit, "cT<");
  EXPECT_EQ((*edits)[4].edit, "x");

  NeovimOracle oracle;
  for (const string_view sequence : {"dfx", "2dfx", "dtxl", "$dFx", "$dTx", "df<Space>", "dfz"}) {
    OracleReplay::expectModelMatchesOracle(oracle, {"abxcxd ef"}, {0, 0}, sequence);
  }
}

TEST(EditReplayTest, OperatorCountsPreserveSpellingAndFollowingKeys) {
  struct Case {
    string spelling, base;
    int count;
  };
  for (const Case& test : vector<Case>{
           {"2dTb", "dTb", 2}, {"d2Tb", "dTb", 2}, {"2d3Tb", "dTb", 6},
           {"d0", "d0", 0}, {"d2T3", "dT3", 2}, {"d2f;", "df;", 2},
           {"d2f<LT>", "df<LT>", 2}, {"d2d", "dd", 2}, {"d2ge", "dge", 2},
           {"d3i(", "di(", 3}, {"1d1w", "dw", 1},
           {"9999999999999d9999999999999w", "dw", numeric_limits<int>::max()}}) {
    SCOPED_TRACE(test.spelling);
    const string keys = test.spelling + "x";
    const auto tokens = parseSequence(keys);
    ASSERT_TRUE(tokens);
    ASSERT_EQ(tokens->size(), 2u);
    EXPECT_EQ(tokens->front().token, test.spelling);
    ASSERT_TRUE(tokens->front().parsedOperator);
    const ParsedEdit tagged(tokens->front().token, *tokens->front().parsedOperator);
    const auto edits = Edit::parseEdits(keys);
    ASSERT_TRUE(edits);
    ASSERT_EQ(edits->size(), 2u);
    for (const auto& edit : {tagged, edits->front()}) {
      string storage;
      EXPECT_EQ(edit.base(storage), test.base);
      EXPECT_EQ(edit.rawCount(), test.count);
    }
    EXPECT_EQ(edits->back().edit, "x");
  }
  for (string_view keys : {"d2", "2d3T", "c2i", "d2g", "c2fé", "d2f<F12>"}) {
    EXPECT_FALSE(parseSequence(keys)) << keys;
    EXPECT_FALSE(Edit::parseEdits(keys)) << keys;
  }
  NeovimOracle oracle;
  OracleReplay::expectModelMatchesOracle(oracle, {"a b c d e f"}, {0, 0}, "d2w.");
  OracleReplay::expectModelMatchesOracle(oracle, {"a b c d e f"}, {0, 0}, "c2w7<Esc>w.");
}

TEST(EditReplayTest, CountedLineEditsAtTheEndOfTheBuffer) {
  NeovimOracle oracle;
  const Lines lines{"one", "two", "three"};
  for (string_view keys : {"2d3d", "2c3cX<Esc>", "d6$", "c6$X<Esc>", "6SX<Esc>", "6D", "6CX<Esc>"}) {
    for (int row : {1, 2}) {
      OracleReplay::expectModelMatchesOracle(oracle, lines, {row, 1}, keys);
    }
  }
  OracleReplay::expectModelMatchesOracle(oracle, {""}, {0, 0}, "c$X<Esc>");
}

TEST(EditReplayTest, LinewiseChangesKeepTheirIndentOnlyOnceTyped) {
  struct Case {
    Lines lines;
    CursorPos cursor;
    vector<string> changes;
  };
  NeovimOracle oracle;
  for (const Case& test : vector<Case>{
           {{" ", "", "", ""}, {0, 0}, {"cc", "2cc", "S", "cj", "2ciW", "2ciw", "c}", "cip"}},
           {{"  a", "", "", ""}, {0, 2}, {"cc", "cj", "2ciW", "c}"}},
           {{"x", "  a b", "", "c"}, {3, 0}, {"cb", "2cb", "3cb", "4cb", "c{"}},
           {{"  a", "\tb", "", "c"}, {1, 0}, {"cc", "ck", "cip", "cap", "c{"}},
           {{"f(", "  a", "  b", ")"}, {1, 2}, {"cib", "cab", "cis"}}}) {
    for (const string& change : test.changes) {
      for (const string_view typed : {"<Esc>", "x<Esc>", "<CR><Esc>", "<CR>x<Esc>"}) {
        OracleReplay::expectModelMatchesOracle(
            oracle, test.lines, test.cursor, change + string(typed));
      }
    }
  }
}

TEST(EditReplayTest, CountsThatRunPastTheBufferCancelTheCommand) {
  NeovimOracle oracle;
  OracleReplay::expectModelMatchesOracle(oracle, {""}, {0, 0}, "3cipx<Esc>");
  OracleReplay::expectModelMatchesOracle(oracle, {"."}, {0, 0}, "3d}");
  OracleReplay::expectModelMatchesOracle(oracle, {".a", ""}, {0, 0}, "2dw");
  OracleReplay::expectModelMatchesOracle(oracle, {"ab", "  ", "c"}, {0, 1}, "2D");
  OracleReplay::expectModelMatchesOracle(oracle, {"(a (b) c)"}, {0, 4}, "3di(");
}

TEST(EditReplayTest, SentenceObjectsAtTheEndOfTheLine) {
  NeovimOracle oracle;
  OracleReplay::expectModelMatchesOracle(oracle, {"a!"}, {0, 1}, "dis");
  OracleReplay::expectModelMatchesOracle(oracle, {" ?"}, {0, 1}, "dis");
}

TEST(EditReplayTest, InsertDeletesStopWhereTheInsertBegan) {
  NeovimOracle oracle;
  for (const string_view sequence : {
      "Ab<C-w><Esc>", "Ab<C-w><C-w><Esc>", "A b<C-u><C-u><Esc>", "A<Left><C-w>x<C-w><Esc>",
      "cc<BS>x<C-w><Esc>", "o<Up><Esc>", "A<Del><Esc>", "i<Up><BS><Esc>"}) {
    OracleReplay::expectModelMatchesOracle(oracle, {"  ab"}, {0, 2}, sequence);
    OracleReplay::expectModelMatchesOracle(oracle, {"ab", "  cd"}, {1, 2}, sequence);
  }
}

TEST(EditReplayTest, FindOperatorsRespectComposingCharacters) {
  NeovimOracle oracle;
  const Lines lines{"aéb\u0301a"};
  for (string_view seq : {"dTb", "cTbZ<Esc>"}) {
    OracleReplay::expectModelMatchesOracle(oracle, lines, {0, 6}, seq);
  }
  for (string_view seq : {"dfb", "dtb"}) {
    OracleReplay::expectModelMatchesOracle(oracle, lines, {0, 0}, seq);
  }
}

TEST(EditReplayTest, DotReplaysTheCompletedInsert) {
  NeovimOracle oracle;
  for (const string_view sequence : {
      "iXY<Esc>l.", "aZ<Esc>l.", "3iX<Esc>l.", "iX<Esc>l3.l.",
      "cfxZ<Esc>l.", "sZ<Esc>l.", "xli<Esc>l.", "iAB<BS><Esc>l.",
      "iA<CR>B<Esc>l.", "2oX<Esc>.", "2OX<Esc>.", "iX<Esc>lx."}) {
    OracleReplay::expectModelMatchesOracle(oracle, {"abxcxd ef"}, {0, 0}, sequence);
  }
}

TEST(EditReplayTest, FailedChangeFlushesOnlyTheCurrentInputBatch) {
  NeovimOracle oracle;
  const Lines lines{"abc"};
  OracleReplay::expectModelMatchesOracle(oracle, lines, {0, 0}, "4cawX<Esc>");
  const vector<vector<string>> cases{
      {"4caw", "X<Esc>"}, {"4caw", "ix<Esc>"}, {"iQ<Esc>", "4cawX<Esc>", "."}};
  for (const auto& actions : cases) {
    SCOPED_TRACE(::testing::PrintToString(actions));
    const auto model = applyUserActions(lines, {0, 0}, actions);
    const auto actual = oracle.simulateTokens(lines, 0, 0, actions);
    EXPECT_EQ(model.lines, actual.lines);
    EXPECT_EQ(model.cursor.line, actual.row);
    EXPECT_EQ(model.cursor.col, actual.col);
    EXPECT_EQ(model.mode, actual.mode);
  }
}
