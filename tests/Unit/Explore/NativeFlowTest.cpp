#include <gtest/gtest.h>

import std.compat;
import vf.tests.Unit.Explore.TestHelpers;
import vf.tests.Utils.NeovimOracle;

using namespace std;

namespace {

TEST_F(ExploreViewTest, AcceptInsertExitAdvancesPhaseOnMatchingBuffer) {
  Lines initial{Line("abc")};
  Lines goal{Line("aBc")};
  auto view = makeView(initial, {0, 0}, goal, {0, 1});

  // Get the cursor to the edit target via the cheapest motion.
  auto recs = view.recommendations(5);
  ASSERT_FALSE(recs.empty());
  // Navigate phase: every rec is a motion. Apply the first.
  ASSERT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  ASSERT_TRUE(runInNeovim(view, recs.front().token).has_value());

  ASSERT_TRUE(runInNeovim(view, "i").has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));

  auto outcome = view.acceptSnapshot(goal, {0, 2}, "", false);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(view.state().lines, goal);
  // Single-edit plan → advancing past the last edit lands in Navigate(totalEdits),
  // the post-final-edit nav segment. Completion is then a derived predicate
  // that triggers once the cursor reaches goalPos (here goalPos=(0,1) but
  // the insert exit lands at (0,2), so isCompleted is false until a
  // subsequent motion lands on goalPos).
  ASSERT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  EXPECT_EQ(Explore::phaseIndex(view.phase()), view.totalEdits());
  EXPECT_FALSE(view.isCompleted());
}

TEST_F(ExploreViewTest, AcceptInsertExitRejectsMismatchedBuffer) {
  Lines initial{Line("abc")};
  Lines goal{Line("aBc")};
  auto view = makeView(initial, {0, 0}, goal, {0, 1});

  auto recs = view.recommendations(5);
  ASSERT_FALSE(recs.empty());
  ASSERT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  ASSERT_TRUE(runInNeovim(view, recs.front().token).has_value());
  ASSERT_TRUE(runInNeovim(view, "i").has_value());
  Lines wrong{Line("aXc")};
  auto outcome = view.acceptSnapshot(wrong, {0, 2}, "", false);
  ASSERT_FALSE(outcome.has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  EXPECT_EQ(view.state().lines, initial);
}

TEST_F(ExploreViewTest, AcceptInsertExitRejectsInvalidCursor) {
  // Mirror of AcceptBufferStateRejectsInvalidCursor: a buffer-state-bearing
  // Insert completion must validate the reported cursor, otherwise a bad
  // position would be committed and poison the next phase.
  Lines initial{Line("abc")};
  Lines goal{Line("aBc")};
  auto view = makeView(initial, {0, 0}, goal, {0, 1});

  auto recs = view.recommendations(5);
  ASSERT_FALSE(recs.empty());
  ASSERT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  ASSERT_TRUE(runInNeovim(view, recs.front().token).has_value());
  ASSERT_TRUE(runInNeovim(view, "i").has_value());
  const auto priorState = view.state();

  auto outcome = view.acceptSnapshot(goal, CursorPos(0, 99), "", false);
  ASSERT_FALSE(outcome.has_value());
  EXPECT_EQ(outcome.error().reason,
            "snapshot reported an invalid cursor position");
  EXPECT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));
  EXPECT_EQ(view.state(), priorState);
}

TEST_F(ExploreViewTest, AcceptSnapshotLetsCursorLeaveTransformRange) {
  Lines initial{Line("abc")};
  Lines goal{Line("aBc")};
  auto view = makeView(initial, {0, 0}, goal, {0, 1});

  ASSERT_TRUE(runInNeovim(view, "l").has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));

  auto outcome = view.acceptSnapshot(initial, CursorPos(0, 0), "h", false);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  EXPECT_EQ(view.state().cursor, CursorPos(0, 0));
  EXPECT_EQ(view.state().seq, "lh");
}

TEST_F(ExploreViewTest, MovementAwayFromEditStartReturnsToNavigate) {
  Lines initial{Line("abc")};
  Lines goal{Line("aBc")};
  auto view = makeView(initial, {0, 0}, goal, {0, 1});

  ASSERT_TRUE(runInNeovim(view, "l").has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));

  auto movedAway = runInNeovim(view, "h");
  ASSERT_TRUE(movedAway.has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  EXPECT_EQ(view.state().cursor, CursorPos(0, 0));

  auto recs = view.recommendations(5);
  ASSERT_FALSE(recs.empty());
  EXPECT_TRUE(any_of(recs.begin(), recs.end(), [](const Suggestion& rec) {
    return rec.landingPos == CursorPos(0, 1);
  }));
}

TEST_F(ExploreViewTest, AcceptSnapshotBeginsInsertFromStructuralDeletion) {
  Lines initial{Line("n")};
  Lines goal{Line("m")};
  auto view = makeView(initial, {0, 0}, goal, {0, 0});

  ASSERT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  Lines insertEntry{Line("")};
  auto outcome = view.acceptSnapshot(insertEntry, CursorPos(0, 0), "ci", true);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));
  EXPECT_TRUE(view.state().seq.empty())
      << "insert structural keys are recorded with the completed insert edit";

  auto recs = view.recommendations(1);
  ASSERT_EQ(recs.size(), 1u);
  EXPECT_EQ(string_view(recs[0].token), "m");
}

TEST_F(ExploreViewTest, AcceptSnapshotKeepsNormalDeletionInTransform) {
  Lines initial{Line("n")};
  Lines goal{Line("m")};
  auto view = makeView(initial, {0, 0}, goal, {0, 0});

  Lines insertEntry{Line("")};
  auto deleted = view.acceptSnapshot(insertEntry, CursorPos(0, 0), "x", false);
  ASSERT_TRUE(deleted.has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  EXPECT_EQ(view.state().lines, insertEntry);
  EXPECT_EQ(view.state().seq, "x");

  auto recs = view.recommendations(10);
  ASSERT_FALSE(recs.empty());
  EXPECT_TRUE(any_of(recs.begin(), recs.end(), [](const Suggestion& s) {
    return string_view(s.token) == "i" || string_view(s.token) == "I";
  }));

  ASSERT_TRUE(view.acceptSnapshot(insertEntry, CursorPos(0, 0), "i", true).has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));

  auto completed = view.acceptSnapshot(goal, CursorPos(0, 0), "im<Esc>", false);
  ASSERT_TRUE(completed.has_value());
  EXPECT_TRUE(view.isCompleted());
  EXPECT_EQ(view.state().seq, "xim<Esc>");
  ASSERT_EQ(view.state().editSpans.size, 1);
  EXPECT_EQ(view.state().editSpans.spans[0].beginByte, 0u);
  EXPECT_EQ(view.state().editSpans.spans[0].endByte, view.state().seq.size());
}

TEST_F(ExploreViewTest, UndoSkipsDeletePrefixReplacementIntermediate) {
  Lines initial{Line("int n = 10;")};
  Lines goal{Line("int m = 10;")};
  auto view = makeView(initial, {0, 0}, goal, {0, 4});

  ASSERT_TRUE(runInNeovim(view, "w").has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  EXPECT_EQ(view.state().seq, "w");

  Lines insertEntry{Line("int  = 10;")};
  ASSERT_TRUE(view.acceptSnapshot(
      insertEntry, CursorPos(0, 4), "x", false).has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  EXPECT_TRUE(view.state().hasPartialEditSpan);
  EXPECT_EQ(view.state().seq, "wx");

  ASSERT_TRUE(view.acceptSnapshot(
      insertEntry, CursorPos(0, 4), "i", true).has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));

  ASSERT_TRUE(view.acceptSnapshot(
      goal, CursorPos(0, 4), "im<Esc>", false).has_value());
  ASSERT_TRUE(view.isCompleted());
  EXPECT_EQ(view.state().seq, "wxim<Esc>");
  ASSERT_EQ(view.state().editSpans.size, 1);
  EXPECT_EQ(view.state().editSpans.spans[0].beginByte, 1u);
  EXPECT_EQ(view.state().editSpans.spans[0].endByte, view.state().seq.size());

  ASSERT_TRUE(view.undo().has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  EXPECT_EQ(view.state().lines, initial);
  EXPECT_EQ(view.state().cursor, CursorPos(0, 4));
  EXPECT_EQ(view.state().seq, "w");

  ASSERT_TRUE(view.undo().has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  EXPECT_EQ(view.state().lines, initial);
  EXPECT_EQ(view.state().cursor, CursorPos(0, 0));
  EXPECT_TRUE(view.state().seq.empty());

  ASSERT_TRUE(view.redo().has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  EXPECT_EQ(view.state().seq, "w");

  ASSERT_TRUE(view.redo().has_value());
  EXPECT_TRUE(view.isCompleted());
  EXPECT_EQ(view.state().seq, "wxim<Esc>");
}

TEST_F(ExploreViewTest, CancelInsertAfterDeletePrefixKeepsPartialTransform) {
  Lines initial{Line("n")};
  Lines goal{Line("m")};
  auto view = makeView(initial, {0, 0}, goal, {0, 0});

  Lines insertEntry{Line("")};
  ASSERT_TRUE(view.acceptSnapshot(
      insertEntry, CursorPos(0, 0), "x", false).has_value());
  ASSERT_TRUE(view.acceptSnapshot(
      insertEntry, CursorPos(0, 0), "i", true).has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));

  ASSERT_TRUE(view.acceptSnapshot(view.state().lines, view.state().lines.clamp(view.state().cursor), "<Esc>", false).has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  EXPECT_EQ(view.state().lines, insertEntry);
  EXPECT_EQ(view.state().seq, "x");
  EXPECT_TRUE(view.state().hasPartialEditSpan);
  EXPECT_FALSE(view.canRedo());

  ASSERT_TRUE(view.undo().has_value());
  EXPECT_EQ(view.state().lines, initial);
  EXPECT_TRUE(view.state().seq.empty());
}

TEST_F(ExploreViewTest, AcceptSnapshotCompletesInsertExit) {
  Lines initial{Line("n")};
  Lines goal{Line("m")};
  auto view = makeView(initial, {0, 0}, goal, {0, 0});

  Lines insertEntry{Line("")};
  ASSERT_TRUE(view.acceptSnapshot(insertEntry, CursorPos(0, 0), "ci", true).has_value());

  auto outcome = view.acceptSnapshot(goal, CursorPos(0, 0), "cim<Esc>", false);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(view.state().lines, goal);
  EXPECT_EQ(view.state().cursor, CursorPos(0, 0));
  EXPECT_EQ(view.state().seq, "cim<Esc>");
  EXPECT_TRUE(view.isCompleted());
}

TEST_F(ExploreViewTest, AcceptSnapshotAllowsInsertCursorPastEolForPureInsertion) {
  Lines initial{Line("ab")};
  Lines goal{Line("abX")};
  auto view = makeView(initial, {0, 0}, goal, {0, 2});

  auto outcome = view.acceptSnapshot(initial, CursorPos(0, 2), "A", true);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));
  EXPECT_EQ(view.state().cursor, CursorPos(0, 2));

  auto recs = view.recommendations(1);
  ASSERT_EQ(recs.size(), 1u);
  EXPECT_EQ(string_view(recs[0].token), "X");
}

TEST_F(ExploreViewTest, AcceptSnapshotAllowsInsertEntryThatCreatesLine) {
  Lines initial{Line("a")};
  Lines goal{Line("a"), Line("X")};
  auto view = makeView(initial, {0, 0}, goal, {1, 0});

  Lines insertEntry{Line("a"), Line("")};
  auto outcome = view.acceptSnapshot(insertEntry, CursorPos(1, 0), "o", true);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));
  EXPECT_EQ(view.state().lines, insertEntry);

  auto recs = view.recommendations(1);
  ASSERT_EQ(recs.size(), 1u);
  EXPECT_EQ(string_view(recs[0].token), "X");
}

TEST_F(ExploreViewTest, AcceptSnapshotPureDeletionDoesNotEnterInsert) {
  Lines initial{Line("abcd")};
  Lines goal{Line("ad")};
  auto view = makeView(initial, {0, 1}, goal, {0, 1});

  ASSERT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  auto outcome = view.acceptSnapshot(goal, CursorPos(0, 1), "d", false);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  EXPECT_EQ(Explore::phaseIndex(view.phase()), view.totalEdits());
  EXPECT_EQ(view.state().lines, goal);
  EXPECT_TRUE(view.isCompleted());
}

TEST_F(ExploreViewTest, AcceptSnapshotRejectsInsertOutsidePlannedEditRange) {
  Lines initial{Line("ab cde")};
  Lines goal{Line("ab de")};
  auto view = makeView(initial, {0, 0}, goal, {0, 3});

  ASSERT_TRUE(runInNeovim(view, "w").has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  ASSERT_TRUE(view.acceptSnapshot(goal, CursorPos(0, 3), "x", false).has_value());
  ASSERT_TRUE(view.isCompleted());

  auto outcome = view.acceptSnapshot(goal, CursorPos(0, 4), "a", true);
  ASSERT_FALSE(outcome.has_value());
  EXPECT_EQ(outcome.error().reason,
            "insert-mode entry outside planned edit range");
  EXPECT_TRUE(view.isCompleted());
}

// =============================================================================
// Action-contract rejections
// =============================================================================
// One row per (action × invalid-input-category). Adding a new action means
// adding the corresponding rows here so the contract listed in Explore.h
// is enforced by tests, not by author memory.

TEST_F(ExploreViewTest, AcceptCursorMoveRecordsUnparseableRawKeys) {
  Lines initial{Line("foo bar")};
  Lines goal{Line("foo BAR")};
  auto view = makeView(initial, {0, 0}, goal, {0, 4});

  auto outcome = view.acceptSnapshot(view.state().lines, CursorPos(0, 4), "<", false);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(view.state().cursor, CursorPos(0, 4));
  EXPECT_EQ(view.state().seq, "<");
}

TEST_F(ExploreViewTest, AcceptCursorMoveAcceptsLiveSpaceNotation) {
  Lines initial{Line("abc def")};
  Lines goal{Line("abc def")};
  auto view = makeView(initial, {0, 0}, goal, {0, 3});

  auto outcome = view.acceptSnapshot(view.state().lines, CursorPos(0, 3), "f<Space>", false);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(view.state().cursor, CursorPos(0, 3));
  EXPECT_EQ(view.state().seq, "f<Space>");
  EXPECT_DOUBLE_EQ(view.state().cost, getEffort("f<Space>", config));
}

TEST_F(ExploreViewTest, AcceptBufferStateRecordsUnparseableRawKeys) {
  Lines initial{Line("abc")};
  Lines goal{Line("aBc")};
  auto view = makeView(initial, {0, 0}, goal, {0, 1});

  auto outcome = view.acceptSnapshot(goal, CursorPos(0, 1), "<", false);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(view.state().lines, goal);
  EXPECT_EQ(view.state().cursor, CursorPos(0, 1));
  EXPECT_EQ(view.state().seq, "<");
}

TEST_F(ExploreViewTest, AcceptInsertExitRecordsUnparseableRawKeys) {
  Lines initial{Line("abc")};
  Lines goal{Line("aBc")};
  auto view = makeView(initial, {0, 0}, goal, {0, 1});

  auto recs = view.recommendations(5);
  ASSERT_FALSE(recs.empty());
  ASSERT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  ASSERT_TRUE(runInNeovim(view, recs.front().token).has_value());
  ASSERT_TRUE(runInNeovim(view, "i").has_value());

  auto outcome = view.acceptSnapshot(goal, CursorPos(0, 1), "<", false);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_EQ(view.state().lines, goal);
  EXPECT_EQ(view.state().cursor, CursorPos(0, 1));
  EXPECT_NE(view.state().seq.find("<"), string::npos);
}

TEST_F(ExploreViewTest, SnapshotRejectedForMotionOnlyGoals) {
  Lines lines{Line("foo bar")};
  auto view = makeView(lines, {0, 0}, lines, {0, 4});

  auto outcome = runInNeovim(view, "x");
  ASSERT_FALSE(outcome.has_value());
  EXPECT_NE(outcome.error().reason.find("post-final-edit"), string::npos);
  EXPECT_EQ(view.state().lines, lines);
  EXPECT_EQ(view.state().cursor, CursorPos(0, 0));
}

TEST_F(ExploreViewTest, SnapshotAcceptsCompositionFromNavigate) {
  Lines initial{Line("hello")};
  Lines goal{Line("hello!")};
  auto view = makeView(initial, {0, 0}, goal, {0, 5});

  ASSERT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  auto outcome = runInNeovim(view, "A");
  ASSERT_TRUE(outcome.has_value()) << outcome.error().reason;
  EXPECT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));
  EXPECT_EQ(view.state().cursor, CursorPos(0, 5));
}

TEST_F(ExploreViewTest, SnapshotAcceptsJoinPlanProgress) {
  // The planner produces one merged region `\nb`->` b!` (the join and the "!"
  // insert together). A single J performs the join, reaching "a b", but the "!"
  // is still pending — so J is accepted as partial progress and the span is left
  // partial (the trailing insert completes it).
  Lines initial{Line("a"), Line("b")};
  Lines goal{Line("a b!")};
  auto view = makeView(initial, {0, 0}, goal, {0, 3});

  const auto offered = view.recommendations(50);
  ASSERT_TRUE(ranges::contains(offered, "J", &Suggestion::token));
  const auto before = view.state();
  auto outcome = runInNeovim(view, "J");
  ASSERT_TRUE(outcome.has_value()) << outcome.error().reason;
  EXPECT_EQ(view.state().lines, Lines{Line("a b")});
  EXPECT_TRUE(view.state().hasPartialEditSpan);
  EXPECT_EQ(view.state().seq, "J");
  EXPECT_EQ(Explore::phaseIndex(view.phase()), 0);
  ASSERT_TRUE(view.undo().has_value());
  EXPECT_EQ(view.state(), before);
  EXPECT_FALSE(view.canRedo());
}

TEST_F(ExploreViewTest, RejectsUnplannedJoin) {
  Lines initial{Line("abc"), Line("def")};
  Lines goal{Line("aBc"), Line("def")};
  auto view = makeView(initial, {0, 0}, goal, {0, 1});

  const auto priorState = view.state();
  auto outcome = runInNeovim(view, "J");
  ASSERT_FALSE(outcome.has_value());
  EXPECT_NE(outcome.error().reason.find("planned edit scope"), string::npos);
  EXPECT_EQ(view.state(), priorState);
}

TEST_F(ExploreViewTest, PartialReplacementCanBeAppliedWithAnyMenuSize) {
  const Lines before{"above", "old", "below"}, goal{"above", "new", "below"};
  auto view = makeView(before, {1, 1}, goal, {1, 1});
  auto hasReplace = [](const Suggestion& s) { return s.token == "re"; };
  const auto edits = view.recommendations(20);
  ASSERT_TRUE(ranges::any_of(edits, hasReplace));
  ASSERT_GT(edits.size(), 1u);
  ASSERT_EQ(view.recommendations(1).size(), 1u);
  for (const auto& edit : edits) {
    auto fresh = makeView(before, {1, 1}, goal, {1, 1});
    ASSERT_TRUE(runInNeovim(fresh, edit.token).has_value()) << edit.token;
    EXPECT_EQ(fresh.state().cursor, edit.landingPos) << edit.token;
  }
  EXPECT_TRUE(view.recommendations(0).empty());
  ASSERT_TRUE(runInNeovim(view, "re").has_value());
  EXPECT_EQ(view.state().lines, (Lines{"above", "oed", "below"}));
  EXPECT_EQ(view.state().cursor, CursorPos(1, 1));
  EXPECT_FALSE(ranges::any_of(view.recommendations(20), hasReplace));
}

TEST_F(ExploreViewTest, CountOverridesControlOfferedReplacements) {
  auto view = makeView({"old"}, {0, 0}, {"XXy"}, {0, 2});
  const auto enabled = *OptimizerParamOverrides::parse("transform:minPrefixCount=2");
  const auto disabled = *OptimizerParamOverrides::parse("transform:maxPrefixCount=0");
  auto isCounted = [](const Suggestion& s) { return s.token == "2rX"; };
  EXPECT_TRUE(ranges::any_of(view.recommendations(20, &enabled), isCounted));
  EXPECT_FALSE(ranges::any_of(view.recommendations(20, &disabled), isCounted));
  ASSERT_TRUE(runInNeovim(view, "2rX").has_value());
  EXPECT_EQ(view.state().lines, (Lines{"XXd"}));
  EXPECT_EQ(view.state().cursor, CursorPos(0, 1));
}

TEST_F(ExploreViewTest, StructuralSuggestionLandsWhereTheNextCharacterIsTyped) {
  auto check = [&](const Lines& before, CursorPos start, const Lines& goal,
                   CursorPos finish, string_view token, CursorPos entry) {
    auto view = makeView(before, start, goal, finish);
    const auto suggestions = view.recommendations(40);
    auto it = ranges::find_if(suggestions, [&](const Suggestion& s) { return s.token == token; });
    ASSERT_NE(it, suggestions.end()) << token;
    EXPECT_EQ(it->landingPos, entry) << token;
    ASSERT_TRUE(runInNeovim(view, token).has_value()) << token;
    EXPECT_EQ(view.state().cursor, entry) << token;
    EXPECT_TRUE(holds_alternative<Explore::Insert>(view.phase()));
  };
  check({"abc"}, {0, 0}, {"abcxyz"}, {0, 5}, "A", {0, 3});
  check({"above", "old", "below"}, {1, 1}, {"above", "new", "below"}, {1, 1}, "cc", {1, 0});
  check({"(old)"}, {0, 0}, {"(longer)"}, {0, 6}, "ci(", {0, 1});
}

TEST_F(ExploreViewTest, BeginInsertRejectedAtPostFinalEditNav) {
  Lines lines{Line("foo bar")};
  auto view = makeView(lines, {0, 0}, lines, {0, 4});

  auto outcome = runInNeovim(view, "i");
  ASSERT_FALSE(outcome.has_value());
  EXPECT_EQ(outcome.error().reason, "insert-mode entry outside planned edit range");
}

TEST_F(ExploreViewTest, InvalidInsertSnapshotPreservesPendingEditAndHistory) {
  auto view = makeView({"ab"}, {0, 0}, {"abX"}, {0, 2});
  ASSERT_TRUE(runInNeovim(view, "A").has_value());
  const auto pending = view.state();
  for (bool insert : {true, false}) {
    EXPECT_FALSE(view.acceptSnapshot(pending.lines, {0, 7}, "", insert).has_value());
    EXPECT_EQ(view.state(), pending);
    EXPECT_TRUE(view.canUndo());
    EXPECT_FALSE(view.canRedo());
  }
}

TEST_F(ExploreViewTest, DeletionCompletedByChangeWaitsForInsertExit) {
  const Lines before{"abc def"};
  const Lines goal{"def"};
  auto view = makeView(before, {0, 0}, goal, {0, 0});
  const auto initial = view.state();
  ASSERT_TRUE(runInNeovim(view, "caw").has_value());
  ASSERT_TRUE(holds_alternative<Explore::Insert>(view.phase()));
  EXPECT_EQ(view.state().lines, goal);
  EXPECT_TRUE(view.state().seq.empty());
  NeovimOracle oracle;
  const auto final = oracle.simulate(before, 0, 0, "caw<Esc>");
  ASSERT_TRUE(view.acceptSnapshot(final.lines, {final.row, final.col}, "caw<Esc>", false).has_value());
  EXPECT_TRUE(view.isCompleted());
  EXPECT_EQ(view.state().seq, "caw<Esc>");
  ASSERT_TRUE(view.undo().has_value());
  EXPECT_EQ(view.state(), initial);
}

TEST_F(ExploreViewTest, UndoRedoSkipsInsertPhaseAcrossEdit) {
  Lines initial{Line("abc")};
  Lines goal{Line("aBc")};
  auto view = makeView(initial, {0, 0}, goal, {0, 1});

  ASSERT_TRUE(runInNeovim(view, "l").has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  ASSERT_TRUE(runInNeovim(view, "i").has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));

  ASSERT_TRUE(view.acceptSnapshot(goal, {0, 2}, "rB", false).has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  EXPECT_EQ(view.state().lines, goal);

  ASSERT_TRUE(view.undo().has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  EXPECT_EQ(view.state().lines, initial);

  ASSERT_TRUE(view.redo().has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Navigate>(view.phase()));
  EXPECT_EQ(view.state().lines, goal);
  EXPECT_FALSE(view.canRedo());
}

TEST_F(ExploreViewTest, CancelInsertRestoresPreviousPhaseWithoutRedo) {
  Lines initial{Line("abc")};
  Lines goal{Line("aBc")};
  auto view = makeView(initial, {0, 0}, goal, {0, 1});

  ASSERT_TRUE(runInNeovim(view, "l").has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  ASSERT_TRUE(runInNeovim(view, "i").has_value());
  ASSERT_TRUE(std::holds_alternative<Explore::Insert>(view.phase()));
  EXPECT_FALSE(view.canRedo());

  auto outcome = view.acceptSnapshot(view.state().lines, view.state().lines.clamp(view.state().cursor), "<Esc>", false);
  ASSERT_TRUE(outcome.has_value());
  EXPECT_TRUE(std::holds_alternative<Explore::Transform>(view.phase()));
  // Crucially: redo stack NOT polluted with the rejected/abandoned insert.
  EXPECT_FALSE(view.canRedo());
}

} // namespace
