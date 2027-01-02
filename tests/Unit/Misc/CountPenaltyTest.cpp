#include <gtest/gtest.h>

import std.compat;
import vf.Optimizer.CountPenalty;

TEST(CountPenaltyTest, CountOneOrLessHasNoPenalty) {
  CountPenaltyInput in;
  in.span = 5;

  in.count = 0;
  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementWord>(in), 0.0);

  in.count = 1;
  EXPECT_DOUBLE_EQ(countPenalty<CountClass::EditLine>(in), 0.0);
}

TEST(CountPenaltyTest, DefaultIsTheLadderForEveryClass) {
  CountPenaltyInput in;
  in.count = 4;
  in.span = 4;

  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementWord>(in), countLadder(4));
  EXPECT_DOUBLE_EQ(countPenalty<CountClass::EditLine>(in), countLadder(4));
  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementJump>(in), countLadder(4));
  EXPECT_DOUBLE_EQ(countPenalty<CountClass::Join>(in), countLadder(4));
}

TEST(CountPenaltyTest, NegativeSpanIsClampedToZero) {
  CountPenaltyOverrideTable overrides{};
  PartialCountPenaltyParams wordOverride;
  wordOverride.spanSlope = 0.25;
  overrides[toIndex(CountClass::MovementWord)] = wordOverride;

  CountPenaltyInput in;
  in.count = 3;
  in.span = -20;

  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementWord>(in, overrides), countLadder(3));
}

TEST(CountPenaltyTest, OverridesAffectOnlySelectedClass) {
  CountPenaltyOverrideTable overrides{};

  PartialCountPenaltyParams wordOverride;
  wordOverride.base = 3.0;
  wordOverride.countSlope = 2.0;
  wordOverride.spanSlope = 0.0;
  overrides[toIndex(CountClass::MovementWord)] = wordOverride;

  CountPenaltyInput in;
  in.count = 3;
  in.span = 10;

  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementWord>(in, overrides), 3.0 + 2.0 * countLadder(3));

  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementSentence>(in, overrides), countLadder(3));
}

TEST(CountPenaltyTest, PartialOverrideKeepsUnspecifiedFields) {
  CountPenaltyOverrideTable overrides{};

  PartialCountPenaltyParams editWordOverride;
  editWordOverride.spanSlope = 0.25;
  overrides[toIndex(CountClass::EditWord)] = editWordOverride;

  CountPenaltyInput in;
  in.count = 3;
  in.span = 4;

  EXPECT_DOUBLE_EQ(countPenalty<CountClass::EditWord>(in, overrides), countLadder(3) + 0.25 * 4);
}

TEST(CountPenaltyTest, LadderIsConcaveAndFlatPastItsEnd) {
  auto pen = [](int count) {
    return countPenalty<CountClass::EditLine>(CountPenaltyInput{count, 0});
  };
  EXPECT_DOUBLE_EQ(pen(40), pen(COUNT_LADDER_MAX_COUNT));

  double prevMarginal = pen(2) - pen(1);
  for (int count = 3; count <= COUNT_LADDER_MAX_COUNT; count++) {
    const double marginal = pen(count) - pen(count - 1);
    EXPECT_LE(marginal, prevMarginal) << "count " << count;
    EXPECT_GT(marginal, 0.0) << "count " << count;
    prevMarginal = marginal;
  }
}
