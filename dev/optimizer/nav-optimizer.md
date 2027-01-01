# Navigation search

The estimate is `sqrt(lines) + colWeight * sqrt(cols)`, and composition uses the same one between edits. True effort is nearly flat in distance, because one key can cross any distance. Linear distance favored counted vertical motions even when another sequence cost less.

`colWeight` 0.5 beat 0.75 on recorded moves and edits at equal work, and 0.25 was no better. Moves default to `distanceWeight` 0.9, where the gain per extra node levels off. Composition keeps 1 for the moves between edits, where lower weights were not measured.

`cols` wraps around: it is the smallest of the straight gap and the two gaps through the ends of the lines. Without it, column 0 looks far from a target at the end of the previous line, though `b` reaches it in one key. Wrapping won for every shape tried, so it is not a setting.

`distanceShape` selects the curve, since the curved ones are close at equal work. On recorded history `log2` matched `sqrt` on most moves, but it is so flat past 100 lines that a `qwerty` search could reach the node cap without an answer. Comparing shapes is only fair at equal work, so retune `distanceWeight` with each. [Heuristic](../../src/Optimizer/NavOptimizer/NavHeuristic.cppm) · [Regression tests](../../tests/Unit/NavOptimizer/HeuristicTest.cpp)
