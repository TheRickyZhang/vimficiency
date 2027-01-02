---
title: "Configuration"
---

# Configuration

All settings are optional, and this page documents each one in detail. For a
copy-pasteable starting point with recommended keymaps, see
[`examples/config.lua`](../examples/config.lua) — it sets the common toggles at
their defaults and points back here for the advanced knobs.

Minimal setup:

```lua
require('vimficiency').setup()
```

Unknown keys produce a loud warning at setup — typos don't silently no-op.

Calling `setup()` again replaces the configuration. Invalid optimizer overrides
are reported before it takes effect. A successful reload cancels pending
in-process searches and closes Explore tabs, including their undo history.
Reopen Explore to start a plan with the new settings.

## Search and performance

Finish, Recall, and Watch run the optimizer on Neovim's main thread.
Suggest, Explore's opening search, and Explore plan recalculation run on workers. These settings bound
the work for both paths.

| Field | Default | Meaning |
|-------|---------|---------|
| `MAX_SEARCH_LINES` | `500` | Maximum distance in rows from the first padded row to the last. A limit of 500 admits 501 rows. Suggest skips an oversized window. Finish and Watch discard an oversized capture and report why. |
| `SLICE_PADDING` | `5` | Context lines included above and below the detected edit region before searching. More padding means a larger search. |
| `RESULTS_CALCULATED` | `20` | How many candidate sequences the search computes per run. |
| `RESULTS_SAVED` | `5` | How many of those candidates are kept and shown. |

## Optimizer overrides

`optimizer = { ... }` forwards low-level A\* parameters to **every** optimizer
call (mark, watch, recall, suggest, and explore defaults). Leave it empty to
use the built-in defaults; set only the keys you want to change. Confirm the
values actually in effect with `:Vimfy config`.

| Key | Default | Meaning |
|-----|---------|---------|
| `maxNodesPopped` | `50000` | A\* search budget — the most states the search will expand before stopping. The main lever for per-run cost; lower it to trade thoroughness for speed. |
| `maxResults` | `20` | Upper bound on results retained inside the search. |
| `effortWeight` | `1.0` | Weight on keystroke effort in the cost function. |
| `distanceWeight` | `1.0` | Weight on the distance-to-goal heuristic. Set to `0` for an exact Dijkstra search — guaranteed cheapest result, but slower. |
| `exploreFactor` | `2.0` | Effort cutoff multiplier: the search only keeps candidate sequences whose effort is at most `exploreFactor ×` your typed effort (default `2.0` = up to twice as costly). Lower it to prune the search harder (faster, but may discard distant alternatives). |
| `minPrefixCount` / `maxPrefixCount` | `4` / `16` | Range of count prefixes the search tries (e.g. `3w`). Setting `minPrefixCount > maxPrefixCount` disables count-prefixed exploration while leaving unprefixed search intact. |

The distance heuristic is intentionally inadmissible (it can overestimate), so
a higher `distanceWeight` searches faster but may miss the cheapest sequence;
`distanceWeight = 0` recovers optimality at the cost of speed.

Two searches have a default of their own: `0.9` for sessions that only move the
cursor, and `0.35` for each individual edit. This key replaces the first but not
the second.

## Recall and session safety

[Recall](05-recall.md) keeps a rolling ring of recent commands so you can
analyze "N commands / Ns ago" after the fact. These knobs bound that ring and
the lifetime of in-progress sessions.

| Field | Default | Meaning |
|-------|---------|---------|
| `KEY_SESSION_CAPACITY` | `200` | Number of recent commands always kept once captured. |
| `MAX_RETENTION_SECONDS` | `120` | Age in seconds before a Recall entry can be evicted. An older entry is evicted only when the ring also exceeds `KEY_SESSION_CAPACITY`. |
| `MANUAL_IDLE_TIMEOUT_SECONDS` | `300` | A manual (`start`/`finish`) session left idle this long is auto-ended with a warning. |
| `lossy_mappings` | `"warn"` | For a Lua mapping that moves the cursor or edits text, `"drop"` ends the session and names the mapping. `"warn"` records its typed keys with a once-per-session notice. `"allow"` records silently. View shows the observed cursor and edit under those keys. |

## Saved sessions

Every finished session's result is written to
`stdpath('data')/vimficiency/sessions/`, so [`:Vimfy stats`](11-commands.md)
can show and replay it later. See
[7a. Session storage](07a-session-storage.md).

A result holds the lines its session ran over, unencrypted. That is the part
of the buffer the session touched plus a few lines of context, which for a
small file is all of it.

```lua
require('vimficiency').setup({ sessions = { save = false } })
```

| Field | Default | Meaning |
|-------|---------|---------|
| `sessions.save` | `true` | Save every finished session's result. Nothing is removed on its own; `:Vimfy rm` deletes one. When off, a result lives only in memory unless you `:Vimfy pin <alias> <filename>` it. |

## Journal

The journal continuously records everything Vimfy captures, so sessions can be
cut from it later. It is off by default because it writes the text of every
buffer you edit to disk, unencrypted.

```lua
require('vimficiency').setup({ journal = { enabled = true } })
```

| Field | Default | Meaning |
|-------|---------|---------|
| `journal.enabled` | `false` | Record every command, the cursor after it, and every text change. |
| `journal.snapshot_every` | `500` | Commands per buffer between full-text snapshots. Text changes are recorded exactly either way; a lower value only makes a file quicker to read from the middle. |
| `journal.keep_days` | `90` | Once a closed journal has gone this many days unchanged and is fully scored, its scores are kept as daily totals and the file is deleted. |
| `journal.sampling.auto` | `true` | Score new journal content in the background, at low priority. When off, only `:Vimfy stats refresh` scores it. |
| `journal.sampling.window_sizes` | `{ 4, 8, 16 }` | Run lengths, in commands, that [`:Vimfy stats`](11-commands.md) scores. The middle one is charted until `<CR>` on another in the stats switches it. |
| `journal.sampling.deadline_ms` | `2000` | Search budget per run. `0` lets every search run to its natural caps. |
| `journal.sampling.idle_gap_ms` | `30000` | A pause this long between commands ends a run, so one run never spans a break. |

Each Neovim instance writes its own file under
`stdpath('data')/vimficiency/journal/`, and `:Vimfy stats` keeps its scores in
a `.samples` file beside each one. Rollup replaces the closed journal and its
samples with daily totals in `rollup.vfr`.

Changing a sampling field other than `auto`, the keyboard, or an effort weight
rescores the whole journal in the background. Days already rolled up cannot be
rescored, so they drop out of the current scores.

## Stats

| Field | Default | Meaning |
|-------|---------|---------|
| `stats.weight` | `"effort"` | How [`:Vimfy stats`](11-commands.md) averages sessions and journal runs into a score. `"effort"` counts each by the effort you spent on it, so long ones count more; `"uniform"` counts each once. The stats tab opens with this weight; `w` there switches it for that tab only. |

## UI

Open `:Vimfy appearance` to customize selection highlighting. The selection
preview updates as you edit. Changes apply immediately, persist across Neovim
restarts, and override the values from `setup()`. Use **Reset to defaults**
to restore those values.

| Field | Default | Meaning |
|-------|---------|---------|
| `ui.selection_color` | `"IncSearch"` | Tint for the faded selection background. Use `"IncSearch"` for the active theme’s search highlight, `"colorscheme"` for its `Visual` highlight, a color name such as `"yellow"`, or a `"#RRGGBB"` color. |
| `ui.selection_strength` | `35` | How much of the tint to blend into the background, from `0` to `100`. Applies to the shared selection highlight used in the stats, settings, and session picker. |

## Idle end-detection

Two features auto-fire on command idleness: [Watch](04-watch.md)
(ends a manual session once you pause) and [Suggest](06-suggest.md)'s
`idle` / `cost` triggers (run the optimizer on a window of the recall
queue). Both use the same engine but run independently — each owns
its own timer and cooldown, configured under its own key.

| Parameter                                        | Meaning                                                                |
|--------------------------------------------------|------------------------------------------------------------------------|
| `watch.idle.ms` / `auto_suggest.idle.ms`         | Real command idleness, in ms, before the trigger fires.               |
| `auto_suggest.cost.ms`                           | Same semantic as `idle.ms` but dedicated to the cost trigger.          |
| `watch.cooldown_ms` / `auto_suggest.cooldown_ms` | Minimum time between consecutive fires. Safety rail for low `idle.ms`. |

Each delivered command atom resets the idle timer, including an inert
`:Vimfy` command. Watch listens to its own window. An idle finish uses
the last observed Normal-mode action, even if you have started typing
another command.

A bare `ms` inside any trigger object universally means "idle
threshold" — fire only after N ms of no activity. `keys.every` is the
one exception: it counts commands, not time, so it has no `ms`.

## Inspect what the C++ layer is using

```vim
:Vimfy config
```

Opens a scratch buffer with the full current configuration, including the
effort-model values that aren't listed above.

## Shiftwidth

Each session captures the source buffer’s `autoindent`, `expandtab`, `copyindent`,
`tabstop`, and `shiftwidth` for search and replay. A `shiftwidth` of zero follows
that buffer’s `tabstop`. You can override `shiftwidth` for new captures.

```lua
require('vimficiency').setup({ shiftwidth = 4 })
```

## Effort model tuning

The optimizer scores sequences by a keyboard-effort model with several
tunable knobs: per-key base costs, same-finger / same-key / alt-hand /
good-roll / bad-roll weights, and count-penalty overrides. These are
accepted in `setup{}` but documented separately — see
[10. The effort model](10-effort-model.md).
