# Script usage

## Dependency graph

With LuaFileSystem and Graphviz installed, generate the directory-level include graph from the repo root.

```sh
lua scripts/dep-graph.lua > deps.dot
dot -Tsvg deps.dot -o deps.svg
```

## Generating `:help vimficiency` locally

Install Pandoc and clone the CI-pinned panvimdoc release once. Set `PANVIMDOC_DIR` if the checkout is elsewhere.

```sh
git clone --depth 1 --branch v4.0.1 https://github.com/kdheepak/panvimdoc.git /tmp/panvimdoc
./scripts/build-vimdoc.sh
```

Edit chapters under `doc-src/`. Only filenames matching `[0-9][0-9]-*.md` enter vimdoc. When changing conversion options, keep the [local wrapper](../scripts/build-vimdoc.sh), [PR check](../.github/workflows/vimdoc-check.yml) and [generation workflow](../.github/workflows/vimdoc.yml) in sync.

Keep one help file while tags make chapters easy to navigate. Reconsider splitting when a topic needs a standalone page or when the file grows past roughly 2,000 lines and navigation becomes difficult.
