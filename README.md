# vimficiency

[![CI](https://github.com/TheRickyZhang/vimficiency/actions/workflows/bench.yml/badge.svg)](https://github.com/TheRickyZhang/vimficiency/actions/workflows/bench.yml)
[![Release](https://img.shields.io/github/v/release/TheRickyZhang/vimficiency)](https://github.com/TheRickyZhang/vimficiency/releases/latest)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

https://github.com/user-attachments/assets/d32cb577-8b72-4301-85ea-dc2c3d706a04

One of the biggest challenges with Vim is knowing which of the many ways to perform an edit is the most efficient, or what all the possible commands even are.

Vimficiency tracks your everyday vim usage and identifies more efficient keystroke sequences that would have produced the same result, with awareness of customizable per-key effort and Vim's entire grammar. The plugin is highly customizable and data-driven with the goal of making it incredibly easy to improve on your mastery of vim.


## Start here: [Presentation slides](https://therickyzhang.github.io/vimficiency/docs/talk.pdf)

A short talk on why Vimficiency exists and how it finds more efficient ways to make the same edit.

**Go deeper:**
- [Benchmark dashboard](https://therickyzhang.github.io/vimficiency/) — Explore benchmark results and inspect what happens during a search.
- [Interactive algorithm walkthrough](https://therickyzhang.github.io/vimficiency/docs/how-it-works/) — See how Vimficiency partitions buffer changes and finds shortest paths.

## Contents

- [Requirements](#requirements)
- [Installation](#installation)
- [First run](#first-run)
- [Usage](#usage)
- [Documentation](#documentation)
- [How it works](#how-it-works)
- [License](#license)

## Requirements

- **Neovim nightly (0.13-dev).** Session capture runs off the `CmdAtom`
  event, which only recent nightlies expose. On older Neovim `setup()` raises
  and the plugin does not load.
- **Linux or macOS.** Windows is not yet supported.
- Prebuilt libraries are published for Linux x86_64, Linux aarch64, and
  macOS arm64 (Linux builds need glibc 2.38+ and bundle the C++ runtime; the
  macOS build runs on 14.0+). On other systems, or
  when installing from an untagged commit, the install step builds from
  source and needs a C++23 compiler with the standard library module (GCC 16+
  or Clang 19+ with libc++), CMake 4.3+ and Ninja.
- Apple Clang cannot build from source. On macOS, install Homebrew GCC and
  start Neovim with `CC=gcc-16 CXX=g++-16` set before the first install.

## Installation

vimficiency ships a native library (`libvimficiency.{so,dylib}`) that the
Lua side loads via LuaJIT FFI, and a small scorer (`vimfy_journal`) behind
`:Vimfy stats`. `scripts/install.sh` installs both as the plugin manager's
build step: it downloads the prebuilts for your platform when the checkout is
on a release tag, and otherwise builds from source. Every snippet
below pins the latest release so you get the prebuilt; drop the pin to follow
`main`, which builds from source and needs the compiler from Requirements.

First install takes a few seconds for the download, or a few minutes when it
builds from source.

Every snippet calls a bare `setup()`, which leaves Watch, Suggest and keymaps
off. [First run](#first-run) covers checking the install and turning them on.

### lazy.nvim

```lua
{
  "TheRickyZhang/vimficiency",
  version = "*",
  build = "./scripts/install.sh",
  lazy = false,
  config = function()
    require("vimficiency").setup()
  end,
}
```

If you update the plugin and start seeing an "ABI mismatch" error on load,
the shared library is stale against the new FFI bindings — run
`:Lazy build vimficiency` to reinstall it. For "could not load libvimficiency"
and other startup problems, see
[Troubleshooting](doc-src/14-troubleshooting.md).

### packer.nvim

```lua
use {
  "TheRickyZhang/vimficiency",
  tag = "*",
  run = "./scripts/install.sh",
  config = function() require("vimficiency").setup() end,
}
```

### vim-plug

```vim
Plug 'TheRickyZhang/vimficiency', { 'tag': '*', 'do': './scripts/install.sh' }
```

…then in your Lua config: `require("vimficiency").setup()`.

### Manual build

```bash
git clone https://github.com/TheRickyZhang/vimficiency
cd vimficiency
git checkout "$(git describe --tags --abbrev=0)"
./scripts/install.sh
```

Or configure CMake yourself; this builds only the library and the journal
scorer `:Vimfy stats` runs, in Release:

```bash
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Release -DVIMF_DEBUG=OFF
cmake --build build -j --target vimficiency vimfy_journal
```

Then put the checkout on your `runtimepath` and call
`require("vimficiency").setup()` from your config.

The library is loaded from `build/` in the checkout. If you built it somewhere
else, point at it; the checkout still has to be on `runtimepath`:

```bash
export VIMFICIENCY_LIB_PATH=/path/to/build/libvimficiency.so   # .dylib on macOS
```

## First run

Run `:checkhealth vimficiency`. It reports whether this Neovim has `CmdAtom`,
whether the native library and journal scorer loaded, and whether `setup()` ran.

A bare `setup()` is enough for Recall and Mark. It leaves these off:

- **Watch:** `:Vimfy watch` raises an error until `setup()` gets a `watch` table.
- **Suggest:** nothing fires until you run `:Vimfy suggest on` or give
  `auto_suggest` a trigger.
- **Keymaps:** none are defined.

```lua
require("vimficiency").setup({
  watch = { idle = { ms = 3000 }, cooldown_ms = 5000 },
  auto_suggest = { idle = { ms = 3000, window = "3s" } },
})
```

[`examples/config.lua`](examples/config.lua) is a complete lazy.nvim spec with
the options laid out, Watch enabled and a set of `<leader>v` keymaps. Use it in
place of the install snippet to start from a full setup.

## Usage

vimficiency organizes work around **sessions** — captures of (start state, keys typed, end state) that the optimizer scores. Sessions form a 2×2 over how they start and end:

|                   | **Manual end**                | **Auto end** (idle)         |
|-------------------|-------------------------------|-----------------------------|
| **Manual start**  | **Mark** — `:Vimfy start a` … `:Vimfy finish a` | **Watch** — `:Vimfy watch a`            |
| **Auto start**    | **Recall** — `:Vimfy recall 6` / `recall 3s` | **Suggest** — fires while you edit      |

Mark and Recall work as soon as `setup()` has run. Watch and Suggest need the
configuration in [First run](#first-run).

Recall is always on, so the lowest-friction entry point is:

```vim
" ... edit something ...
:Vimfy recall 6     " analyze the last 6 command atoms (or 'recall 3s' for time)
:Vimfy view @       " animate the suggested sequence for that session
```

A command atom is one complete action: `w`, `dw` and `itext<Esc>` each count as
one. `@` is the last finished session, which stays put while recall windows
like `6` move as you keep typing.

For the full set of commands, saved sessions and pins, configuration, and the effort model, see the user guide.

## Documentation

- **User guide:** [`doc-src/README.md`](doc-src/README.md) — installation, the four session types, keymap contract, configuration, effort model, troubleshooting.
- **In-editor:** `:help vimficiency` (generated from `doc-src/`).
- **Limitations:** [`doc-src/13-limitations.md`](doc-src/13-limitations.md) — what the optimizer cannot model.
- **Internals:** `dev/` — implementation notes on the optimizer, FFI conventions, replay precompute, etc.
- **Talk:** [slides (PDF)](https://therickyzhang.github.io/vimficiency/docs/talk.pdf) — motivation, the algorithm, and a code trace from command to result.

## How it works

A session gives the optimizer an initial buffer, a goal buffer, the cursor, and
what the user typed. Finding something shorter is two problems: a **partition**
of the change into planned edits, priced by a coarse keystroke heuristic, and a
**shortest-path search** over editor states that realizes each planned edit
with exact Vim semantics.

The planner lays the initial text against the goal on a grid, prices every
delete, move and type step with counted Vim commands, and seals long unchanged
runs so its work scales with the change rather than the buffer:

https://github.com/user-attachments/assets/bec6105f-1966-486e-b6d6-3f7fc48c2f74

The search then turns each planned edit into keystrokes with three A* searches
(navigation, transform, composition) over a Vim simulator verified against a
headless Neovim, priced by a per-key effort model. This recording follows the
search on an earlier five-region partition:

https://github.com/user-attachments/assets/737cf2df-1d26-47b9-b947-d5159b5b586b

The full explanation, with interactive widgets that run the real planner on
text you type, is on the docs site:
**[How it works](https://therickyzhang.github.io/vimficiency/docs/how-it-works/)**.

## License

MIT — see [LICENSE](LICENSE).
