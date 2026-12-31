// tests/Unit/NavOptimizer/BufferNavIndexTest.cpp
//
// BufferNavIndex's word landings drive counted word-motion (Nw/Nb) candidates via
// NavExplorer's getClosestInRange. A truly empty line is a word/WORD in Vim
// (w/W and b/B stop on it), so it must appear as a WordBegin/BigWordBegin
// landing; otherwise the count<->landing mapping diverges from where Nw lands.
//
// Run: ./build/tests/vimfy_unit_tests --gtest_filter="BufferNavIndexEmptyLine.*"

#include <gtest/gtest.h>

import std.compat;
import vf.Optimizer.NavOptimizer.BufferNavIndex;
import vf.Types.Lines;
import vf.Types.Pos;
import vf.tests.Utils.NeovimOracle;

class BufferNavIndexEmptyLine : public ::testing::Test {
protected:
  static std::unique_ptr<NeovimOracle> oracle;
  static void SetUpTestSuite() { oracle = std::make_unique<NeovimOracle>(); }
  static void TearDownTestSuite() { oracle.reset(); }

  static int countForPos(const std::vector<RepeatMovementResult>& rs, Pos p) {
    for (const auto& r : rs)
      if (r.pos == p) return r.count;
    return -1;
  }
};
std::unique_ptr<NeovimOracle> BufferNavIndexEmptyLine::oracle;

TEST_F(BufferNavIndexEmptyLine, WordBeginCountsMatchOracleAcrossEmptyLine) {
  Lines lines = {"a b c d", "", "e f"};
  BufferNavIndex idx(lines);

  // Ground truth from Neovim: where 4w / 5w land from (0,0). 4w stops on the
  // empty line; 5w reaches the next content line.
  SimulationResult w4 = oracle->simulate(lines, 0, 0, "4w");
  SimulationResult w5 = oracle->simulate(lines, 0, 0, "5w");

  auto wordBegins = idx.getClosestInRange<true>(
      LandingType::WordBegin, Pos(0, 0), Pos(0, 2), Pos(2, 2));
  EXPECT_EQ(countForPos(wordBegins, Pos(w4.row, w4.col)), 4);
  EXPECT_EQ(countForPos(wordBegins, Pos(w5.row, w5.col)), 5);

  // Same for BigWord (all single-char words here, so W behaves like w).
  SimulationResult W4 = oracle->simulate(lines, 0, 0, "4W");
  auto bigWordBegins = idx.getClosestInRange<true>(
      LandingType::BigWordBegin, Pos(0, 0), Pos(0, 2), Pos(2, 2));
  EXPECT_EQ(countForPos(bigWordBegins, Pos(W4.row, W4.col)), 4);
}

TEST_F(BufferNavIndexEmptyLine, WordEndDoesNotLandOnEmptyLine) {
  // `e` has no word-end on an empty line, so WordEnd must NOT include it.
  Lines lines = {"a b c d", "", "e f"};
  BufferNavIndex idx(lines);

  auto wordEnds = idx.getClosestInRange<true>(
      LandingType::WordEnd, Pos(0, 0), Pos(0, 2), Pos(2, 2));
  EXPECT_EQ(countForPos(wordEnds, Pos(1, 0)), -1);
}

TEST(BufferNavIndexTest, SmallWordLandingsIncludePunctuationRuns) {
  Lines lines = {"aa.,bb cc"};
  BufferNavIndex idx(lines);

  const auto& begins = idx.getPositions(LandingType::WordBegin);
  EXPECT_NE(std::find(begins.begin(), begins.end(), Pos(0, 2)), begins.end())
      << "small-word begins must include punctuation runs";

  const auto& ends = idx.getPositions(LandingType::WordEnd);
  EXPECT_NE(std::find(ends.begin(), ends.end(), Pos(0, 3)), ends.end())
      << "small-word ends must include punctuation runs";
}
