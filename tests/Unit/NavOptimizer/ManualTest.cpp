#include <gtest/gtest.h>

import std.compat;
import vf.tests.Unit.NavOptimizer.ManualTestHelpers;
import vf.Interpreter.MovementInterpreter;
import vf.tests.Utils.NeovimOracle;

using namespace std;

namespace {

TEST_F(NavOptimizer_ManualTest, CheaperCompletionCanUseAMoreExpensiveFirstMotion) {
  Config config = Config::uniform();
  for (auto& key : config.keyInfo) key.base_cost = 20;
  config.keyInfo[static_cast<size_t>(Key::Key_L)].base_cost = 1;
  config.keyInfo[static_cast<size_t>(Key::Key_W)].base_cost = 2;
  config.weights.same_key_weight = 3;

  const Lines lines{"a..b"};
  const CursorPos goal{0, 2};
  NeovimOracle oracle;
  for (const string keys : {"ll", "wl"}) {
    const auto replay = oracle.simulate(lines, 0, 0, keys);
    EXPECT_EQ(replay.lines, lines);
    EXPECT_EQ(Pos(replay.row, replay.col), goal.pos());
  }
  auto params = NavOptimizerParams::dijkstra(2).withMaxResultsPerEndPos(2).withExploreFactor(2);
  const auto results = NavOptimizer(config).optimize(lines, {0, 0}, goal, params, "wl").getResults();
  ASSERT_EQ(results.size(), 2u);
  EXPECT_EQ(results[0].getSequence().str(), "wl");
  EXPECT_DOUBLE_EQ(results[0].getCost(), 3);
  EXPECT_EQ(results[1].getSequence().str(), "ll");
  EXPECT_DOUBLE_EQ(results[1].getCost(), 5);
}

TEST_F(NavOptimizer_ManualTest, ReachesALineEndFromTheLinePastIt) {
  NeovimOracle oracle;
  const auto expectCheapest = [&](const Lines& lines, CursorPos start, CursorPos goal, const string& keys) {
    const auto results = NavOptimizer(Config::qwerty()).optimize(lines, start, goal, {}).getResults();
    ASSERT_FALSE(results.empty());
    EXPECT_EQ(results.front().getSequence().str(), keys);
    const auto replay = oracle.simulate(lines, start.line, start.col, keys);
    EXPECT_EQ(Pos(replay.row, replay.col), goal.pos());
  };
  expectCheapest({"ab ab ab ab ab ab", "x"}, {0, 0}, {0, 15}, "jb");
  expectCheapest({"x", "ab ab ab ab ab ab"}, {1, 16}, {1, 1}, "ke");
}

TEST_F(NavOptimizer_ManualTest, ForwardStart_CanUseBackwardCountedVerticalAfterOvershoot) {
  Lines lines = {"a", "b", "c", "d", "e", "f", "g"};
  CursorPos start(0, 0);
  CursorPos end(2, 0);

  vector<KeyAdjustment> adjustments = {
      {Key::Key_J, 12.0},
      {Key::Key_K, 1.0},
      {Key::Key_G, 0.1},
      {Key::Key_Shift, 0.1},
  };

  // Expensive direct "jj", cheap overshoot + return "G4k"
  vector<LandingResult> results = runOptimizer(lines, start, end, "jjjjjjjjjj", adjustments);
  EXPECT_TRUE(contains_all(results, {"G4k"})) << "Expected backward counted vertical after overshoot";
}

TEST_F(NavOptimizer_ManualTest, BackwardStart_CanUseForwardCountedVerticalAfterOvershoot) {
  Lines lines = {"a", "b", "c", "d", "e", "f", "g"};
  CursorPos start(6, 0);
  CursorPos end(4, 0);

  vector<KeyAdjustment> adjustments = {
      {Key::Key_K, 12.0},
      {Key::Key_J, 1.0},
      {Key::Key_G, 0.1},
      {Key::Key_Shift, 0.1},
  };

  // Expensive direct "kk", cheap overshoot + return "gg4j"
  vector<LandingResult> results = runOptimizer(lines, start, end, "kkkkkkkkkk", adjustments);
  EXPECT_TRUE(contains_all(results, {"gg4j"})) << "Expected forward counted vertical after overshoot";
}

TEST_F(NavOptimizer_ManualTest, SentenceMotionLandingMatchesMovementReplay) {
  Lines lines = {
      " .b bb d",
      "f abf,c e,b",
      "ee  afda,",
      ",ad.adac",
  };
  CursorPos start(3, 7);
  CursorPos end(0, 2);

  vector<LandingResult> results = runOptimizer(lines, start, end, "");

  ASSERT_FALSE(results.empty());
  for (const auto& result : results) {
    CursorPos replayed = simulateMovements(start, result.getSequence().view(), lines);
    EXPECT_EQ(replayed, result.getGoalPos())
        << "seq='" << result.getSequence() << "'";
  }
}

TEST_F(NavOptimizer_ManualTest, ClampedCellCanStillReachExactDesiredColumn) {
  const Lines lines = {"123456789", "a", "123456789"};
  const BufferNavIndex index(lines);
  const Pos cell(1, 0);
  const std::array exact{cell};
  NavOptimizer optimizer(Config::uniform());
  for (CursorPos start : {CursorPos(0, 7), CursorPos(1, 0, 7)}) {
    auto result = optimizer.optimize(lines, start, CharInterval(cell, cell), {}, "",
                                     {}, {}, index, 0, SearchControl::NEVER_STOP, exact);
    ASSERT_FALSE(result.getResults().empty());
    const auto& landing = result.getResults().front();
    EXPECT_EQ(landing.getGoalPos().targetCol, 0);
    EXPECT_FALSE(landing.getSequence().empty());
    const auto replay = simulateMovements(start, landing.getSequence().str() + "j", lines);
    EXPECT_EQ(replay.pos(), Pos(2, 0));
  }
}


}  // namespace
