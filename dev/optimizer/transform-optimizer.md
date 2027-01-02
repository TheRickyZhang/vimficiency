# TransformOptimizer

Within a replacement, saving Insert entry for the final deletion allows the change form to absorb an extra key. Without an estimate of the unavoidable typing, the finished answer can wait behind every unfinished state within that cost. Pure deletion needs no conversion, but its per-result cursor matters to the next edit.

## Multi-source Handling

Independent starts let Composition choose how to enter an edit. If one start has no solution it can consume much of the work budget. A 13-position region reached 33k explored nodes this way. On generated multiline deletions a work factor of 4 lost no results and 3 did. The default of 8 used about 5% more nodes than 4. These measurements motivated a cutoff relative to the hardest solved start.

## Distance Weight

`TransformOptimizerParams` replaces the shared `distanceWeight` default of 1 with 0.35. Clearing a character costs well under one unit of effort, so at weight 1 a finished answer pops before cheaper paths that are one command short. A four-line delete returned `4dd` (5.5 on `qwerty`) and never reached `dj.` (3.8).

On the user's history (`HeuristicShapes.Policy`, `uniform` / `qwerty`), with loss as mean effort above the best known answer per edit:

| Weight | Loss | ms per edit | Slowest edit (ms) |
|---|---|---|---|
| 1 | 0.275 / 0.238 | 0.7 / 0.6 | 63 / 62 |
| 0.35 | 0.135 / 0.094 | 1.1 / 1.7 | 80 / 334 |
| 0.12 | 0.079 / 0.049 | 6.0 / 5.3 | 577 / 553 |

The step to 0.35 costs 6–18 ms of search per unit of effort saved; the next step, to 0.25, costs about 35. The extra search sits in multi-line regions that begin and end mid-line, and most other edits would still gain from a lighter weight.

Measured and not adopted:
- A weight per size band: no gain on held-out edits.
- Concave shapes (`colExponent` or `breakExponent` below 1): more nodes for the same answers.
- A lighter weight for regions starting at column 0: it holds out, but only as a stand-in for "the light search is cheap here".
- Another `breakCost`: 1.2 to 2 are indistinguishable, and loss rises just above 2.
- Not built: try a lighter weight first and rerun at 0.35 when it exceeds a node budget. Simulated, 0.18 under a 5k-node budget gives 0.080 / 0.059 loss at 2.3 / 3.6 ms per edit, against 1.0 / 1.7 ms for 0.35 in that run.

## State Hashing (CostMap Keys)

Full buffer copies in the visited map would grow with every deletion and join. Keeping a content hash and line count trades memory and equality-check cost for collision risk. The original estimate of about 5×10⁻¹² collisions per search at 10⁴ states assumes uniformly random 64-bit hashes. A collision in the visited map can prune a useful path. The suffix cache also reuses the hash, so its lookup depends on the same identity assumption. [State keys](../../src/Optimizer/TransformOptimizer/TransformState.cppm)

Admitting every equal-cost arrival would expand combinations of `x`, `X` and dot at successive depths. A start can retain only a limited number of distinct results, which motivates capping equal-cost arrivals.

## Entry Curswant

A start is searched with desired column equal to the visible column, but navigation may enter it after clamping on a short line. Transform conservatively requires an exact column when a fixed landing cannot follow the entry's desired column or when a cached completion depends on a prefix with that requirement. This can exclude a usable start. [Entry curswant cases](../../tests/Unit/TransformOptimizer/EntryCurswantTest.cpp)

## Suffix Cache

A state keeps the first suffix cached for it, so the walk waits until the search has ranked the goal first. Goals are generated in exploration order: filling at generation leaves each state with whichever completion its expansion tried first, and every later start that hits the state inherits it.

On the user's history at `distanceWeight` 1, filling at pop instead of at generation cut mean effort above the best known answer from 0.36 to 0.29 per edit (`uniform`) and from 0.37 to 0.25 (`qwerty`), for 1% more nodes. On edits that type, starts answered exactly as a search without the cache answers them rose from 79–92% to 97–99%.

### Path-walking cost model

The path chain shares predecessors across branches and releases unused steps when the last reference dies. The trade-off is an allocation and a small amount of metadata per successor, including losing successors. Only a popped goal needs the full walk. Replaying its generated text would interpret command semantics a second time when the structured search has already computed the necessary states.

The cache shares suffixes across starts. A suffix whose first dot depends on the preceding edit needs an explicit spelling for callers with another dot context. [Dot-context property test](../../tests/Property/Verify_TransformOptimizerResults.cpp)

### Hits record early

A hit records a result when the prefix state pops, which is on the prefix's cost and not the completion's. That early result is load-bearing: it is what lets the per-start work cutoff close the other starts, and queueing completions at full cost instead made a four-line change exhaust `maxNodesPopped` with no results.

The hit is therefore only a trigger. `cheapestQueuedGoalByStart` holds the cheapest goal state already queued for each start, and a hit records that goal instead when it beats the cached completion. Without it, a chain of cheap deletions reached a cached suffix first and `x...ceomega<Esc>` beat the queued `Comega<Esc>`.

## Boundary Shift Handling

Precomputed per-line base indices allow a constant-time lookup while accounting for the first line's prefix. A full table for every source line and column would require more storage. [Result lookup](../../src/Optimizer/TransformOptimizer/TransformResult.cppm)

## From the last delete to typing

The last delete usually becomes a change, but the change does not always leave the same text. `cw` keeps the blanks that `dw` deletes, and `cc` keeps the line and its indent. So each last delete offers every form that works and only the cheapest under the user's keyboard is queued:

- the change form, with `<BS>` or `<Del>` to join leftover lines (`cc<BS>`)
- the delete itself plus the cheapest way into Insert (`dwi`, `ddA`, `ddI`)
- `cw` with `<Del>` for the blanks
- `ddO` or `ddo` once every line of the edit is gone, typed after the indent copied from the neighbouring line

A whole-line change is checked on the line it keeps, not on where the delete would leave the cursor: that is often outside the edit. `Xi` and `i<BS>` start just after the edit, where Transform has no start, so composition offers them. Interactive Explore needs the individual executable action before it can observe progress and suggest the remaining insertion. [Change conversion](../../src/Optimizer/TransformOptimizer/ChangeGoalHandler.cpp) · [Forced choices](../../tests/Unit/TransformOptimizer/LastDeleteTest.cpp) · [Frontier cases](../../tests/Unit/Explore/RecommendationTest.cpp)

## Autoindent Handling

The replacement begins with the indentation Neovim has already supplied. A backspace can skip a full shiftwidth, so restoring a shorter indent depends on its display column as well as its bytes. The shared typing builder compares reachable backspace steps with clearing and retyping. [Autoindent replay](../../tests/Unit/TransformOptimizer/AutoindentManualTest.cpp) · [Indentation boundaries](../../tests/Unit/Misc/IndentationTest.cpp)
