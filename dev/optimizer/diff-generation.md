# Diff generation and sequential application

### Why MyersDiff is non-default (diffAlgorithm=1)

Myers minimizes the number of changed characters. It can preserve a common substring even when traversing it and opening another edit would cost more than retyping it. The split heuristics see neither the session cursor nor the keyboard effort. Composition chooses how to carry out each edit after partitioning, so a poor partition can survive otherwise good search. [Myers separation rules](../diff-separation-rules.md)

The historical Myers-only processing-order flip can save movement when the cursor starts nearer the last edit. Before retiring this fallback, make order a composition search choice or show it no longer matters, and compare end-to-end costs to check which useful partitions the fallback still finds. [Plan-regret harness](../../tests/Debug/PlanRegret.cpp)

## VimDiff (diffAlgorithm=0)

A cross-line edit can start inside a word and end on a paragraph boundary. Working at character granularity lets command boundaries affect the price without restricting the possible partitions. The planner chooses a partition; downstream search prices the actual keys.

### Objective

A plan aligns the initial and goal text as kept runs interleaved with edits:

```
initial = K0 D1 K1 ... Dt Kt        (Di deleted)
goal    = K0 I1 K1 ... It Kt        (Ii inserted, Ki kept => byte-identical in both)
```

minimizing

```
sum delCost(Di) + sum insCost(Ii) + sum moveCost(interior Ki) + REGION_PENALTY * regions
```

Leading and trailing kept text are free in the model. Movement and deletion approximate command keystrokes plus a count penalty. Insertion uses per-key effort without bigrams. The region penalty represents the mental cost of making a separate edit. A change command can absorb insert entry. Two limitations matter when calibrating it: a linewise change can leave a trailing newline, and `cw` may leave trailing whitespace that `dw` would consume. [Planner cost model](../../src/Optimizer/DiffPlanner/PlannerCosts.cppm)

### Out/in DP

A cell records how much source has been consumed and goal text produced, in either Normal or Insert mode. Charging a region at the move leading to it (also at the first leading cell) dispenses with a separate region-start state. A deletion can land directly in Insert while typing its first goal byte, so waiving a change's entry cost requires no additional state. [DP transitions](../../src/Optimizer/DiffPlanner/VimDiff.cpp) · [Cost reconstruction tests](../../tests/Unit/DiffPlanner/VimDiffTest.cpp)

### Complexity

For an `n × m` block, one `O(n·m)` scan finds the longest matching run at each source start. Producing a move-cost row costs `O(run·mxcnt)`, where `mxcnt` caps command counts. One multi-source deletion sweep per goal column costs `O(n·mxcnt)`; individual typing steps take constant time. Each move pull can still walk its matching diagonal. Off the Myers alignment, repeated text can make it long. A seal adds a crossing sweep per trailing-diagonal start, about `O(margin·core)`. The working grids cost two 16-byte candidates per cell, plus the move table. [Solver](../../src/Optimizer/DiffPlanner/VimDiff.cpp)

Measured 2026-11-16 (Release, one machine) on the bench catalog, 31 captured
slow-fire sessions, 385 git revision pairs and synthetic edits of real code:
- the DP costs 60–140 ns per cell from 16k to 41M cells, so its scaling
  matches the formula. About 85% is the deletion sweep (50–115 ns per
  position, rising with block size); the per-cell relaxations are about 10 ns
- real blocks are small: a session's largest block has a median of 44 chars
  on the initial side, 134 at p90, 584 at most. The planner takes 0.5 ms at
  the median, 5 ms at p90 and 73 ms at worst on those sessions
- one-block rewrites: 800×800 chars 75 ms, 1600×1600 320 ms, 3200×3200 1.4 s
- two small edits far apart in a 23k-char buffer: 23 ms, 14 of them in the
  `CROSS` sweeps and 7 in sealing

Open, from those measurements:
- `MAX_PLANNER_CELLS` (100M) is untuned. At that rate it admits 10–15 s and
  3–4 GB before the sealed-partition fallback; 2–4M cells is 0.25–0.5 s
- one large contiguous edit is dominated by the Myers pass.
  `MyersDiff::tracePath` saves all of `V` (`2(N+M)+3` ints) every round, so
  its history is `O((N+M)·D)` in time and memory: deleting or pasting 100
  lines in a 19k-char buffer spends 0.4 s and about 1 GB there, against
  30 ms in the DP. Saving only diagonals `[-d-1, d+1]`, the ones the
  traceback reads, measured 406 → 45 ms

Why a sweep and not a per-cell running min: a running min extends a span one
unit at a time, which assumes extending only ever adds cost. Deletion and
movement break that — once a span grows to enclose a whole line or paragraph,
one `{k}dd`/`dap`/`}` replaces everything inside it, so a longer span can be
*cheaper* than its pieces. A span's cost therefore cannot be built up
incrementally; each start needs its own pass, and the sweep keeps that
affordable by pricing every end of one start in a single `O(n·mxcnt)` walk.

Why deletions are not a `del[pi][i]` table walked per cell, the way moves are:
the move walk stops at the first unmatched char and a delete walk cannot, so
it is `O(n)` per cell and its table is `n²` however little is typed. Plan
costs are identical and the walk measured slower at every realistic block
size (`dev/decisions.md`).

### Tiled command-cost oracle (delete + movement)

A partial line can end cheaply with `D`, `d0` or `$`. Omitting those alternatives made slicing a line cost more as its length grew and biased PlanRegret toward larger regions. Word runs are span-local so removing the middle of a long word need not cost one operation per character. This also underprices some prefix deletions that a real `de` cannot make. Counted movement keeps a gap between regions inexpensive enough to compete with retyping. The planner shares the downstream count cap so that it prices counts the search can actually emit. [Tiling costs](../../src/Optimizer/DiffPlanner/PlannerCosts.cppm) · [Cost cases](../../tests/Unit/DiffPlanner/PlannerCostsTest.cpp)

### Sealing matched runs

A seal commits to preserving a core of a Myers-matched run. Parts of the run near either edge stay available for editing, since a larger edit can be cheaper than an exact cut.

**Margins.** A boundary at depth `d` into a run retypes the `d` matched chars
(they must reappear in the goal), costing `ins(d)`. It can save at most the
per-edge structural slack plus the move over the slid-over chars (exact from an
edge sweep; the right edge adds the cost of stopping that sweep's tiling
early). The slack — `TilingCost::stopSlack`/`startSlack` — is the computed
worst extra cost of ending/starting a delete tiling exactly at the edge
instead of crossing it:
- a counted chunk pays its split gap (read from the pen tables)
- `{k}dd` the split gap plus a cover bound of the edge's partial line
- `{k}dap` additionally a counted `dd` within the paragraph
- `D`/`d0` the cover alone

Retype grows ~one keystroke per char while the slack is fixed per edge, so the
scan crosses over quickly. On wide lines the slack honestly grows with that
line's cover cost (running through to the line end with `D` is genuinely
tempting there), and the margin widens to match — no constant bounds it, which
is why the old hand-picked `MATCH_MARGIN = 8` was unsound. The margin chars
stay in the adjacent block; the core between the margins is the seal.

**Slid edges.** Myers reports a deletion as far right as it goes, so deleting a
line that shares a prefix with its neighbour shows up as an edit starting
mid-line, with the natural `dd` lying inside the run before it. The run's right
edge is therefore taken where the edit could start: back by the length the next
run's diagonal also matches (`initial[a-1-k] == goal[b-1-k]`).

**Gate.** Seal the core iff

```
type(core) > move(core) + REGION_PENALTY + entry + <Esc> + stopSlack + startSlack
```

Keeping the core costs the move plus the extra region it creates. The full
round trip stays the worst case under the change merge: the text
right of the core may be a pure insertion, which nothing merges with.

Crossing a seal is still one move. `CROSS` transitions connect the previous
block's trailing matched diagonal to the next block's leading one, each priced
by one raw sweep across the core, so a region-to-region move costs exactly what
a single `move` query over the whole gap would. No deletion crosses a seal
(deleting the core means retyping it, which the gate excluded), so deletion
sweeps are block-local.

Validation history:
- the derivation was validated before the char-level baseline was retired
  (2026-08-30): a collapse-vs-dense A/B over 11.9k adversarial cases — small
  alphabets, mutations, wide lines (the `D`-through shape a fixed margin
  mispriced), tall paragraphs — with zero plan-1 cost mismatches
- the move from collapsed cells to seals (2026-08-31) kept every plan-1 cost on
  the corpus
- a sealed-vs-unsealed A/B (2026-11-15) showed sealing is not exact and added
  slid edges; see *Seal exactness and margin size*

### Seal exactness and margin size (open)

Findings from comparing the sealed planner against one unsealed block (the
true optimum under the cost model), 1,500 cases per corpus, about 12k in all.
The corpora were code (word, line, mixed edits), prose, wide lines, tall
paragraphs, junk text (punctuation, indent runs, blank lines), and the
composition catalog.

**Sealing is not exact.** Cases costing more than the unsealed DP:

| Rule | Worse cases | Worst excess | DP cells |
|---|---|---|---|
| Myers edges (before) | 137 | 10.2 | 1.00x |
| Slid edges (current) | 27 | 10.2 | 1.01–1.22x |
| Slid + depth-dependent delete slack, same seals | 27 | 10.2 | 0.81–1.03x |
| Same, seals re-decided on the smaller margins | 31 | 10.2 | 0.66–0.90x |

The misses fall into three classes:
- **Sliders** (fixed): Myers places a deletion as far right as it goes, so the
  cheap `dd` lies inside the preceding run. Word-only edits never hit this;
  line edits hit it in about 4% of cases.
- **Alternate alignments** (open): with duplicated lines or blocks, a
  non-Myers pairing saves about one region (excess 1–3, one outlier at 10.2).
  Sealing commits to the Myers pairing, so no margin rule recovers these.
- **Margin too small** (must stay zero): none in 4.8k cases (600 per corpus)
  against an unsealed DP allowed to keep only Myers pairs plus the slid pairs;
  Myers edges missed 51 there and none with Myers pairs alone. The
  depth-dependent variants passed too, so this shows plan-level rarity and
  does not replace the bounds below.

**Margins look loose but are not safely shrinkable.** Mean margin is 17–26
chars per edge with about 0.1 used on average (max used 34), and no run under
roughly 47–69 chars seals. Two things blocked a smaller margin:
- depth-dependent slack — applying the `{k}dd`/`D` terms only once the margin
  reaches the edge's line end, and `{k}dap` only at the paragraph end — passed
  a small sample but fails the cut bound on long whitespace runs (41 of 18.7M
  span triples, worst 1.7), and four more cases went inexact
- larger sealed cores expose more alternate-alignment misses, so some of the
  apparent looseness is covering for the Myers commitment

**Bounds checked exhaustively on junk text** (split cost against whole cost):
- delete `stopSlack`/`startSlack`: hold (0 violations)
- move `stopSlack`: 131 violations, worst 0.9; move `startSlack`: 8, worst 0.7
- the right margin's move saving: 32 of 229M, worst 0.7
- tilings are not subadditive (delete worst 0.7, move 1.7), from the
  begin-clamp privileges; adding one `maxChunkGap` restores the move bound

The move-side violations are below one keystroke and showed no plan-level
miss, so they are recorded, not patched.

Open questions:
- whether the slide should be `max(0, slide - min(|deleted|, |inserted|))`:
  for a replace, the common suffix inside the diff itself does not reach the
  run, so the current scan over-shrinks (safe, costs cells)
- sealing on an alignment that is not Myers-specific, or keeping duplicated
  blocks unsealed, for the alternate-alignment class
- a sound depth-dependent slack: the counterexamples are all whitespace runs,
  where no cheap move chunk exists
- a dominance argument that restricts competitors to plans that could be
  optimal, which is what a materially lower gate threshold needs

The harness needed a mode switch inside `sealMatchedRuns` (unsealed, per-rule
variants), so it was not kept. Rebuilding it means a `tests/Debug` test that
runs the DP on a single `{0, N, 0, M}` block and compares plan-1 cost. The
restricted check additionally limits the DP's `matches` to the allowed pairs.

### Diff-bound via seals

Earlier versions kept one grid over the whole buffer and paid an `O(N)` raw
walk per column, because a tiling of a span crossing a kept run can place
counted-command boundaries inside the run. Three attempts at an `O(1)`
cross-run oracle were all inexact.

Seals dissolve the tension without one:
- no deletion is allowed to cross a sealed core, so no sweep ever needs to, and
  each block's sweeps stay within its own raw span
- the only raw walks over a core are the per-seal `CROSS` sweeps, one per
  trailing-diagonal start
- runs that fail the gate are short (retyping them is competitive) and simply
  stay inside their block as characters

### Validation

Use the fixed-seed plan cost and span export for before/after comparisons when changing the solver. For calibration, compare actual Composition effort on the VimDiff and Myers partitions through the forced-plan input. Cost parity with an independent repricing of the winning path checks the solver; regret against another real partition checks the usefulness of the objective. [Cost corpus](../../tests/Debug/VimDiffCostCorpus.cpp) · [Plan regret](../../tests/Debug/PlanRegret.cpp) · [Planner tests](../../tests/Unit/DiffPlanner/VimDiffTest.cpp)

On 2026-11-13 the region penalty with its fewer-moves tie break cut inversions from 13 to 5 over 96 fixed PlanRegret cases. Without the newline rule the same penalty produced 59 inversions by favoring regions that deleted and retyped their trailing newline.

Removed on 2026-11-02 to keep the planner simple until a measured need
returns: K-best plans (`maxPlans`), the bigram-exact typing model and its
seam correction in sealing. Deliberately not modeled yet: dot-repeat credit
for identical repeated regions. Composition itself does not exploit `.` across
planned edits yet, so a planner that predicted dot savings would prefer
partitions whose savings downstream never realizes; add it downstream-first,
then predict it here.

## The Sequential Application Problem

A newline changed to a space moves later text to a different row even though the byte count stays the same. Map the planned edit against the current intermediate buffer before using either the cursor distance or surrounding delimiters. Building the fenceposts already provides that buffer. [OriginalDiffMapper regressions](../../tests/Unit/DiffPlanner/DiffStateTest.cpp)

The original profiling estimate put position adjustment below 1% of construction cost, with transform search around 95%, diff generation around 3%, and delimiter context around 1%.
