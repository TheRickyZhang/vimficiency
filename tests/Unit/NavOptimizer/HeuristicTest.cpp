// tests/Unit/NavOptimizer/HeuristicTest.cpp
//
// Focused tests for NavOptimizer heuristic helpers.

#include <gtest/gtest.h>

import std.compat;
import vf.Optimizer.NavOptimizer.NavHeuristic;

using NavHeuristic::cyclicCols;
using NavHeuristic::Distance;

namespace {

// Linear with unit column weight, so an estimate reads as lines + columns.
const Distance LINEAR(DistanceShape::Linear, 1.0);
const Lines WIDE(4, Line(std::string(40, 'x')));

double estimate(CursorPos pos, Pos goal) {
  return NavHeuristic::distanceToRange(LINEAR, WIDE, CharInterval(goal), pos);
}

}  // namespace

TEST(NavOptimizerHeuristicTest, TreatsEOLTargetColAsCurrentColumn) {
  EXPECT_DOUBLE_EQ(estimate(CursorPos(0, 5, TARGETCOL_EOL), Pos(0, 2)), 3.0);
}

TEST(NavOptimizerHeuristicTest, PreservesStickyTargetColumnAcrossLineDistance) {
  EXPECT_DOUBLE_EQ(estimate(CursorPos(0, 1, 5), Pos(3, 9)), 3.0 + 4.0);
}

TEST(NavOptimizerHeuristicTest, UsesCurrentColumnWhenClosestGoalIsOnSameLine) {
  EXPECT_DOUBLE_EQ(estimate(CursorPos(0, 1, 5), Pos(0, 9)), 8.0);
}

TEST(NavOptimizerHeuristicTest, ColumnsWrapAroundTheLineEnds) {
  EXPECT_EQ(cyclicCols(4, 20, 7, 20), 3);
  // From column 0, the last character of the target line is one step away.
  EXPECT_EQ(cyclicCols(0, 20, 9, 10), 1);
  // From the last character, the first of the target line is.
  EXPECT_EQ(cyclicCols(19, 20, 0, 10), 1);
  EXPECT_EQ(cyclicCols(0, 0, 0, 10), 0);
}

TEST(NavOptimizerHeuristicTest, RememberedColumnPastTheLineCountsFromItsEnd) {
  EXPECT_EQ(cyclicCols(std::numeric_limits<int>::max() - 1, 5, 3, 10), 3);
}

TEST(NavOptimizerHeuristicTest, ShapesCombineLinesAndWeightedColumns) {
  const Lines lines(3000, Line(std::string(40, 'x')));
  const auto between = [&](int shape, int line) { return Distance(shape, 0.5)(lines, Pos(0, 0), Pos(line, 9)); };
  EXPECT_DOUBLE_EQ(between(DistanceShape::Log2, 3), 2.0 + 0.5 * std::log2(10.0));
  EXPECT_DOUBLE_EQ(between(DistanceShape::Power035, 3), std::pow(3, 0.35) + 0.5 * std::pow(9, 0.35));
  EXPECT_DOUBLE_EQ(between(DistanceShape::Sqrt, 4), 2.0 + 0.5 * 3.0);
  EXPECT_DOUBLE_EQ(between(DistanceShape::Linear, 4), 4.0 + 0.5 * 9.0);
  // Past the lookup table.
  EXPECT_DOUBLE_EQ(between(DistanceShape::Sqrt, 2500), 50.0 + 0.5 * 3.0);
}
