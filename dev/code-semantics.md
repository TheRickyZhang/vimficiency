# Code semantics

## Commands and search

Use Vim's motion names at the simulation layer. A movement preserves buffer text. An edit can change text or mode. Nav and Transform name search goals. A sequence is command notation, a token is a parsed unit and a physical key is what the effort model prices. [Sequence bindings](../src/Optimizer/SequenceBinding.cppm)

**Effort** measures typing difficulty. **Distance** measures closeness to a target. A **heuristic** estimates remaining work. **Cost** ranks a state or result and may include both effort and heuristic distance. A **penalty** adjusts that score for a specific rule.

A **prefix count** appears in a command. A **repeat count** describes repetitions, which can produce a different edit. [Counted edit semantics](core/counted-edit-semantics.md)

## Coordinates

Use `begin` and `end` for half-open bounds, `first` and `last` for inclusive positions. An end at a line's length excludes the following newline. An end at column zero on the next line includes it. Convert between these conventions at the Nav boundary. [CharRange](../src/Types/CharRange.cppm) · [CharInterval](../src/Types/CharInterval.cppm)

The **target** describes success. The **boundary** describes legal traversal. Clamping to the target would change where `$` or `0` lands. The **window** is a selected extent, the **subset** its sliced lines, and **padding** adds context. An index may cover more lines than the subset. Use `goalPos` for the post-action landing even when multiple edit starts are valid. [Buffer slicing](optimizer/buffer-slicing.md)

Use `Forward` and `Backward` for buffer order, left/right and up/down for individual axes, and under/overshoot relative to the target.

## State and names

Use initial/current/next/goal for execution order. A **step** is a replay token or immediate action. A **phase** belongs to Explore. A **planned edit** advances one fencepost, so a plan with N edits has N + 1 buffer states. [Explore phase machine](optimizer/interactive-explore.md#phase-machine)

An **invalid position** is malformed or carries a sentinel. An **outside-boundary** move crosses a traversal limit. A **stale** queue entry has been superseded. A **no-op** is a valid command that leaves the state unchanged.

| Suffix | Role |
|---|---|
| `Params` | Caller-controlled tuning |
| `Context` | Derived environment shared across calls |
| `State` | Search node or mutable machine state |
| `Result` | Output in caller coordinates |
| `Plan` | Precomputed executable strategy |
| `Boundary` | Traversal constraints |
| `Flags` | Capability mask |

Use `is*` for classification, `has*` for presence, `can*` for legality and `should*` for policy. Use `use*`, `allow*` and `track*` for caller-configurable options.
