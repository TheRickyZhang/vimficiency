# Architectural TODO

Items are ordered by priority. Revisit a decision when its threshold is reached, when touching the relevant build or benchmark configuration, during onboarding or after a major refactor. Remove completed items.

## 1. Stop blocking the Neovim main thread

Keep work on the main thread below 0.2 s. Capture and history marks are unmeasured on large buffers. Completion means no FFI call reachable from a keymap, autocmd or timer runs a search or joins a worker on the main thread, except Explore's refresh.

Explore's refresh may search on the main thread but must stay under 100 ms. Its suggestions are what the user is waiting for, and a background search would briefly show those of the previous position. Explore warns when a refresh reaches the limit. [Explore state](../../lua/vimficiency/explore/state.lua) · [Warning](../../lua/vimficiency/explore/timing.lua)

On 2026-12-31, 4,996 refreshes over 322 saved sessions took 1 ms at the median. The slowest took about 50 ms when rerun alone. Typing in Insert mode runs no search.

Diff calculation and individual Transform precomputes can still overrun a worker deadline between cancellation checks. [Search control tests](../../tests/Unit/CompositionOptimizer/SearchControlTest.cpp)

## 2. Replace optimizer parameter X-macros with C++26 reflection

A single parameter declaration could supply members, override parsing, defaults, presence bits and field IDs. Reflection removes the most boilerplate where the implementation is already keyed on member names. Setters could also go if designated initialization can reach base-class members. [Current field catalog](../../src/Optimizer/OptimizerParamFields.h)

On 2026-11-13, local GCC 16.2 compiled P2996 with `-std=c++26 -freflection`, but local Clang 23 lacked `<meta>` and the project supported C++23 toolchains. Maintaining a conditional implementation would preserve the very duplication this change should remove. Revisit when released Clang and the macOS and Emscripten CI toolchains can use reflection across the entire module graph. Use optimizer parameters as the proof case before migrating other X-macros.

## 3. Generate Lua types from the FFI schema

Handwritten LuaLS classes can drift from protobuf. Generate the classes from descriptors, commit the output and have CI regenerate and compare it. The lite runtime offers no descriptor reflection, so choose a full-runtime build tool or a `protoc` plugin. Revisit before the next release that changes a message or on the first annotation-drift bug. [Schemas](../../src/LuaExports/proto) · [Lua types](../../lua/vimficiency/types.lua)

Choose whether Lua should require an exact schema hash or tolerate an older released library. The ABI hash alone cannot detect a message change. An exact hash fails at load. Evolution would require add-only fields, reserved retired numbers, missing-result handling, a policy for unsupported request fields, and CI using current Lua with an older library. The 2026-11-15 protobuf migration deliberately left this choice separate. [FFI encoding](../../lua/vimficiency/ffi/core.lua)

## 4. Reconsider tied partitions when changing the planner or its consumer

In the 2026-08-26 K-best harness, equal planner costs accounted for 64 of 96 inversions, up from three. Generation order chose the first tie. Treating tied plans as interchangeable gave 10/96 inversions and 0.35 keystrokes mean regret, versus roughly 73/96 and four keys raw. Counts varied by roughly five inversions across multithreaded runs.

K-best was removed on 2026-11-02. The current harness compares the one VimDiff partition with Myers. If ranking among ties again matters, prefer trying the tied set in Composition, historically around two to four plans. One option is equal-cost root backpointers. Another is pricing the distinctions that broke ties downstream, such as newline/indent cleanup or `cc` versus retyping. That would put more Transform behavior in the planner. Measure the real best sequences and tie-adjusted regret on the same cases. [PlanRegret](../../tests/Debug/PlanRegret.cpp)

## 5. Measure diff generation against composition

Measure the phase split on realistic slices with `VIMFY_TIME_PHASES`. A 10/90 split was the proposed baseline for discussion. Compare the real cost of alternative partitions through `forcedDiffs`. The first PlanRegret run on 2026-11-02 found one seven-region solution cost about five times its planner estimate. That ratio measures disagreement between two cost models for one partition. Regret requires running Composition on two partitions. Reproduce both on the same input before changing the planner. [PlanRegret](../../tests/Debug/PlanRegret.cpp)

Check scaling against the search caps. The historical model gave VimDiff O(Σ nₖmₖ·countCap) over changed blocks, setup O(E·Pₜ·Bₜ) for E Transform searches plus O(E·N) buffer rebuilding and O(E·L²) object scans, and nested Composition/Nav work O(P꜀·Pₙ·Bₙ). P counts pops and B counts branches. The original estimate assumed 50,000-pop caps and up to nine Nav searches per Composition pop. Its proposal to replace eight ranked point searches and a fallback with a range search no longer describes the implementation. Composition now splits solved starts around the cursor. Check landing quality and branching as well as runtime when changing Nav result limits. [Current motion expansion](../../src/Optimizer/CompositionOptimizer/CompositionOptimizer.cpp)

If diff generation is a small share of end-to-end time, concentrate on Composition. If it is large, measure regret with a cheaper approximate planner. Equal quality could justify dropping surrogate exactness. A unified search is also worth evaluating if partition selection limits the best sequence found.

## 6. Share Transform states across starts

Including the start in the visited key can make ten unsolved starts explore one dead end ten times. Sharing completions while preserving per-start paths would redesign the search. The 2026-11-13 decision kept the relative work bound, then 8× the hardest solved start. Revisit if a real region loses a viable start to that bound or a profile shows Transform dominating. [Transform search](../optimizer/transform-optimizer.md)

## 7. Make suggestions mapping-aware

A `Z`→`dd` user's presses are priced as typed, but the search can offer `3dd` without considering `3Z`. Evaluating cheaper user bindings would require a mapping vocabulary and context in the search. Revisit on a concrete request or activity-log evidence that canonical suggestions routinely cost mapping-heavy users more. [Pressed-key decision](../decisions.md#the-user-is-costed-by-the-keys-pressed-the-search-runs-on-the-keys-that-ran-2026-11-20)

## 8. Reintroduce visual-delete shortcuts to TransformFrontier

Batch Transform can try a visual deletion. Explore recommends a single executable action and derives the next phase from the observed state. A structural sequence such as `v)hd` therefore needs a continuation across snapshots. Composition already covers common text objects. Revisit if Explore gains multi-step continuation support or a real session demonstrates the loss from omitting the shortcut. [Frontier](../../src/Optimizer/CompositionOptimizer/TransformFrontier.cpp)

## 10. Route VIMF_DEBUG through BuildConfig

CMake defines `VIMF_DEBUG`, while Debug checks `VIMFICIENCY_DEBUG`. Audit the dormant call sites when their output is needed, then route the flag through generated configuration. The option defaults on, so wiring it up changes local build behavior. [Debug module](../../src/Utils/Debug.cppm) · [Generated flags](../../src/BuildConfig.h.in)

## 11. Re-evaluate CMake presets for benchmark CI

The original decision favored local guards over another config file for two configurations and three options. Its reconsideration thresholds were more than about five build flags, a third distinct configuration or a third configure pattern. The project now declares six options, including fuzzing and Wasm, so the first threshold has been reached. Compare the actual benchmark workflow shapes and dependencies before adopting presets. A misspelled preset fails on selection, while an unused `-D` cache variable can pass configuration. [Project options](../../CMakeLists.txt) · [Benchmark workflow](../../.github/workflows/bench.yml)
