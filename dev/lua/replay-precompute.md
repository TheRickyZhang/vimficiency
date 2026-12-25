# Replay precompute

For a user-pane discrepancy, compare the captured delivery step with the displayed text and cursor. For a suggestion, press `D` to compare the rendered cursor with the probe snapshot at that step. A wrong stored state points upstream of rendering. [Observed replay cases](../../tests/lua/stats/sampling.lua) · [Suggestion replay cases](../../tests/lua/simulate/_integration_cases_replay.lua)

## Probe window

A clean headless Neovim replays a batch of suggestions. A suggestion that reads repeat history or uses Insert control keys gets its own process. Each probe disables the clipboard provider. It restores known text widths, tab stops, `list` and the initial desired column before feeding screen-line motions. For page scrolling it uses the captured window height and scroll distance, with the window that opened View as the fallback. Ordinary Normal commands drain synchronously with `nx`. Visual entry yields to the input loop so the snapshot captures the selection. [Probe implementation](../../lua/vimficiency/simulate/probe.lua)

## Edit transactions

Restoring a buffer snapshot leaves Visual mode. To replay an edit on a selection, restore the state before selection and feed its keys again. After InsertLeave, the probe can still receive a delayed cursor adjustment. Compare the cursor against the recorded snapshot when investigating modal drift. [Live Neovim harness](../../tests/lua/simulate/integration.lua)
