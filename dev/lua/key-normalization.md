# Key normalization (`capture/keynorm.lua`)

Any key bytes that reach the C++ tokenizer must first pass through
`keynorm.normalize`. Skipping it trips `assert(false && "Malformed key
sequence")` on the first Ctrl-letter.

## Contract

Input is raw bytes as Neovim delivers them: plain/UTF-8 text, single-byte
Ctrl codes (`\x15`), or K_SPECIAL form (`\x80kb`). Never printable `<...>`
notation: `keytrans` would re-escape the `<` and yield `<lt>C-u>`.

Output is `vim.fn.keytrans(raw)` with the Ctrl modifier letter lowercased,
because the token tables in `src/Keyboard/ToKeys/MovementToKeys.cpp` register
`<C-u>`, not `keytrans`'s `<C-U>`.

| Value | Meaning | Consumer |
|---|---|---|
| `typed` | Observed physical presses, normalized to key notation. Several commands delivered together can share one observation. | User effort and search effort bound |
| CmdAtom `lhs` | Neovim's label for the binding that fired. It can omit a count or reconstruct input. | Diagnostics and the configured fallback for opaque mappings |
| CmdAtom `keys` | Resolved commands after mappings. | Command labels and sequence analysis |
| Recorded buffer text and cursor | The observed change and endpoint, including effects from callbacks. | View replay |

Buffer rows and columns in saved snapshots and FFI payloads are zero-based.
Columns and half-open text ranges use byte offsets. At the UI boundary,
`virtcol` in the target window converts a byte position to its display cell
for a label. Replay chunks end on UTF-8 code point boundaries. Insert repair
counts backspaces using Neovim's combining-character behavior (`'delcombine'`).

## No `nvim_replace_termcodes` pre-pass

It runs the opposite direction (printable → raw). Fed raw input, it re-escapes
the `0x80` K_SPECIAL byte, and `keytrans` then renders `<BS>` as `<80>kb`. An
earlier version had this pass "for flexibility" and it corrupted every special
key.

## Call sites

- `capture/atom_stream.lua` — CmdAtom `keys` and `lhs`, and the pressed-key
  inputs (`vim.on_key` `typed`, `getchar` results, keys fed as typed).
- `explore/input/handlers.lua` — Explore's own `vim.on_key` stream, before
  `explore_accept_snapshot`.

Any new consumer that reaches `getEffort` or the tokenizer must normalize too.
