---
title: "Troubleshooting"
---

# Troubleshooting

Start with `:checkhealth vimficiency`. It reports the Neovim version, whether
the native library loaded and from where, its version, and whether `setup()`
has run.

## "could not load libvimficiency" on startup

The native library is missing from `build/` in the plugin directory. Your
plugin manager's build step did not run or failed — run it again
(`:Lazy build vimficiency`, or `./scripts/install.sh` from the plugin
directory) and read its output. Building from source needs GCC 16+ or Clang
19+ with libc++, CMake 4.3+
and Ninja; pinning a release tag avoids the compile by downloading a
prebuilt library instead.

If you set `VIMFICIENCY_LIB_PATH`, it is tried first; make sure it points at
an existing `libvimficiency.so` / `.dylib`.

## "ABI mismatch" on startup

The library in `build/` was built against an older `src/LuaExports/Api.def`
than the Lua code you now have, usually after updating the plugin. Rebuild or
re-download it the same way as above.

## `:Vimfy` command isn't defined

You forgot `require('vimficiency').setup()` in your config, or `setup`
errored — see the two sections above.

## Suggest never fires

- Is it configured? `auto_suggest = { idle = { ms = N, window = "..." } }`
  in `setup{}`.
- Is it enabled at runtime? `:Vimfy suggest on`.

## Watch never fires

- Is it configured? `watch = { idle = { ms = N }, cooldown_ms = N }` in
  `setup{}`. Without this, `:Vimfy watch <alias>` errors out at call
  time.
- Does the session still exist? Check `:Vimfy list`. Window-change
  aborts, `:Vimfy close`, and the 5-minute idle / 500-line drift
  guards all tear down Watch sessions silently.

## "recorded Lua mapping `…` as typed keys" or "dropped — Lua mapping `…`"

A key you pressed is mapped to a Lua function (flash.nvim's `f`/`t`/`;`,
a `vim.keymap.set` callback) and Neovim cannot report replayable keys for
it. The notice names the mapping. `lossy_mappings` decides what happens:
`"warn"` (default) records the keys you typed with a once-per-session
notice, `"allow"` records them silently, `"drop"` ends the session.
View shows the recorded effect of an admitted mapping. The key label can
omit work the plugin performed. See [13. Limitations](13-limitations.md).

## Suggestions look wrong or worse than what I did

- Screen-line suggestions need captured window geometry and a supported
  wrapping layout. Lua callbacks can also change the buffer in ways the
  optimizer cannot reproduce.
- Check `:Vimfy config` — a mismatched `shiftwidth` or keyboard-effort
  setting can skew the cost.
- See [13. Limitations](13-limitations.md) for the full list.

## `setup()` fails with "lacks the CmdAtom event"

Capture runs off the `CmdAtom` event, which only Neovim nightly
(0.13-dev) exposes. The plugin refuses to load without it. Upgrade to a
recent nightly.

## "unknown config keys ignored" warning

Typo in a `setup{}` key. The warning names them. Cross-check against
[9. Configuration](09-configuration.md) or `:Vimfy config`.

## I want to start over cleanly

- `:Vimfy close <alias>` throws away any active session.
- Restarting Neovim clears all in-memory state (including the recall
  ring); saved sessions and pins survive.

## Still stuck?

Run `:Vimfy config` and capture the output along with the sequence you
typed — most triage starts there.
