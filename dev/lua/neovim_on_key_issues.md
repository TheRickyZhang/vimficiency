# `vim.on_key` hazards in Explore

Explore reconstructs commands from `on_key` events. Capture reads the separate `typed` argument and receives resolved commands from CmdAtom. [Capture observations](atom-stream.md#pressed-keys)

Completing an operator can report its motion twice. In the measured trace, `cw` produced `c, w, w`, while the second `W` in `cWW` was inserted text. A text object's final key can also be consumed internally, which is why Explore needs the physical buffer snapshot. [Trace fixtures](../../tests/lua/explore/input/key_sequence_builder.lua) · [Upstream motion request](https://github.com/neovim/neovim/issues/19426)

At human typing speed, a multi-key mapping can emit each pending key before the resolution identifies the binding. A partial binding with no resolution should keep the keys the user pressed. On Neovim 0.13-dev-2069 a two-key LHS typed 120 ms apart produced a single `typed` event. That measurement did not cover a which-key popup consuming the rest of the LHS. [Mapping-tail fixtures](../../tests/lua/explore/input/strip_matching_tail.lua)

Macro recording was rejected because it occupies the user's macro facility, records the stop command, changes the statusline and flattens `<leader>`.
