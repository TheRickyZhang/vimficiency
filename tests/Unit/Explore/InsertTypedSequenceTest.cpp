#include <gtest/gtest.h>

import std.compat;
import vf.tests.Unit.Explore.TestHelpers;
import vf.Optimizer.CompositionOptimizer.CompositionStrategies;
import vf.Optimizer.DiffPlanner.DiffState;
import vf.tests.Utils.NeovimOracle;

using namespace std;

namespace {

// Explore's Insert-phase recommendation must be one of the typed payloads
// CompositionStrategies enumerates for the same planned insertion, with the
// same exit cursor.
struct Case {
  const char* name;
  Lines initial;
  Lines goal;
  CursorPos start;
};

class InsertTypedSequenceTest : public ExploreViewTest {};

TEST_F(InsertTypedSequenceTest, EscapeFinishesAnInsertEntryThatAlreadyReachedTheFencepost) {
  NeovimOracle oracle;
  auto check = [&](const Lines& initial, const Lines& goal, CursorPos goalPos,
                   const string& entryKeys) {
    SCOPED_TRACE(entryKeys);
    auto view = makeView(initial, {0, 0}, goal, goalPos);
    ASSERT_TRUE(runInNeovim(view, entryKeys).has_value());
    ASSERT_TRUE(holds_alternative<Explore::Insert>(view.phase()));
    ASSERT_EQ(view.state().lines, goal);

    const auto continuations = view.recommendations(1);
    EXPECT_TRUE(continuations.empty());
    string keys = entryKeys;
    if (!continuations.empty()) keys += string_view(continuations.front().token);
    keys += "<Esc>";
    const auto replay = oracle.simulate(initial, 0, 0, keys);
    EXPECT_EQ(replay.lines, goal);
    EXPECT_EQ(CursorPos(replay.row, replay.col), goalPos);
    ASSERT_TRUE(view.acceptSnapshot(replay.lines, {replay.row, replay.col}, keys, false).has_value());
    EXPECT_TRUE(view.isCompleted());
  };
  check({"a"}, {"a", ""}, {1, 0}, "o");
  check({"abc"}, {"aXbc"}, {0, 1}, "aX");
}

TEST_F(InsertTypedSequenceTest, OpenBelowUsesTheCapturedIndentForEntryAndContinuation) {
  const Lines initial{"        source"};
  const Lines goal{"        source", "        X"};
  NeovimOracle oracle;
  for (const bool expandtab : {true, false}) {
    CompositionOptimizerParams params;
    params.transform.indent = {.autoindent = true, .expandtab = expandtab, .tabstop = 4, .shiftwidth = 0};
    auto view = makeView(initial, {0, 8}, goal, {1, 8}, params);
    auto request = view.planRequest({});
    view.applyPlan(request, request.compute(SearchControl::NEVER_STOP));
    const auto recs = view.recommendations(100);
    const auto open = ranges::find(recs, "o", &Suggestion::token);
    ASSERT_NE(open, recs.end());
    const int entryCol = expandtab ? 8 : 2;
    EXPECT_EQ(open->landingPos, CursorPos(1, entryCol));
    ASSERT_TRUE(runInNeovim(view, "o", expandtab ? "ai et ts=4 sw=0" : "ai noet ts=4 sw=0").has_value());
    EXPECT_EQ(view.state().cursor, CursorPos(1, entryCol));
    const auto continuations = view.recommendations(1);
    ASSERT_EQ(continuations.size(), 1u);
    const string keys = "o" + string(string_view(continuations.front().token)) + "<Esc>";
    const auto replay = oracle.simulate(initial, 0, 8, keys, expandtab ? "ai et ts=4 sw=0" : "ai noet ts=4 sw=0");
    EXPECT_EQ(replay.lines, goal);
    EXPECT_EQ(CursorPos(replay.row, replay.col), continuations.front().landingPos);
  }
}

TEST_F(InsertTypedSequenceTest, OpenAboveContinuationClearsCopiedIndent) {
  const Lines initial{"left", "  right"};
  const Lines goal{"left", "payload", "  right"};
  const CursorPos start{1, 2};
  NeovimOracle oracle;
  auto view = makeView(initial, start, goal, {1, 6});
  const auto recommendations = view.recommendations(100);
  ASSERT_TRUE(ranges::any_of(recommendations, [](const Suggestion& s) {
    return s.token == "O";
  }));
  const auto accepted = runInNeovim(view, "O");
  ASSERT_TRUE(accepted.has_value());
  const auto continuations = view.recommendations(1);
  ASSERT_EQ(continuations.size(), 1u);
  const string tail = string(string_view(continuations[0].token)) + "<Esc>";
  const auto replay = oracle.simulate(initial, start.line, start.col, "O" + tail);
  EXPECT_EQ(replay.lines, goal);
  EXPECT_EQ(CursorPos(replay.row, replay.col), continuations[0].landingPos);
  EXPECT_TRUE(view.acceptSnapshot(replay.lines, {replay.row, replay.col}, "O" + tail, false).has_value());
  EXPECT_TRUE(view.isCompleted());
}

TEST_F(InsertTypedSequenceTest, MatchesCompositionStrategies) {
  const vector<Case> cases = {
      {"empty line", {"a", "", "c"}, {"a", "xy", "c"}, {1, 0}},
      {"new line below indented", {"  a", "c"}, {"  a", "  b", "c"}, {0, 0}},
      {"new line below unindented", {"a", "c"}, {"a", "b", "c"}, {0, 0}},
      {"new line below multi", {"  a", "c"}, {"  a", "  b", "    d", "c"}, {0, 0}},
      {"end of buffer append", {"ab"}, {"ab", "cd"}, {0, 1}},
      {"end of line", {"ab"}, {"abX"}, {0, 1}},
      {"mid line", {"ab cd"}, {"ab XY cd"}, {0, 3}},
      {"mid line multi indented suffix", {"ab   cd"}, {"ab X", "Y   cd"}, {0, 3}},
      {"first non blank at fnb", {"  ab"}, {"  Xab"}, {0, 2}},
      {"first non blank from col 0", {"  ab"}, {"  Xab"}, {0, 0}},
      {"blank line at fnb", {"  ", "z"}, {"  X", "z"}, {0, 1}},
  };

  CompositionOptimizerParams params;
  params.transform.indent.autoindent = true;
  for (const Case& c : cases) {
    SCOPED_TRACE(c.name);
    auto view = makeView(c.initial, c.start, c.goal, c.goal.lastPos(), params);
    ASSERT_EQ(view.totalEdits(), 1);
    const auto offered = view.recommendations(100);
    const auto action = ranges::find_if(offered, [](const Suggestion& item) {
      return string_view("iaIAoO").contains(item.token) && item.token.size() == 1;
    });
    ASSERT_NE(action, offered.end());
    ASSERT_TRUE(runInNeovim(view, action->token, "autoindent").has_value());
    auto recs = view.recommendations(5);
    ASSERT_EQ(recs.size(), 1u);
    const Suggestion& rec = recs[0];

    CharRange range = view.currentTargetRange();
    ASSERT_EQ(range.begin, range.end);
    const string initialFlat = c.initial.flatten();
    const string goalFlat = c.goal.flatten();
    const int flat = DiffText::positionToFlatIndex(range.begin, c.initial);
    DiffState diff(range.begin, range.begin, "",
                   goalFlat.substr(flat, goalFlat.size() - initialFlat.size()),
                   TransformBoundary(c.initial, range.begin, range.begin));

    vector<pair<string, CursorPos>> enumerated;
    CompositionStrategies::enumerateInsertions(
        diff, c.initial, params.transform.indent, [&](const CompositionStrategies::Insertion& s) {
          string typed = s.insertCmd.substr(s.structural.size());
          ASSERT_TRUE(typed.ends_with("<Esc>"));
          typed.resize(typed.size() - 5);
          enumerated.emplace_back(std::move(typed), s.goalPos);
        });
    ASSERT_FALSE(enumerated.empty());

    const string token(string_view(rec.token));
    bool matched = false;
    for (const auto& [typed, exit] : enumerated) {
      if (typed != token) continue;
      matched = true;
      EXPECT_EQ(rec.landingPos, exit) << "typed " << typed;
    }
    EXPECT_TRUE(matched) << "Explore typed '" << token
                         << "' not among composition strategies";
  }
}

}  // namespace
