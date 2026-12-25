# Previous error patterns

## Vim simulation

Many failures appeared only in a second command. A lone vertical motion could land at the expected column with the wrong desired column. A later vertical move exposed it after `$`, and a later linewise delete exposed it after `k`. A buffer reduced to an empty line still has a cursor position. A removed line at the end of a slice can have a real successor outside that slice. Preserve the full-buffer context and compare both the text and the cursor through the following command. [Oracle properties](../../tests/Property/Primitives) · [Entry curswant regressions](../../tests/Unit/TransformOptimizer/EntryCurswantTest.cpp)

A standalone motion, a delete and a change on the same motion can cover different text. The old `dw`→`cw` conversion lost trailing whitespace. A `dj`→`cj` conversion miscounted lines because a change preserves an insert line. Converting singleton `dd` into `cc` counted the artificial empty line twice and emitted a stray `<Del>`. A protected prefix could make clipped indentation look like the start of a `daw` target. Join regressions included trailing whitespace and a cursor past the end of a line after joining to empty text. The earlier autoindent gap for `cc` and `A<CR>` has regression coverage. [Transform regressions](../../tests/Unit/TransformOptimizer/RegressionTests.cpp) · [Autoindent](../../tests/Unit/TransformOptimizer/AutoindentManualTest.cpp) · [Boundary properties](../../tests/Property/TransformExplorerBoundaries.cpp)

## calculateLinesAfterDiffs

Three coordinate errors looked alike in the output. The first implementation computed sequential offsets but returned the unchanged input. Another version relocated the beginning of a replacement before testing whether its endpoints were equal. Inserting “Dry-brined ” before replacing “pretty nice” made the two different coordinate systems coincide because both strings were 11 characters. The third version skipped relocation at a zero net offset. Replacing a newline with a space preserved character count but changed the coordinates of every later line. Test both content and line structure after each diff. [Diff state](../../src/Optimizer/DiffPlanner/DiffState.cpp) · [Sequential diff properties](../../tests/Property/DiffStateProperty.cpp)

## Search and Explore

A target interval, a navigable slice and the solved edit starts answer different questions. Using the target as the slice boundary made `$` and `0` stop at edit edges. Treating every target position as an executable start stranded both Composition and Explore in holes left by the limited Transform budget. The old whole-buffer fallback hid one of these dead ends. Empty lines still require one indexed start. [Composition motion search](../../src/Optimizer/CompositionOptimizer/CompositionMotionSearch.cpp) · [Explore recommendations](../../tests/Unit/Explore/RecommendationTest.cpp)

Several paths produced the correct text with an unusable exit or entry cursor. Replacing the differing characters in `ffb`→`cbb` ends before the common suffix, which the next planned move may count in the landing. Filtering all clamped entry columns dropped valid `jdd` and `jx`, while a visual delete with a vertical move depends on its entry curswant. Centralizing protected-region escapes also removed several inconsistent copies of entry checks. [Goal position tests](../../tests/Unit/CompositionOptimizer/GoalPosTest.cpp) · [Entry curswant tests](../../tests/Unit/TransformOptimizer/EntryCurswantTest.cpp)

Caching the first generated goal suffix made a later start reuse an expensive completion even when a cheaper goal popped first. Replay-only tests passed because both answers were valid. [Transform optimizer](../optimizer/transform-optimizer.md)

An undo checkpoint after the delete prefix in `w x i m <Esc>` split one user change in two. Lua batch runs also exposed old helpers holding a previous Explore registry and native configuration surviving a module reset. [Explore restore tests](../../tests/lua/explore/flow_restore.lua) · [Lua runner](../../tests/lua/runner.lua)

## Benchmark and search evidence

The benchmark once reported zero results despite finding 5–10 per run because it read the vector size after moving the vector. Another counter retained only the last iteration before Google Benchmark divided by the iteration count. The multiline edit benchmark indexed a shrinking goal using the original buffer's bounds. [Benchmark counter accumulation](../../tests/Benchmarks/BenchUtils.cppm) · [Composition benchmark](../../tests/Benchmarks/CompositionOptimizerBench.cpp)

Before the content hash, the Transform visited key copied about 300 bytes for a ten-line edit at least twice per state, producing megabytes of copies per search. Hashing only the first line and line count also caused many full-buffer comparisons. The original 64-bit hash-only trade-off estimated a per-search collision probability on the order of 10⁻¹² for 10,000 states, assuming approximately uniform hashes. A visited-key collision can prune a better path. [Transform state key](../../src/Optimizer/TransformOptimizer/TransformState.cppm) · [Suffix cache](../../src/Optimizer/TransformOptimizer/SuffixCache.cppm)
