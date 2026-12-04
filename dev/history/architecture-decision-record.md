# Architecture decisions

## Keyboard and module ownership

A command's notation and physical keys are static. Its effort depends on the runtime keyboard configuration. Binding a static pair to a config-scoped effort entry gives the optimizer one representation for extending either part of a path. [SequenceBinding](../../src/Optimizer/SequenceBinding.cppm) · [EffortBank](../../src/Effort/EffortBank.cppm)

The module cleanup separated physical-key mapping from Vim parsing, runtime effort from keyboard primitives, and search-specific state from shared value types. Sequence formatting needs the parser, so formatting lives above the shared Sequence type. Tool-only sequence chunking belongs with the dashboard collector. [Current placement rules](../architecture/module-dependencies.md)

## Error handling at the FFI

Lua can hand the parser an arbitrary captured sequence. A typed parse error keeps the editor alive and identifies the offending input. Optimizer-owned strings can use assertions where the producer guarantees the grammar. A historical exception was the approval printer, which printed visual selection sequences verbatim when the grammar could not represent them. Snapshot loading and edit parsing now have their own error types. [Sequence parsing](../../src/Interpreter/SequenceParser.cppm) · [Edit parsing](../../src/Interpreter/EditInterpreter.cppm) · [Snapshot parsing](../../src/Session/Snapshot.cppm)

## Transform search

Adjusting a deletion into a change can alter the cost of a goal. Checking for a goal at generation and again at pop time preserved ordering after attempts to invert these checks. A stored goal flag would trade memory per state for a branch. An inadmissible heuristic can starve promising branches. Reusing completed suffixes saved work across starts once hashing and goal handling agreed. [Transform optimizer](../optimizer/transform-optimizer.md)

## Recall

The first implementation gave alpha aliases to manual sessions, dot aliases to idle-delimited bursts and numbers to recent keys. A burst could express “the previous pause” but could not answer “the last six seconds.” Timestamping the same recall entries for both queries removed the need for periodic buffer snapshots. Each new key shifts the optimizer goal, so continuously caching the costs of all possible suffixes offered little reusable search work.

Time windows may span a quiet gap or a fast burst. When the cutoff falls during a command, including its beginning preserves the intent of a time-based request. The original raw-key implementation searched backward for a mode boundary. Entries now contain whole captured commands. [Recall storage](../../lua/vimficiency/session/store.lua) · [Window tests](../../tests/lua/session/window.lua)

Recall is foundational to retrospective queries and automatic suggestions. Its old off switch introduced cascading disables, extra error paths and a setup side effect. The team accepted the lack of an opt-out for a bounded RAM ring. Installation still starts at plugin setup. [Recall capture](../../lua/vimficiency/capture/recall.lua)

Finishing a session and looking back over recent activity involve different user decisions, argument grammars, completions and errors. They originally shared `:Vimfy end`; the split deliberately dropped the old dispatch instead of maintaining a compatibility shim. `:Vimfy finish` handles live sessions and `:Vimfy recall` accepts windows. [Commands](../../doc-src/11-commands.md)

## Auto-suggest

A suggestion trigger and selection of the captured window are independent. A trigger subtable expresses that it is enabled without special numeric values. A sentinel such as `m = math.huge` would leave the second cost parameter unexplained. Unknown names can receive a validation error. The initial release implemented idle, key-count and cost triggers together to avoid reserving unexplained config keys. [Auto-suggest configuration](../../lua/vimficiency/config/validate.lua)

An early investigation estimated a cost check at 50–200 ms on representative inputs. Synchronous per-key checks added too much typing latency. Idle-only checks missed activity, sampling was coarser and a ~300 ms debounce caught pauses. The alternatives considered were LuaJIT FFI in a libuv worker, a subprocess with an estimated ~2 ms fork, or a C++ worker with Lua polling. The subprocess proposal estimated 95% of the performance for 20% of the complexity. Those percentages were a projection. The implementation now runs the optimizer on a native worker. [Auto-suggest](../../lua/vimficiency/capture/auto_suggest.lua)

The first synchronous cost trigger used a 300 ms idle check and a 100-key window. With a 3,000 ms idle trigger also armed, a pause could trigger roughly ten searches. Fingerprint deduplication addresses repeated answers and a notification cooldown addresses nearby pauses. The initial per-subscriber cooldown could allow another trigger to fire. A proposed prefilter using raw key count was rejected because it offered no proven lower bound on optimal typing effort. [Auto-suggest tests](../../tests/lua/capture/auto_suggest.lua)

## Session picker

Active and finished sessions have different storage shapes. A summary model gives the picker one row shape and keeps storage branching out of rendering. The earlier proposal also identified floating-window creation, managed buffers and lifecycle as shared needs across results, simulation and the picker. [Picker model](../../lua/vimficiency/session/picker/model.lua) · [Window helpers](../../lua/vimficiency/ui/windows.lua)

## Replay input synchronization

Scrubbing needs snapshots of both text and mode. A hidden Neovim probe can observe transitions that `:normal` flattens. Two zero-delay timer yields occasionally sampled a Normal-mode token before it took effect under live autocmd and redraw load. Timers do not guarantee an intervening typeahead drain.

A synchronous drain fixed ordinary motions, but applying it indiscriminately stalled or lost modal samples. Polling for a changed cursor or mode would pay the full timeout on legal no-ops such as `0` at column zero. Current replay handles modal changes separately. [Replay precompute](../lua/replay-precompute.md) · [Implementation](../../lua/vimficiency/simulate/precompute.lua)
