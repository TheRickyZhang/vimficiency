# Count penalty

A count carries cognitive overhead as well as the effort of typing its digits.
Piecewise-linear slopes let the diff planner price a counted chunk as a start
cost plus per-unit work. Composition prices physical keys again at joins, so
it must carry the count penalty from each sub-result separately.
[Penalty model](../../src/Optimizer/CountPenalty.cppm) · [Integration tests](../../tests/Unit/TransformOptimizer/CountPenaltyIntegrationTest.cpp)
