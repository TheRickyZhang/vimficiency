# Approval tests

Use an approval fixture when a maintainer can judge the complete production output more readily than a list of field assertions. Prefer concise text that makes its structure visible without additional labels. Follow comparable fixtures or ask the maintainer when the canonical format is unclear. Most snapshots cover C++ output. A Lua-facing format can warrant a snapshot on the same grounds.

Run the suite or give it a GoogleTest filter.

```sh
scripts/vimfy_tests approval 'VimDiffApproval.*'
```

Review the diff for every outstanding `.received.txt` and `.received.md` under [fixtures](fixtures/). Once all the changes are intentional, accept and rerun the suite with `scripts/vimfy_tests approval --approve`. On a failing filtered run, `--approve` still copies **all** outstanding received fixtures.
