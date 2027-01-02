// tests/Unit/CompositionOptimizer/GoalPosTest.cpp
//
// Stage-1 tests for CompositionOptimizer's explicit goalPos handling: the
// optimizer now treats `goalPos` as a real terminal target, with E+1 nav
// segments interleaved among E edits. Pure-motion sessions (E == 0) flow
// through the optimizer too, producing a one-nav-segment plan to goalPos.
//
// Run: ./build/tests/vimfy_unit_tests --gtest_filter="CompositionOptimizerGoalPos*"

#include <gtest/gtest.h>

import std.compat;
import vf.Boundary.NavBoundary;
import vf.Keyboard.Config;
import vf.Optimizer.CompositionOptimizer.CompositionOptimizer;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.tests.Utils.NeovimOracle;
import vf.tests.Utils.OracleReplay;

using namespace std;

class CompositionOptimizerGoalPosTest : public ::testing::Test {
protected:
  static unique_ptr<NeovimOracle> oracle;
  Config config = Config::uniform();
  CompositionOptimizer opt{config};

  static void SetUpTestSuite() { oracle = make_unique<NeovimOracle>(); }
  static void TearDownTestSuite() { oracle.reset(); }

  void verifyGoalReached(
      const Result& result, const Lines& initial, CursorPos initialPos,
      const Lines& goal, CursorPos goalPos, const string& context) {
    EXPECT_TRUE(OracleReplay::matches(
        *oracle, initial, initialPos, result.getSequence().str(),
        goal, goalPos, Mode::Normal, context));
  }
};

unique_ptr<NeovimOracle> CompositionOptimizerGoalPosTest::oracle;

TEST_F(CompositionOptimizerGoalPosTest, DeleteAccentedLetterAtWordStart) {
  const Lines initial{"éab"}, goal{"ab"};
  const CursorPos cursor{0, 0};
  const auto observed = oracle->simulate(initial, 0, 0, "x");
  ASSERT_EQ(observed.lines, goal);
  ASSERT_EQ(observed.row, 0);
  ASSERT_EQ(observed.col, 0);

  const auto result = opt.optimize(initial, cursor, goal, cursor,
                                   CompositionOptimizerParams{}.withMaxResults(5), "x");
  ASSERT_FALSE(result.getResults().empty());
  for (const auto& suggestion : result.getResults()) {
    verifyGoalReached(suggestion, initial, cursor, goal, cursor, "éab → ab");
  }
}

TEST_F(CompositionOptimizerGoalPosTest, DeleteWholeGraphemeWithAlternatives) {
  for (const std::string& prefix : {std::string("é"), std::string("é"), std::string("👩‍💻")}) {
    const Lines initial{prefix + "ab"}, goal{"ab"};
    const CursorPos cursor{0, 0};
    const auto result = opt.optimize(initial, cursor, goal, cursor,
                                     CompositionOptimizerParams{}.withMaxResults(5));
    ASSERT_FALSE(result.getResults().empty()) << prefix;
    for (const auto& suggestion : result.getResults())
      verifyGoalReached(suggestion, initial, cursor, goal, cursor, prefix);
  }
}

TEST_F(CompositionOptimizerGoalPosTest, ReplacementBoundariesAndEscapeUseWholeCharacters) {
  for (const auto& [from, to, col] : std::vector<std::tuple<std::string, std::string, int>>{
           {"éab", "êab", 0}, {"ée", "éê", 2}, {"áb", "ab", 0}}) {
    const Lines initial{from}, goal{to};
    const CursorPos cursor{0, col};
    const auto result = opt.optimize(initial, cursor, goal, cursor,
                                     CompositionOptimizerParams{}.withMaxResults(5));
    ASSERT_FALSE(result.getResults().empty()) << from;
    for (const auto& suggestion : result.getResults())
      verifyGoalReached(suggestion, initial, cursor, goal, cursor, from);
  }
}

// =============================================================================
// Plan API: navTarget(int) and totalNavigations()
// =============================================================================

TEST_F(CompositionOptimizerGoalPosTest, PlanApi_NavTargetExposesGoalPosAtTotalEdits) {
  Lines initial = {"hello world"};
  Lines goal = {"hello there"};
  CursorPos initialPos(0, 0);
  CursorPos goalPos(0, 10);

  CompositionResult res = opt.optimize(initial, initialPos, goal, goalPos);
  const auto& plan = res.getPlan();

  EXPECT_EQ(plan.totalNavigations(), plan.totalEdits() + 1);
  EXPECT_EQ(res.getGoalPos(), goalPos)
      << "getGoalPos() must reflect the user's goalPos, not the implicit last-edit cursor";

  CharRange finalNav = plan.navTarget(plan.totalEdits());
  EXPECT_EQ(finalNav.begin, goalPos);
  EXPECT_EQ(finalNav.end, goalPos);
}

TEST_F(CompositionOptimizerGoalPosTest, PlanApi_PureMotionHasOneNavTarget) {
  Lines initial = {"hello world"};
  Lines goal = {"hello world"};
  CursorPos initialPos(0, 0);
  CursorPos goalPos(0, 10);

  CompositionResult res = opt.optimize(initial, initialPos, goal, goalPos);
  const auto& plan = res.getPlan();

  EXPECT_EQ(plan.totalEdits(), 0);
  EXPECT_EQ(plan.totalNavigations(), 1);
  EXPECT_EQ(plan.navTarget(0).begin, goalPos);
}

// =============================================================================
// Pure-motion (E == 0): optimizer handles motion directly
// =============================================================================

TEST_F(CompositionOptimizerGoalPosTest, PureMotion_FindsMotionSequence) {
  Lines initial = {"hello world"};
  Lines goal = {"hello world"};
  CursorPos initialPos(0, 0);
  CursorPos goalPos(0, 10);
  NavBoundary boundary(initial, initialPos, initial.endPos());

  CompositionResult res = opt.optimize(initial, initialPos, goal, goalPos,
                                       CompositionOptimizerParams{}, "", boundary);
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty()) << "Optimizer should produce a motion sequence for pure motion";
  EXPECT_EQ(res.totalEdits(), 0);

  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "PureMotion result " + to_string(i));
  }
}

TEST_F(CompositionOptimizerGoalPosTest, PureMotion_TrivialCompletionEmitsVacuousResult) {
  // initialPos == goalPos with identical buffers: nothing to do. The optimizer
  // emits a single empty-sequence result expressing the trivially-satisfied
  // path. Consumers can detect this via getSequence().empty().
  Lines initial = {"hello world"};
  Lines goal = {"hello world"};
  CursorPos pos(0, 4);

  CompositionResult res = opt.optimize(initial, pos, goal, pos);

  ASSERT_EQ(res.getResults().size(), 1u);
  EXPECT_TRUE(res.getResults()[0].getSequence().empty())
      << "Trivial completion should be expressed as an empty-sequence result";
  EXPECT_EQ(res.totalEdits(), 0);
  EXPECT_EQ(res.getGoalPos(), pos);
}

// =============================================================================
// Final-nav cost is included in plan ranking
// =============================================================================

TEST_F(CompositionOptimizerGoalPosTest, FinalNavCost_CursorActuallyLandsAtGoalPos) {
  // Multi-edit session where the user's goalPos differs from the natural
  // post-last-edit cursor — verify replay through Neovim ends at goalPos.
  Lines initial = {"foo bar baz qux"};
  Lines goal = {"foo BAR baz QUX"};
  CursorPos initialPos(0, 0);
  CursorPos goalPos(0, 0);  // Land back at start, not where the last edit leaves us
  NavBoundary boundary(initial, initialPos, initial.endPos());

  CompositionResult res = opt.optimize(initial, initialPos, goal, goalPos,
                                       CompositionOptimizerParams{}, "", boundary);
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty()) << "Multi-edit + final-nav should produce results";
  EXPECT_EQ(res.getStats().resultsFound(), results.size());

  // Every result must end with the cursor at goalPos, not at some convenient
  // post-edit landing. This is the property the old implicit-goalPos optimizer
  // could not guarantee.
  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "FinalNavCost result " + to_string(i));
  }
}

TEST_F(CompositionOptimizerGoalPosTest, SearchKeySeparatesStickyColumnBeforeEdit) {
  Lines initial = {
      "fcd e.. ,",
      "f.c cda. ",
      "a   ",
  };
  Lines goal = {
      ".f.bc",
      "fcd e.. ,",
      "f.cdaeeaeda. ",
  };
  CursorPos initialPos(0, 5);
  CursorPos goalPos(1, 3);

  CompositionResult res = opt.optimize(
      initial, initialPos, goal, goalPos,
      CompositionOptimizerParams{}.withMaxResults(5));
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty())
      << "Optimizer should find a composition plan for the fuzz regression";

  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "StickyColumnBeforeEdit result " + to_string(i));
  }
}

// =============================================================================
// Edits entered at a clamped column (col < curswant)
// =============================================================================

namespace {

string joinSequences(const vector<Result>& results) {
  string out;
  for (const Result& r : results) out += "\"" + r.getSequence().str() + "\" ";
  return out;
}

}  // namespace

TEST_F(CompositionOptimizerGoalPosTest, ClampedColumn_LinewiseDeleteLandsAtCurswant) {
  Lines initial = {"0123456789ab", "abc", "0123456789abcdef"};
  Lines goal = {"0123456789ab", "0123456789abcdef"};
  CursorPos initialPos(0, 10);
  CursorPos goalPos(1, VimOptions::startOfLine() ? 0 : 10);

  CompositionResult res = opt.optimize(
      initial, initialPos, goal, goalPos, CompositionOptimizerParams{}.withMaxResults(5));
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty());
  EXPECT_EQ(results[0].getSequence().size(), 3u) << joinSequences(results);

  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "ClampedLinewiseDelete result " + to_string(i));
  }
}

TEST_F(CompositionOptimizerGoalPosTest, RetainsDesiredColumnAcrossShortLineOnWayToEdit) {
  const Lines initial = {"aaaaa", "b aaaa bb", "c c a", "ccc b bbbb"};
  const Lines goal = {"aaaaa", "b aaaabb", "c c a", "ccc b bbbb"};
  const CursorPos start(3, 9), finish(1, 6);
  const Config keyboard = Config::qwerty();
  CompositionOptimizer optimizer(keyboard);
  const auto result = optimizer.optimize(initial, start, goal, finish, {});
  const auto& answers = result.getResults();
  ASSERT_FALSE(answers.empty());
  ASSERT_TRUE(OracleReplay::matches(*oracle, initial, start, "bkkx", goal, finish,
                                    Mode::Normal, "cross short line with desired column 6"));
  EXPECT_LE(answers.front().getCost(), getEffort("bkkx", keyboard) + 1e-9);
  verifyGoalReached(answers.front(), initial, start, goal, finish, "short-line composition");
}

TEST_F(CompositionOptimizerGoalPosTest, ClampedColumn_LinewiseDeleteResetsCurswant) {
  Lines initial = {"0123456789ab", "abc", "012345", "0123456789abcdef"};
  Lines goal = {"0123456789ab", "012345", "0123456789abcdef"};
  CursorPos initialPos(0, 10);
  CursorPos goalPos(2, VimOptions::startOfLine() ? 0 : 5);

  CompositionResult res = opt.optimize(
      initial, initialPos, goal, goalPos, CompositionOptimizerParams{}.withMaxResults(5));
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty());
  EXPECT_TRUE(results[0].getSequence().view().starts_with("jdd")) << joinSequences(results);

  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "ClampedLinewiseDeleteResets result " + to_string(i));
  }
}

TEST_F(CompositionOptimizerGoalPosTest, ClampedColumn_CharwiseEditNeedsNoResync) {
  Lines initial = {"0123456789ab", "abc", "tail"};
  Lines goal = {"0123456789ab", "ab", "tail"};
  CursorPos initialPos(0, 10);
  CursorPos goalPos(1, 1);

  CompositionResult res = opt.optimize(
      initial, initialPos, goal, goalPos, CompositionOptimizerParams{}.withMaxResults(5));
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty());
  EXPECT_DOUBLE_EQ(results[0].getCost(), getEffort("jD", config)) << joinSequences(results);

  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "ClampedCharwiseEdit result " + to_string(i));
  }
}

TEST_F(CompositionOptimizerGoalPosTest, ClampedColumn_LinewiseDeleteThenMoreStillReplays) {
  Lines initial = {"0123456789ab", "abc", "0123456789abcdef", "tail"};
  Lines goal = {"0123456789ab", "6789abcdef", "tail"};
  CursorPos initialPos(0, 10);
  CursorPos goalPos(1, 0);

  CompositionResult res = opt.optimize(
      initial, initialPos, goal, goalPos, CompositionOptimizerParams{}.withMaxResults(5));
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty());

  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "ClampedLinewiseDeleteThenMore result " + to_string(i));
  }
}

TEST_F(CompositionOptimizerGoalPosTest, ClampedColumn_OnlyStartNeedsExactCurswant) {
  // `j` lands on (1, 0) with curswant 1, where the one stored edit is `dds…`.
  Lines initial = {"2vl", " ", "vn%|Ece2a", "?Meh`"};
  Lines goal = {"2vl", "v", "n%|Ece2a", "?Meh`"};
  CursorPos initialPos(0, 1);
  CursorPos goalPos(2, 3);

  CompositionResult res = opt.optimize(
      initial, initialPos, goal, goalPos, CompositionOptimizerParams{}.withMaxResults(5));
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty());

  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "ClampedOnlyStart result " + to_string(i));
  }
}

TEST_F(CompositionOptimizerGoalPosTest, ClampedColumn_DeleteOntoShorterLineThenMore) {
  // `dd` from the clamped (1, 2) lands on "xy"'s last column whatever curswant is.
  Lines initial = {"0123456789ab", "abc", "xy", "tail"};
  Lines goal = {"0123456789ab", "x", "tail"};
  CursorPos initialPos(0, 10);
  CursorPos goalPos(1, 0);

  CompositionResult res = opt.optimize(
      initial, initialPos, goal, goalPos, CompositionOptimizerParams{}.withMaxResults(5));
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty());

  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "ClampedDeleteOntoShorter result " + to_string(i));
  }
}

TEST_F(CompositionOptimizerGoalPosTest, CursorInsideRegionMovesToSolvedStart) {
  // The cursor starts inside the region `␣↵~` but the edit is only solved from (0, 1).
  Lines initial = {"~ ", "~"};
  Lines goal = {"~", " "};
  CursorPos initialPos(1, 0);
  CursorPos goalPos(1, 0);

  CompositionResult res = opt.optimize(
      initial, initialPos, goal, goalPos,
      CompositionOptimizerParams{}.withMaxResults(5));
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty());

  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "CursorInsideRegion result " + to_string(i));
  }
}

TEST_F(CompositionOptimizerGoalPosTest, SplitIndentedLineReachesGoal) {
  Lines initial = {" db"};
  Lines goal = {" ", "db"};
  CursorPos initialPos(0, 0);
  CursorPos goalPos(1, 1);

  CompositionResult res = opt.optimize(
      initial, initialPos, goal, goalPos,
      CompositionOptimizerParams{}.withMaxResults(5));
  const auto& results = res.getResults();
  ASSERT_FALSE(results.empty())
      << "Optimizer should handle a multiline rewrite with leading space";

  for (size_t i = 0; i < results.size(); i++) {
    verifyGoalReached(results[i], initial, initialPos, goal, goalPos,
                      "SplitIndentedLineReachesGoal result " +
                          to_string(i));
  }
}

TEST_F(CompositionOptimizerGoalPosTest, EditPastColumnOneThousand) {
  const string prefix(1000, 'a');
  const Lines initial = {prefix + "x"}, goal = {prefix + "y"};
  const CursorPos pos(0, 1000);
  const auto res = opt.optimize(initial, pos, goal, pos);
  ASSERT_FALSE(res.getResults().empty());
  for (const Result& r : res.getResults()) {
    verifyGoalReached(r, initial, pos, goal, pos, "long line");
  }
}

// The cursor starts just after the one character to replace. Expensive keys
// leave one way in, whatever the real weights are.
TEST_F(CompositionOptimizerGoalPosTest, ReplacesTheCharacterBeforeTheCursor) {
  const Lines initial = {"(ab)"}, goal = {"(az)"};
  const CursorPos start(0, 3), end(0, 2);
  const vector<pair<string, vector<Key>>> cases = {
      {"hsz<Esc>", {Key::Key_I, Key::Key_R}},
      {"Xiz<Esc>", {Key::Key_H, Key::Key_Backspace}},
      {"i<BS>z<Esc>", {Key::Key_H, Key::Key_X}},
  };
  for (const auto& [expected, expensive] : cases) {
    Config custom = Config::uniform();
    vector<Key> keys = {Key::Key_B, Key::Key_C, Key::Key_D, Key::Key_F, Key::Key_T, Key::Key_0};
    keys.insert(keys.end(), expensive.begin(), expensive.end());
    for (Key key : keys)
      custom.keyInfo[static_cast<size_t>(key)].base_cost = 50;
    CompositionOptimizer optimizer{custom};
    const auto result = optimizer.optimize(initial, start, goal, end, CompositionOptimizerParams{});
    ASSERT_FALSE(result.getResults().empty()) << expected;
    EXPECT_EQ(result.getResults()[0].getSequence().str(), expected);
    verifyGoalReached(result.getResults()[0], initial, start, goal, end, expected);
  }
}

// `k` keeps the wanted column, so a line delete after it lands there and not in column 0.
TEST_F(CompositionOptimizerGoalPosTest, TypingAfterALineDeleteIgnoresTheLandingColumn) {
  const Lines initial = {" ", " ", " ", "...~"}, goal = {" ", "", " ...~"};
  const auto result = opt.optimize(initial, {3, 3}, goal, {0, 0}, CompositionOptimizerParams{}.withMaxResults(20));
  ASSERT_FALSE(result.getResults().empty());
  for (const Result& found : result.getResults())
    verifyGoalReached(found, initial, {3, 3}, goal, {0, 0}, found.getSequence().str());
}
