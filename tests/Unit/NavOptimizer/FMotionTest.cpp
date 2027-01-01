// Which characters `f` and `F` aim at.

#include <gtest/gtest.h>

import std.compat;
import vf.Effort.RunningEffort;
import vf.tests.Unit.NavOptimizer.ManualTestHelpers;
import vf.tests.Utils.NeovimOracle;

using namespace std;

namespace {

const string PLAIN(40, 'a');

string withXAt(int col) {
  string line = PLAIN;
  line[col] = 'x';
  return line;
}

void expectCheapest(const Lines& lines, CursorPos start, CursorPos goal,
                    const string& expected, const NavContext& context = {}) {
  const Config config = Config::uniform();
  const auto results = NavOptimizer(config)
      .optimize(lines, start, goal, NavOptimizerParams::dijkstra(), "", {}, context).getResults();
  ASSERT_FALSE(results.empty());
  EXPECT_DOUBLE_EQ(results.front().getCost(), getEffort(expected, config))
      << results.front().getSequence().str();

  NeovimOracle oracle;
  const auto replay = oracle.simulate(lines, start.line, start.col, expected);
  EXPECT_EQ(Pos(replay.row, replay.col), goal.pos());
}

}  // namespace

TEST(NavOptimizerFMotion, LinesUpTheGoalColumnBeforeChangingLines) {
  expectCheapest({withXAt(20), PLAIN}, {0, 0}, {1, 20}, "fxj");
  expectCheapest({withXAt(20), PLAIN}, {0, 39}, {1, 20}, "Fxj");
  expectCheapest({PLAIN, withXAt(20)}, {1, 0}, {0, 20}, "fxk");
}

TEST(NavOptimizerFMotion, LinesUpTheGoalColumnByScreenColumn) {
  NavContext context;
  context.screen = {.firstWidth = 80, .continuationWidth = 80, .tabstop = 8};
  // The goal is byte 13 but screen column 20.
  expectCheapest({withXAt(20), "\t" + PLAIN}, {0, 0}, {1, 13}, "fxj", context);
}
