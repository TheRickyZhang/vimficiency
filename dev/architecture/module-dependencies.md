# Module Dependencies

This document defines the allowed `src` module dependency graph and the intent of each module.

"Module" below means a top-level `src/` directory. Each former header is now a
C++20 named module `vf.<Dir>.<Name>` in `<Name>.cppm`, with `<Name>.cpp` as its
implementation unit (`module vf.<Dir>.<Name>;`), so the directory layer of a
module is the second component of its name. Dependencies are `import` lines;
the few remaining `#include "..."` lines are X-macro `.inc`/`.h` fragments.

## Module Intent

- `Types`: Shared representation primitives and semantic enums only (e.g. `Position`, `Range`, `Mode`, `NavContext`, `Sequence`, `Lines`, `BracketFlags`, `QuoteFlags`, `NoChar`, `EdgeType`, `LandingType`). No optimizer policy or execution logic.
- `Keyboard`: Physical keys, key maps, tokenization, and keyboard effort-related data definitions.
- `Effort`: Typing-effort accumulation/modeling built on keyboard primitives/config.
- `VimCore`: Vim semantic behavior (motions, edit semantics, endpoints, options).
- `Interpreter`: Arbitrary command parsing/interpreting adapters (`parse*`, `apply*`, `simulate*`) built on `VimCore` and keyboard motion vocab.
- `Session`: Snapshot/session file I/O types and loaders.
- `Boundary`: Boundary metadata and conversion helpers.
- `Utils`: Generic helpers.
- `Optimizer`: Search algorithms and optimizer-specific logic.
- `Explore`: Interactive exploration adapter built on optimizer frontiers and observed Neovim snapshots.
- `LuaExports`: C ABI adapter layer for LuaJIT, grouped by exported API domain.
- `Wasm`: C ABI adapter for the docs site's planner module (Emscripten build only; excluded from `vimfy_core`). See `dev/web/how-it-works-site.md`.
- `Journal`: The `vimfy_journal` tool: replays the capture journal, cuts it into windows and scores them; the shared library also links it to cut one sampled run again (`vf_stats_run`). Excluded from `vimfy_core`. See `dev/lua/atom-stream.md` § Sampling.
- `Stats`: The session log, the journal rollups, and the filtering and reduction of them and the journal samples into what `:Vimfy stats` shows and lists (`vimfy_stats_lib`, excluded from `vimfy_core` because it reads protobuf files). See `dev/lua/session-storage.md` § The session log.
- `Storage`: Shared record framing and sample format parameters.
- `Versions`: `src/Versions.cppm` (`vf.Versions`), the one root-level module: every file-format and scoring version, with the signatures recorded beside them. A leaf any module may import.

## Allowed Dependencies

- `Types` -> (none)
- `Versions` -> (none)
- `Storage` -> `Versions`
- `Utils` -> `Types`
- `Keyboard` -> `Types`, `Utils`
- `Effort` -> `Keyboard`
- `VimCore` -> `Types`, `Utils`, `Boundary`
- `Interpreter` -> `Types`, `VimCore`, `Keyboard`, `Utils`
- `Session` -> `Types`, `Utils`, `Interpreter` (result formatting via `SequenceDisplay`/`PrettyText`)
- `Boundary` -> `Types`, `Utils`
- `Optimizer` -> `Types`, `Utils`, `Keyboard`, `VimCore`, `Boundary`, `Interpreter`, `Effort`
- `Explore` -> `Types`, `Keyboard`, `Effort`, `Boundary`, `VimCore`, `Interpreter`, `Optimizer`
- `LuaExports` -> `Types`, `Keyboard`, `Boundary`, `Interpreter`, `VimCore`, `Optimizer`, `Explore`, `Utils`, `Session.ResultView`, plus `Stats` and `Journal` from `StatsExports.cpp`.
- `Wasm` -> `Types`, `Keyboard`, `Effort`, `Boundary`, `Optimizer` (DiffPlanner only), `Utils`
- `Journal` -> `Types`, `Keyboard`, `Effort`, `Optimizer`, `Utils`, `LuaExports` (config and override decoding only), `Storage`, `Stats` (`Rollup`, `Run` and `Commands` only)
- `Stats` -> `Types`, `Interpreter` (`SequenceParser` and `SequenceDisplay` only), `Storage`, `Versions`
- The CLI in `src/main.cpp` -> `Types`, `Boundary`, `Keyboard`, `Optimizer`, `Session`, `Utils`.
- Within `Optimizer`, `CompositionOptimizer` combines `NavOptimizer`, `TransformOptimizer`, and `DiffPlanner`. Those three have no direct dependencies on each other or on Composition. `TransformFrontier` lives in Composition because it combines the Transform search with composition strategies.

## Placement Rules

- Put a type in `Types` when it is shared value/state representation with no execution/parsing policy.
  Examples: `Position`, `Range`, `Lines`, `Mode`, boundary/landing enums and flags.
- Put Vim semantic execution in `VimCore`, and arbitrary command string interpretation in `Interpreter`.
  Examples: endpoint logic in `VimCore`; `parse*`/`apply*` adapters in `Interpreter`.
- Keep foundational buffer/cursor types out of `Interpreter`; lower layers (`VimCore`, `Boundary`, `Optimizer`) share them via `Types`.
- `Sequence` follows split ownership:
  type declaration in `Types`, formatting/parsing-aware stream implementation in a higher layer (`Interpreter`) to keep `Types` dependency-free.
- Keep `Explore`, `LuaExports`, `Wasm`, `Journal`, and `Stats` as edge layers: they may compose lower-level modules, but lower-level modules must not include them.
- What a session search is built from lives in `Optimizer/Analyze` (region, slice, cursor clamping, optimizer choice), so every edge layer that scores a session shares it.

## Enforcement

Run dependency lint locally:

```bash
./scripts/lint-module-deps.sh
```

CI runs the same lint before build/tests. It checks named module imports and project-qualified includes, treating `src/lua_exports.cpp` as part of `LuaExports`.
