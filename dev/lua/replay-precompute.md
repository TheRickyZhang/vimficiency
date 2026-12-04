# Replay precompute

For a user-pane discrepancy, compare the captured delivery step with the displayed text and cursor. For a suggestion, press `D` to compare the rendered cursor with the probe snapshot at that step. A wrong stored state points upstream of rendering. [Observed replay cases](../../tests/lua/stats/sampling.lua) · [Suggestion replay cases](../../tests/lua/simulate/_integration_cases_replay.lua)

## Probe window

A queued `nvim_feedkeys` can drain after `nvim_buf_call` restores the user's window. Keep the probe current until its input has drained. Two zero-delay timer callbacks once appeared sufficient, but the first token intermittently disappeared under load because neither callback forced an input pass. Ordinary Normal commands can drain synchronously with `nx`. Visual entry needs to yield long enough to observe the selection. [Probe implementation](../../lua/vimficiency/simulate/precompute.lua)

## Edit transactions

Restoring a buffer snapshot leaves Visual mode. To replay an edit on a selection, restore the state before selection and feed its keys again. After InsertLeave, the probe can still receive a delayed cursor adjustment. Compare the cursor against the recorded snapshot when investigating modal drift. [Live Neovim harness](../../tests/lua/simulate/integration.lua)
