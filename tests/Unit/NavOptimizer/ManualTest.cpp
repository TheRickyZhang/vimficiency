#include <gtest/gtest.h>

import std.compat;
import vf.tests.Unit.NavOptimizer.ManualTestHelpers;
import vf.Interpreter.MovementInterpreter;

using namespace std;

namespace {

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
  const BufferIndex index(lines);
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
