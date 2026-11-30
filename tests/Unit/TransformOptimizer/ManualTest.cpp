#include <gtest/gtest.h>

import std.compat;
import vf.Interpreter.SequenceParser;
import vf.tests.Unit.TransformOptimizer.ManualTestHelpers;

using namespace std;

namespace {

// Backward visual selection: the inclusive +1 must extend past the HIGHER of
// {anchor, cursor}. `vhh` from col 2 selects cols 0-2; `d` deletes "abc".
// Multi-motion visual macros are not parseable user sequences, so this goes
// through `applyEdit` directly.
TEST_F(TransformOptimizer_ManualTest, VisualSelectionMatchesOracle) {
  for (auto [col, seq] : {pair{2, "vhhd"}, pair{0, "vlld"}, pair{3, "vjhhd"},
                          pair{3, "vjd"}, pair{3, "vjc"}, pair{3, "v2jd"},
                          pair{3, "vjjkd"}, pair{0, "v6ld"}}) {
    Lines lines = {"abcend", "xZ", "tail"};
    const bool change = string_view(seq).back() == 'c';
    SimulationResult nvim = oracle->simulate(lines, 0, col, string(seq) + (change ? "<Esc>" : ""));

    CursorPos pos(0, col);
    Mode mode = Mode::Normal;
    Edit::applyEdit(lines, pos, mode, ParsedEdit(seq));
    if (change) {
      ASSERT_EQ(mode, Mode::Insert);
      Edit::applyEdit(lines, pos, mode, ParsedEdit("<Esc>"));
    }

    EXPECT_EQ(lines, nvim.lines) << seq;
    EXPECT_EQ(pos.line, nvim.row) << seq;
    EXPECT_EQ(pos.col, nvim.col) << seq;
    EXPECT_EQ(mode, nvim.mode) << seq;
  }
}

TEST_F(TransformOptimizer_ManualTest, Boundary_VisualDeleteFallbackRespectsBoundary) {
  // Locks the visual-delete fallback path against motion-search boundary
  // drift: when the optimizer emits `v <motion> d` for a constrained slice,
  // the inner motion must respect TransformBoundary (no G/gg/}/H/M/L escaping
  // the slice). Replays each chosen sequence in the FULL buffer (with lines
  // above and below) via the oracle and asserts the surrounding lines are
  // unchanged. Pre-fix, the inner NavOptimizer call ignored the boundary, so
  // a buffer-relative motion picked on the slice could land outside the
  // intended deletion when run on the full buffer.
  // Mid-line-to-mid-line deletion: `dj`/`dk` can't apply (those take full
  // lines), so the visual-delete fallback is competitive with `dNl` /
  // `Nd<motion>`. The full buffer has lines above and below to make absolute
  // motions like G/gg behave differently in slice vs full buffer.
  // Slice has 3 lines so motion G/gg become potentially-cheap targets in
  // the inner nav search. The slice ends mid-line (col 6) on the last
  // effective line so the visual end point isn't at end-of-buffer (forcing
  // a real motion path, not just `G`).
  Lines fullBuffer = {"pre1", "pre2", "aaaaaaaa", "bbbbbbbb", "cccccccc", "post1", "post2"};
  CursorPos initialPos(2, 1), endPos(4, 6);
  Lines editRegion = fullBuffer.getSpan(initialPos, endPos);
  TransformBoundary boundary(fullBuffer, initialPos, endPos);

  TransformResult res = pureDeletionResult(editRegion, boundary);

  forEachValidResult(res.getResults(), editRegion, [&](CursorPos slicePos, const auto& seq) {
    // Skip starts on cells that don't exist in the slice (only first-line
    // positions need offsetting; for the rest, slice col == full col).
    int fullCol = slicePos.line == 0 ? slicePos.col + initialPos.col : slicePos.col;
    CursorPos fullPos(slicePos.line + initialPos.line, fullCol);
    SimulationResult nvim = oracle->simulate(
        fullBuffer, fullPos.line, fullPos.col, seq.str());
    // After the slice deletion, the prefix of line "aaaaaaaa" (col 0) joins
    // the suffix of line "cccccccc" (cols 6+); surrounding lines untouched.
    Lines expected{"pre1", "pre2", "acc", "post1", "post2"};
    EXPECT_EQ(nvim.lines, expected)
        << "Sequence '" << seq.str() << "' from full-buffer pos " << fullPos
        << " escaped slice (boundary-violating motion in visual delete?)";
    EXPECT_EQ(nvim.mode, Mode::Normal)
        << "Sequence '" << seq.str() << "' did not return to Normal mode";
  });

  bool sawVisualDelete = false;
  for (CursorPos slicePos : res.startPositions()) {
    auto bucket = res.resultsAt(slicePos.line, slicePos.col);
    for (size_t i = 0; i < bucket.size(); i++) {
      const auto& seq = bucket[i].getSequence();
      if (seq.empty() || seq.view()[0] != 'v') continue;
      sawVisualDelete = true;

      int fullCol = slicePos.line == 0 ? slicePos.col + initialPos.col : slicePos.col;
      CursorPos fullPos(slicePos.line + initialPos.line, fullCol);
      SimulationResult nvim = oracle->simulate(
          fullBuffer, fullPos.line, fullPos.col, seq.str());
      CursorPos localGoal = res.goalPosAt(slicePos.line, slicePos.col, i);
      CursorPos fullGoal(localGoal.line + initialPos.line, localGoal.col);
      EXPECT_EQ(CursorPos(nvim.row, nvim.col), fullGoal)
          << "Sequence '" << seq.str() << "' recorded the wrong visual-delete cursor";

      // View parses it and feeds the tokens one at a time.
      auto tokens = parseSequence(seq.view());
      ASSERT_TRUE(tokens.has_value()) << formatSequenceParseError(tokens.error(), seq.view());
      vector<string> parts;
      for (const TaggedToken& token : *tokens) parts.emplace_back(token.token);
      EXPECT_EQ(parts | views::join | ranges::to<string>(), seq.str());
      EXPECT_EQ(tokens->front().kind, TokenKind::Visual) << seq.str();
      EXPECT_EQ(tokens->back().kind, TokenKind::Delete) << seq.str();
      SimulationResult stepped = oracle->simulateTokens(fullBuffer, fullPos.line, fullPos.col, parts);
      EXPECT_EQ(stepped.lines, nvim.lines) << seq.str();
      EXPECT_EQ(CursorPos(stepped.row, stepped.col), fullGoal) << seq.str();
    }
  }
  EXPECT_TRUE(sawVisualDelete);
}

}  // namespace
