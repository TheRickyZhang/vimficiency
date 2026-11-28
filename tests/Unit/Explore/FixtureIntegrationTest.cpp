// tests/Unit/Explore/FixtureIntegrationTest.cpp
//
// Integration tests for Explore::View driven by canonical saved-session
// JSON fixtures. Each fixture mirrors the real on-disk schema written by
// the Lua layer, so these tests exercise the same typed inputs that a live
// plugin session hands to the optimizer — no hand-rolled Lines/cursors.

#include <gtest/gtest.h>

import std.compat;
import vf.Boundary.NavBoundary;
import vf.Keyboard.Config;
import vf.Explore.Explore;
import vf.Optimizer.Analyze;
import vf.Types.CursorPos;
import vf.Types.Lines;
import vf.Types.NavContext;
import vf.tests.Unit.Explore.FixtureLoader;
import vf.tests.Unit.Explore.TestHelpers;
import vf.tests.Utils.NeovimOracle;

using namespace std;

namespace {

Explore::View viewFromFixture(const ExploreFixtures::Fixture& f,
                              NavContext navContext, Config config) {
  NavBoundary boundary = sliceBoundary(
      f.lines, f.hasLinesAbove, f.hasLinesBelow);
  return openExploreView({f.lines, f.startPos, f.goalLines, f.endPos,
                       std::move(boundary), navContext, config,
                       /*userSequence=*/""});
}

class ExploreFixtureTest : public ::testing::Test {
 protected:
  Config config = Config::uniform();
  NavContext navContext{24, 12};
};

// Baseline: canonical fixture loads, view enters Navigate/Transform, and the
// frontier produces at least one distinct recommendation.
TEST_F(ExploreFixtureTest, RenameFixtureStartsInActivePhase) {
  auto f = ExploreFixtures::loadFixture("rename_int_n_to_m");
  auto view = viewFromFixture(f, navContext, config);

  ASSERT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()) ||
              std::holds_alternative<Explore::Transform>(view.phase()));
  EXPECT_GT(view.totalEdits(), 0);
  EXPECT_EQ(view.state().cursor, f.startPos);

  auto recs = view.recommendations(5);
  EXPECT_FALSE(recs.empty());

  set<string> texts;
  for (const auto& rec : recs) texts.insert(rec.token);
  EXPECT_EQ(texts.size(), recs.size()) << "recommendations should be distinct";
}

TEST_F(ExploreFixtureTest, InsertFixtureDrivesForwardUntilCompletion) {
  auto f = ExploreFixtures::loadFixture("insert_plus_one");
  auto view = viewFromFixture(f, navContext, config);
  ASSERT_TRUE(runInNeovim(view, "jjwww").has_value());
  const auto beforeEdit = view.state();
  const auto offered = view.recommendations(50);
  ASSERT_TRUE(ranges::contains(offered, "a", &Suggestion::token));
  ASSERT_TRUE(runInNeovim(view, "a").has_value());
  ASSERT_TRUE(holds_alternative<Explore::Insert>(view.phase()));
  const auto typed = view.recommendations(1);
  ASSERT_EQ(typed.size(), 1u);
  const string edit = "a" + string(typed.front().token) + "<Esc>";
  NeovimOracle oracle;
  const auto live = oracle.simulate(beforeEdit.lines, beforeEdit.cursor.line, beforeEdit.cursor.col, edit);
  ASSERT_TRUE(view.acceptSnapshot(live.lines, {live.row, live.col}, edit, false).has_value());
  EXPECT_TRUE(view.isCompleted());
  EXPECT_EQ(view.state().seq, f.userSeq);
  EXPECT_EQ(view.state().lines, f.goalLines);
  const auto finished = view.state();
  ASSERT_TRUE(view.undo().has_value());
  EXPECT_EQ(view.state(), beforeEdit);
  ASSERT_TRUE(view.redo().has_value());
  EXPECT_EQ(view.state(), finished);
}

}  // namespace
