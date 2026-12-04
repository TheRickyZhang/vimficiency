# Key normalization

Neovim delivers raw input to CmdAtom and `vim.on_key`. A termcode pre-pass
would escape the special-key prefix a second time. The regression feeds
Ctrl-U, a raw Backspace, Unicode text and literal angle-bracket notation
through the same call. [Regression](../../tests/lua/capture/keynorm.lua)

Use observed presses for effort, resolved keys for command analysis and
observed buffer changes for replay. A mapping can make all three differ.
