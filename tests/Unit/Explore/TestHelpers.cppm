module;
#include <gtest/gtest.h>

export module vf.tests.Unit.Explore.TestHelpers;

import std.compat;
export import vf.Boundary.NavBoundary;
export import vf.Effort.RunningEffort;
export import vf.Explore.Explore;
export import vf.Interpreter.SequenceParser;
export import vf.Keyboard.Config;
export import vf.Optimizer.Analyze;
export import vf.Optimizer.CompositionOptimizer.CompositionOptimizerParams;
export import vf.Optimizer.NavOptimizer.NavOptimizer;
export import vf.Optimizer.NavOptimizer.NavRangeConversion;
export import vf.Optimizer.OptimizerParamOverrides;
export import vf.Optimizer.Result;
export import vf.Optimizer.CompositionOptimizer.TransformFrontier;
import vf.tests.Utils.NeovimOracle;
export import vf.Types.CursorPos;
export import vf.Types.Lines;
export import vf.Types.NavContext;

export {

inline Explore::Outcome runInNeovim(Explore::View& view, std::string_view keys,
                                    std::string_view indentOptions = {}) {
  static NeovimOracle oracle;
  const auto& state = view.state();
  const auto live = oracle.simulate(state.lines, state.cursor.line, state.cursor.col,
                                    std::string(keys), indentOptions, true);
  return view.acceptSnapshot(live.lines, {live.row, live.col}, keys, live.mode == Mode::Insert);
}

inline Explore::View openExploreView(Explore::PlanInputs inputs, CompositionOptimizerParams params = {}) {
  Explore::PlanRequest request{std::make_shared<const Explore::PlanInputs>(std::move(inputs)), std::move(params)};
  auto trace = request.compute(SearchControl::NEVER_STOP);
  return Explore::View(std::move(request), std::move(trace));
}

class ExploreViewTest : public ::testing::Test {
protected:
  Config config = Config::uniform();
  NavContext navContext{24, 12};

  Explore::View makeView(Lines initial, CursorPos initialPos, Lines goal,
                         CursorPos goalPos, CompositionOptimizerParams params = {}) {
    NavBoundary boundary = sliceBoundary(
        initial,
        /*hasLinesAbove=*/false,
        /*hasLinesBelow=*/false);
    return openExploreView({std::move(initial), initialPos, std::move(goal), goalPos,
                            std::move(boundary), navContext, config, ""}, std::move(params));
  }

  Explore::View makeViewWithBoundary(Lines initial, CursorPos initialPos, Lines goal,
                                     CursorPos goalPos, CursorPos boundaryBegin,
                                     CursorPos boundaryEnd) {
    NavBoundary boundary(initial, boundaryBegin, boundaryEnd,
                         /*hasLinesAbove=*/false,
                         /*hasLinesBelow=*/false);
    return openExploreView({std::move(initial), initialPos, std::move(goal), goalPos,
                            std::move(boundary), navContext, config, ""});
  }
};

}  // export
