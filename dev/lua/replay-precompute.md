# Replay precompute (`simulate/precompute.lua`, `simulate/tokenize.lua`)

View indexes precomputed `{ lines, cursor, mode }` states when scrubbing.
The user pane expands the recorded line replacements from the search slice's
initial text. Cursor-only steps share the preceding text. A delivery tick
contributes one step, labeled with its captured presses when available and otherwise its resolved keys. A change
observed at finish after the last command contributes a final unlabeled step.
Journal runs expose the same steps when their window is opened. Insert folds are byte ranges in the step's pressed keys. Capture verifies them at Insert-mode `SafeState` boundaries by comparing the cursor and the changed lines while observing edits outside that region. View can expand each fold without replaying those keys.

## Probe window

Each optimizer suggestion is driven through `nvim_feedkeys` in a hidden 1×1 float that is
made the real current window. `nvim_buf_call` is not enough: feedkeys queues
input that drains later into whichever window is current, so keys could leak
into the user's buffer. `noautocmd`, `nofile`, and `bufhidden=wipe` keep the
probe invisible. Sequences run one at a time; `precompute_gen` invalidates stale
callbacks when a new replay starts first.

## Tokenization

An Insert or Replace edit takes one playback step from its entry command through
the closing `<Esc>`. A parse failure shows the rejected key in the suggestion pane.

## Draining typeahead

`nvim_feedkeys(k, "n")` returns before the key is processed. Waiting two
`defer_fn(0)` ticks is probabilistic: an input-drain pass is not guaranteed to
run between two timer callbacks, which surfaced as an occasional first-token
dropout under live load.

Ordinary Normal-mode commands use `"nx"` to drain synchronously. Visual entry
uses the two-yield path so the probe can observe the selection.

## Edit transactions

The probe observes `InsertEnter` during the entry command before feeding the
full edit from the pre-edit snapshot. Restoring a snapshot leaves Visual mode, so
an edit on a Visual selection starts from the snapshot before the selection and
feeds its keys again. If the
selection fails, replay ends at Neovim's resulting cursor in Normal mode and
the suggestion pane marks the failed step. After the closing `<Esc>`, precompute lets InsertLeave settle and
reapplies the recorded snapshot, since the probe can inherit a delayed cursor
adjustment. A final `<Esc>` is always fed so the probe is torn down from Normal
mode.

## Debugging

The UI is a pure index into the precomputed states, so a precompute bug shows up
as a wrong stored snapshot, not a wrong render. The `D` key dumps rendered cursor
beside `snapshot[k]`. If the first-token regression test
(`tests/lua/simulate/integration.lua`) goes intermittent, the `nx` guard is no
longer sufficient; if modal snapshots drift, the yield path is.
