# Count penalty

A count carries cognitive overhead as well as the effort of typing its digits.
One ladder, indexed by count, prices every counted command in the diff planner
and the searches. Composition prices physical keys again at joins, so
it must carry the count penalty from each sub-result separately.
[Penalty model](../../src/Optimizer/CountPenalty.cppm) · [Integration tests](../../tests/Unit/TransformOptimizer/CountPenaltyIntegrationTest.cpp)
