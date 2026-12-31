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

  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementWord>(in), 33.0 / 32.0);
  EXPECT_DOUBLE_EQ(countPenalty<CountClass::EditLine>(in), 33.0 / 32.0);
  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementJump>(in), 33.0 / 32.0);
  EXPECT_DOUBLE_EQ(countPenalty<CountClass::Join>(in), 33.0 / 32.0);
}

TEST(CountPenaltyTest, NegativeSpanIsClampedToZero) {
  CountPenaltyOverrideTable overrides{};
  PartialCountPenaltyParams wordOverride;
  wordOverride.spanSlope = 0.25;
  overrides[toIndex(CountClass::MovementWord)] = wordOverride;

  CountPenaltyInput in;
  in.count = 3;
  in.span = -20;

  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementWord>(in, overrides), 0.75);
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

  // Overridden MovementWord: 3.0 + 2.0*0.75 + 0*10 = 4.5
  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementWord>(in, overrides), 4.5);

  EXPECT_DOUBLE_EQ(countPenalty<CountClass::MovementSentence>(in, overrides), 0.75);
}

TEST(CountPenaltyTest, PartialOverrideKeepsUnspecifiedFields) {
  CountPenaltyOverrideTable overrides{};

  PartialCountPenaltyParams editWordOverride;
  editWordOverride.spanSlope = 0.25;
  overrides[toIndex(CountClass::EditWord)] = editWordOverride;

  CountPenaltyInput in;
  in.count = 3;
  in.span = 4;

  // Ladder kept (0.75), overridden spanSlope: 0.75 + 0.25*4 = 1.75
  EXPECT_DOUBLE_EQ(countPenalty<CountClass::EditWord>(in, overrides), 1.75);
}

TEST(CountPenaltyTest, LadderIsConcaveAndFlatPastItsEnd) {
  auto pen = [](int count) {
    return countPenalty<CountClass::EditLine>(CountPenaltyInput{count, 0});
  };
  EXPECT_DOUBLE_EQ(pen(2), 0.40625);
  EXPECT_DOUBLE_EQ(pen(3), 0.75);
  EXPECT_DOUBLE_EQ(pen(6), 1.5);
  EXPECT_DOUBLE_EQ(pen(10), 2.25);
  EXPECT_DOUBLE_EQ(pen(16), 3.0);
  EXPECT_DOUBLE_EQ(pen(40), 3.0);

  double prevMarginal = pen(2) - pen(1);
  for (int count = 3; count <= COUNT_LADDER_MAX_COUNT; count++) {
    const double marginal = pen(count) - pen(count - 1);
    EXPECT_LE(marginal, prevMarginal) << "count " << count;
    EXPECT_GT(marginal, 0.0) << "count " << count;
    prevMarginal = marginal;
  }
}
