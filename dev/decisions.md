# Design Decisions


## Format conventions
- C++ constants use `SCREAMING_SNAKE_CASE`, not `k`-prefixed names — because the existing codebase (`LEVEL_COUNT`, `DEBUG_ENABLED`, `INF`, `LINE_OUTSIDE_BOUNDARY`) already uses it, and one style is better than two.
- Don't `static_cast<size_t>` for indexing into `std::vector`/`std::array` — implicit `int → size_t` is fine, casts add noise without safety. Use `int` for sizes/indices throughout.
- Default to no comments. Only add when the *why* is non-obvious (hidden invariant, workaround, surprising behavior). No headers, no narration, no restating function names.

## Diagnostic text

Empty insert or delete sides stay visible in approval output so reviewers can recognize a one-sided edit. PrettyText belongs below the Interpreter because VimDiff also displays whitespace. The tag distinguishes rendered output from buffer text. [Approval fixtures](../tests/Approval/fixtures) · [Formatting](../src/Utils/PrettyText.cppm)

## Operator replay

A join group starts at column zero. A bare vertical motion preserves the previous desired column and can invalidate the simulated join. Sentence endpoints at a slice boundary can depend on hidden context. Omitting an ambiguous candidate preserves replay in the parent buffer. [Join cases](../tests/Unit/CompositionOptimizer/JoinLinesManualTest.cpp) · [Boundary properties](../tests/Property/TransformExplorerBoundaries.cpp)

Linewise promotion has two sources of desired-column state. An exclusive motion can establish a new endpoint before deletion. A blank-result cleanup may retain the cursor's original target. The replay properties check the resulting cursor as well as the text. [Word operators](../tests/Property/Primitives/Verify_WordOperator.cpp) · [Sentence commands](../tests/Property/Primitives/Verify_SentenceCommands.cpp)

## J/gJ comment-leader stripping (deferred)

- Both build profiles model joins with an empty `comments` option. `NeovimOracle` sets `comments=` to match.
- On Neovim 0.12.6 and 0.13.0-dev-2206+gffbd283ed5 (`--headless -u NONE -i NONE -n`, `nojoinspaces`, `comments=b:#`), joining `# alpha` and `# beta` with `formatoptions=j` produced `# alpha beta` for both `J` and `gJ`. With `formatoptions=`, the results were `# alpha # beta` and `# alpha# beta`, respectively.
- Revisit if captured sessions show this difference affecting recommendations. A faithful port would capture buffer-local `comments` and `formatoptions` and use the matching editor's C join logic, which checks the preceding line's comment context before stripping a leader.

## Replay and join planning

Keeping a repeat's base and count together avoids reparsing formatted text and lets replay carry Insert input through Escape. A join group's spacing is selected against its target. Hardcoding a space previously forced another edit for a pure newline deletion. [Dot-repeat properties](../tests/Property/Primitives/Verify_DotRepeat.cpp) · [Join regressions](../tests/Unit/CompositionOptimizer/JoinLinesManualTest.cpp)

## Benchmark comparability

A local push hook missed web merges. Reconstructing results from tree hashes missed docs-only commits and mixed commit dates. Using one runner on main keeps the hardware consistent across the chart. [Benchmark operations](ci-and-benchmarks.md)

## Key notation

Buffer text already has Line and Lines types. Adding a notation wrapper would have touched roughly 67 test sites and every notation-producing helper. Reconsider a distinct type when another category of raw string reaches those interfaces. [Key normalization](lua/key-normalization.md)

## Concolic testing (deferred)

Prioritize branch audits. Revisit concolic testing when an important branch stays uncovered after a focused FuzzTest run and the inputs needed to reach it are difficult to construct directly.

In the `gj` tab-landing pilot, the solver reached all six midpoint cases in six executions. FuzzTest reached all six within one second on each of three seeds. The retained Neovim regression catches an off-by-one change in either screen row comparison. [Screen-motion regression](../tests/Unit/Commands/ScreenMotionTest.cpp)

## Property/safety suites are not timed on the dashboard (coverage, not duration)
- The test-timing dashboard charts **Unit + Approval** wall-time per commit; **Property + Safety are shown as coverage** (suite/case listing + counts), never as a duration trend.
- Why: property/safety run FuzzTest in unit mode, whose wall-time is dominated by fixed per-test overhead, not real work, so a duration trend is pure noise. A *meaningful* signal would require the hardcoded 10000-iteration cap (fixed seed, coverage-free generation — see below) which is minutes-slow per commit, or a source patch to dial the count down. Optimizer performance is already tracked by the dedicated `EditOpt`/`MotionOpt`/`CompositionOpt` benchmarks, so a property-timing chart would at best duplicate and at worst mislead.
- Note for future iterations (so this isn't relitigated): FuzzTest unit mode (`runtime.cc` `RunInUnitTestMode`) DOES honor `FUZZTEST_FUZZ_FOR` and loops `min(10000 iterations, duration)`; generation is pure seeded-PRNG mutation with **no** coverage feedback, so a fixed seed + a duration long enough to hit the 10000 cap yields an identical, workload-stable run across commits. It's just too slow per-commit to be worth charting. `FUZZTEST_MAX_FUZZING_RUNS` is ignored in unit mode (fuzzing-path only); `--fuzz` campaign mode needs sancov instrumentation the normal test build lacks (it aborts).

## FuzzTest unit-mode watchdog patched out via `PATCH_COMMAND`
- We carry `tests/patches/fuzztest-watchdog.patch` applied to fetched FuzzTest (`tests/CMakeLists.txt` `FetchContent_Declare(fuzztest ...)`), pinned to `GIT_TAG 2026-02-19`.
- Why: FuzzTest's unit-mode watchdog (`runtime.cc` `Runtime::Watchdog`) polls with `absl::SleepFor(absl::Seconds(1))`, and `~Watchdog` *joins* that sleeping thread — so every unit-mode test blocks up to ~1s at teardown. Measured: with the generated loop fully disabled (`FUZZTEST_FUZZ_FOR=0`, zero iterations) the property binary took **38.72s/38 = 1.019s/case** and safety **6.01s/6 = 1.002s/case**. It is unconditional (`CreateWatchdog()` always returns a real watchdog unless compiled with Centipede). This floor was also why `FUZZTEST_FUZZ_FOR` couldn't shorten runs below ~1s.
- The patch replaces the single 1s sleep with a poll of `stop_requested_` in 10ms steps, preserving the ~1s `CheckWatchdogLimits` cadence (the real per-test timeout guard) while letting `join()` return in ~10ms. After the patch: property full `FUZZ_FOR=0` dropped 38.72s → **1.15s**, safety 6.01s → **0.075s**, and `FUZZ_FOR` became a real two-way knob (0.1s→0.128s, 0.5s→0.551s). All 44 property+safety tests still pass.
- `PATCH_COMMAND` is idempotent (`git apply -R --check … || git apply …`) since the build dir persists across configures. Trip wire: re-time the property binary at `FUZZTEST_FUZZ_FOR=0` — must be ~1s total, not ~38s. Revisit the patch on any FuzzTest `GIT_TAG` bump (context lines may shift).

## Scroll commands: search `<C-d>`/`<C-u>` (oracle-exact), exclude `<C-f>`/`<C-b>` (viewport-dependent)
- The NavOptimizer search emits only `<C-d>`/`<C-u>` (`MovementToSpec.cpp` `SCROLL_MOTIONS`). Their cursor lands at `min/max(cursor ± 'scroll', buffer-edge)` — a fixed offset independent of the window's topline — so they match Vim exactly. `Verify_ScrollMotions.cpp` oracle-fuzzes them (small buffers, counts, varying scroll) and passes.
- Full-page scroll places the cursor relative to the window's **topline**, which the search model omits. The interpreter approximates `<C-f>`/`<C-b>` by a clamped jump of about one window height. Search excludes both commands. View shows the observed cursor for captured scrolls.
- Why not model topline to make all four exact: `line('w0')` is already captured in Lua (`util.lua`) but intentionally not plumbed to `NavContext` (its `topRow`/`bottomRow` fields stay commented out). A nowrap topline port (`onepage`/`halfpage`/`update_topline`) is tractable, but Neovim's default `'wrap'` makes scroll operate on *screen* lines, requiring window width + `plines_win` (tabs, double-width, number/sign/fold columns) — effectively Vim's display engine, which contradicts the minimal-state design. Scroll suggestions are also low-value (any vertical jump has a view-independent alternative like `NG`/`Nj`), so the cost/benefit didn't justify it.
- Oracle harness: `NeovimOracle::simulateScroll` sets window-local `'scroll'` (clamped to height in the lua) for one call; `windowHeight()` queries the real height. Headless nvim **can't resize its sole window** (`nvim_win_set_height` is a no-op there), so the property test uses the fixed headless height and mirrors it into `NavContext` rather than varying it. Trip wire: `Verify_ScrollMotions.ScrollMotionsMatchOracle`.
- Migration note: this replaced the hand-written `CountedMiscMotions`/`ScrollMotions` unit tests (removed). `EXPLORABLE_MOTIONS` was found to be vestigial for search (only feeds `ALL_MOTIONS` parsing); doc corrected in `dev/core/keyboard.md`.

## Directional pruning is not optional (2026-12-31)
- Outside the goal range, navigation search only tries standard motions that head toward the goal. The `useDirectionalPruning` parameter that turned this off was removed.
- Turning it off on recorded history showed two kinds of missed path. One was worth having: `jb` and `ke` reach either end of a line from the line past it. The search now tries one `j` or `k` past the goal's line.
- The other was a small step the wrong way that lines up a later `<C-d>` or `<C-u>`. It explained most of what was left on recorded session edits under uniform costs, but nobody can plan scroll landings in advance, so finding it does not improve a suggestion.
- With that step added, searching without pruning made QWERTY journal moves 0.13% cheaper for 37% more states. Session moves did not change.
- Letting `$` and `0` through the pruning, and trying counted words from lines other than the goal's, were measured and rejected. The gains were about 0.1% or less, mostly from answers such as `8B` across lines.
- To question this again, build both versions and compare them with `vimfy_quality`. [Explorer](../src/Optimizer/NavOptimizer/NavExplorer.cppm) · [Regression test](../tests/Unit/NavOptimizer/ManualTest.cpp)

## Planner trade-offs

A constant collapse margin underpriced structural edits on wide lines. An early comparison against dense search found no plan-cost mismatches in 11,900 cases. That comparison harness has since been removed. The current seal checks carry candidate-specific assumptions and known counterexamples. [Seal evidence and limitations](optimizer/diff-generation.md)

A 2026-11-16 comparison of about 500 inputs found identical costs for a precomputed deletion table and a per-column sweep. Walking the table was up to 7× slower on commit-sized changes and up to 17× slower on single-block rewrites. Its best case was a block with little to delete, by at most 30%. Move rows trimmed to the longest matching run cut total catalog time by 23%. A simpler row bound left balanced blocks untouched.

The planner and search share a count cap so the planner can price commands the search can emit. Production only consumed the first plan. Removing K-best storage and simplifying typing costs moved partitions only at exact ties on the 3,341-line corpus and approval cases at the time. A separate 3,325-line comparison recorded matching first-plan costs after splitting sealed runs and a benchmark change from 292 to 14 ms. [Planner decisions and measurements](optimizer/diff-generation.md)

## Algorithm explainer

Static tables made the planner walkthrough hard to follow. The site runs the production planner through WebAssembly so readers can change the inputs and see each decision. [Interactive chapters](../doc-src/how-it-works/index.mdx)

## The user is costed by the keys pressed, the search runs on the keys that ran (2026-11-20)
- Every atom carries `keys` (resolved, after mappings) and `typed` (pressed). Scoring and the user effort bound use `typed`. View labels each delivery with its captured presses when available. The optimizer compares the observed endpoints even when a plugin's key sequence underdescribes its edits.
- Before this, `keys` did both jobs, so a two-key mapping was charged as its whole expansion and `j`→`gj` needed a costing special case.
- A mapping that beats the optimizer's best is real, not an artifact; the normalized score is capped at 100.
- `typed` comes from `vim.on_key` plus wrappers around `vim.fn.getchar`/`getcharstr` and the feedkeys functions (`logic::typedKeys` cancels keys plugins fed as typed). Neovim has no complete source: `on_key` skips `getchar()` input and CmdAtom `lhs` is a rebuilt label. An `lhs`-based merge was tried first and replaced: it guessed alignments and double counted which-key's re-fed keys. `dev/lua/atom-stream.md` has the measurements.
- Wrapping global functions is deliberate: flash, mini.ai, mini.surround and which-key all look up `vim.fn.getcharstr` at call time.
- View and the stats run preview fall back to resolved keys when pressed keys are unavailable. The optimizer suggesting a user's own mappings stays open (`dev/architecture/todo.md` item 7).

## Insert text is counted by the keys pressed in Insert mode (2026-11-22)
- The command tables read commands from `keys`: it is the only stream with command structure, and it shares the optimizer's vocabulary. Inside an insert session `keys` also holds what mappings typed (autopairs runs `()<C-g>U<Left>` for `(`), which showed up as commands the user never pressed.
- So the user's insert text (typed characters and keys such as `<BS>`) is counted from `typed_insert`, the keys pressed in an insert that did not end it. Capture takes both from the mode before and after each press; nothing downstream knows about any plugin.
- The press that ends an insert is found by the mode after it, not by its key (2026-11-23). Matching `<Esc>` counted a `jk` exit as two typed characters and `<C-c>` as a command. An `InsertLeave` or `ModeChanged` autocmd was rejected: a mapping that leaves Insert mode and returns would count as an exit.
- Naming `<C-\><C-n>` to drop its first key was rejected for the same reason as `<Esc>`. The only sign that a read is the second key of a command is that Neovim did not go idle before it, and that is equally true of keys queued together (a held key, a paste).
- Counting everything from `typed` was rejected: it has no command structure, so a mapped key parses as the builtin it shadows. Filtering known expansions out of `keys` was rejected as one patch per plugin.
- Sessions and journal atoms recorded before `typed_insert` count no insert text on either side, instead of keeping the old counting beside the new.

## An empty search can mean the user won (2026-11-21)
- The optimizer records `unbeaten` when an edit search drains its queue after dropping candidates over the effort cap. Other empty searches record `no_result`, including searches stopped by the time or node limit.
- Both count under **No results** and score 100% with positive user effort. Efficiency measures the improvement the optimizer found within its budget.

## Scores carry a stamp; only equal stamps compare (2026-11-21)
- A stamp is `SCORING_VERSION` plus every scoring setting. File-format versions stay separate, since old files must stay readable whatever the scoring.
- The stamp first carried the plugin version, to avoid relying on a manual bump (2026-11-23: reversed). Every UI-only release then split the stats history. The `ScoringSignature` unit test now catches a missed bump by hashing the best costs of a fixed reference set.
- Journal samples are rescored under a new stamp; sessions cannot be (no buffer text), so stats show one stamp's sessions at a time instead of hiding older ones.
- Session records carry a hashed stamp id, with the full stamp written once per log. A stamp record per change was rejected: with several Neovims appending, the last stamp written may be another process's.
- Sessions and journal runs share one score, `Σ w·min(best/user, 1) / Σ w` with `w` the user's effort by default, reduced in C++ (`src/Stats/`). It replaced the sessions' geometric mean, which let many tiny sessions outweigh the long ones and disagreed with the journal's ratio of sums.

## Stats are reduced per source, never pooled (2026-11-24)
- Sessions and the journal each have their own score, command tables and optimizer times, one band of the stats page each. Sessions are the cases the user chose to look at, with real goal boundaries; the journal is everything typed, cut into fixed windows.
- One command table over both was dropped. Shares are raw counts, so it was the journal's table in all but name, and the journal already holds the keys typed during a session, which it counted twice.
- A page-level source selector was considered; both bands on one page, Sessions over Journal, was chosen instead.
- Both sources group scores and search times by text change and unpadded query size.

## FFI boundary: protobuf both ways (2026-11-15)
- Every request and result is a message from `src/LuaExports/proto/`; `Api.def` keeps one struct (`VFByteSlice`) and plain ints for ids. See `dev/lua/ffi-payloads.md`.
- This replaced typed C structs in and a hand-written msgpack writer out. Result shapes existed twice (writer calls and LuaLS classes) with nothing tying them together, and struct inputs needed a keep-alive rule for every borrowed pointer.
- Lua encodes and decodes with lua-protobuf compiled into `libvimficiency`, against a descriptor set embedded in the same library. A stale library therefore cannot disagree with its own codec or schema.
- Requests are runtime-checked, not compile-checked. lua-protobuf raises on a wrong type but drops an unknown key, and has no strict mode, so `ffi/core.encode` checks keys against the schema first. That one generic walk is the only hand-written part.
- msgpack-cxx with `MSGPACK_DEFINE_MAP` structs was the alternative for results. It removes hand-counted maps but leaves the Lua types hand-written, with no schema to generate them from.
- Cost, measured on Linux x86_64 Release with only the Explore results migrated: a clean build went from about 18 s to 43 s and the library from 2.2 MB to 4.3 MB. Building `protoc` from source as well took 2 min 42 s, hence the pinned prebuilt binary.
- Decoding an Explore state took 1.9 µs against 6.0 µs for `vim.mpack.decode`, at 26 bytes against 179.
- `optimizer_overrides` stays `scope:key=value` text inside a `bytes` field: its keys are the optimizer-param X-macro names, which the schema would have to mirror.
- Anything Lua passes fails as an error envelope, ids included; `CHECK` is for states C++ itself guarantees. A job or view id that is not live used to abort Neovim as a Lua bug. It is detected before any state is touched, so failing the call is safe and keeps the Lua traceback.
- Still open (`dev/architecture/todo.md` item 3): generated LuaLS types and a schema hash.

## C++20 named modules instead of headers (2026-11-09)
- Named modules make imports explicit and keep textual macros in the unit that includes them. The compiler checks visibility. CI checks imports against the allowed layer graph. [Dependency lint](../scripts/lint-module-deps.sh)
- Clean Release build time was approximately equal to the header tree's, so it is not a reason either way.
- Costs accepted: a GCC 16+ / Clang 19+libc++ / CMake 4.3+ / Ninja floor for from-source installs (prebuilts cover release tags), CMake's `import std` support still being experimental (the Emscripten `libc++.modules.json` is written by hand in `CMakeLists.txt`), and clangd's module support being opt-in and slower than headers.
- clangd setup: `build/` is GCC and clangd can't consume GCC module flags or `.gcm` files, so a second Clang+libc++ configure tree exists only for its `compile_commands.json` (`.clangd` has the command). That tree is never built, so `VIMF_PROTO_GEN_DIR` points it at `build/`'s generated protobuf headers, and every other tree's reconfigure re-runs its configure (end of `CMakeLists.txt`) so added sources reach its database. clangd needs `--experimental-modules-support` and `--compile-commands-dir=build-clangd` (a project `.clangd` can't cover libc++'s `std.cppm` under `/usr/share`). It rescans the whole compile database once per clangd process to map module names to files, ~12 s with dependency TUs kept out of the database (`tests/CMakeLists.txt`), then ~0.5 s per further file; the background indexer skips module units, so cross-file references for exported names are incomplete. `gd` on an `import` line is unsupported by clangd (grep `^export module <name>;`).
