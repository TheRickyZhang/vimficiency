# Optimizer architecture and logic

Navigation searches over a fixed buffer. Transform changes text or mode within one edit region. Composition owns activation points in the intermediate buffer and decides how to reach and apply planned edits. This distinction matters when the command has a natural start outside the edited region, as with a join at the preceding line. [Composition design](composition-optimizer.md)

### A* vs Dijkstra Trade-off

Distance makes the search cheaper but can overestimate the true effort. The first goal popped can then be more expensive than a path still in the queue, and one transform start can crowd out the others. Setting the distance weight to zero orders by effort. Result limits, the state equivalence relation and pruning still affect which paths can be returned. [Transform weight measurements](transform-optimizer.md#distance-weight)

## Search Stats Policy

Benchmarks need aggregate counts on normal builds. A trace can allocate storage and copy command sequences on every expansion. Keep payload construction inside the tracking gate, including work that would otherwise happen during argument evaluation. [SearchStats](../../src/Optimizer/Search/SearchStats.cppm)

## State Equivalence Keys and the targetCol Omission

A short line can clamp the visible column while preserving the desired column for a later vertical move. Composition needs to distinguish those states. Transform's smaller visited and suffix keys rely on its search re-anchoring the cursor before that difference can affect the next action. A new vertical search arm or cached suffix must revisit the assumption in both keys. [TransformStateKey assumptions](../../src/Optimizer/TransformOptimizer/TransformState.cppm) · [Entry curswant tests](../../tests/Unit/TransformOptimizer/EntryCurswantTest.cpp)
