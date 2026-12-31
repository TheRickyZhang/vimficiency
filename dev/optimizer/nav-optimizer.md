# Navigation search

The estimate is `log2(1 + lines) + colWeight * log2(1 + cols)`, and composition uses the same one between edits. True effort is nearly flat in distance, because one key can cross any distance. Linear distance favored counted vertical motions even when another sequence cost less.

`cols` wraps around: it is the smallest of the straight gap and the two gaps through the ends of the lines. Without it, `}b` lost to `9j`, since `}` lands at column 0 one key before the target at the end of the previous line. Wrapping won for every shape tried, so it is not a setting.

`distanceShape` selects the curve, since none won everywhere: `d^0.35` was better on long moves and `log2` under `qwerty` costs. Comparing shapes is only fair at equal work, so retune `distanceWeight` with each. [Heuristic](../../src/Optimizer/NavOptimizer/NavHeuristic.cppm) · [Regression tests](../../tests/Unit/NavOptimizer/HeuristicTest.cpp)
