# Vimficiency

- Investigate Vim behavior against NeovimOracle in tests/Debug. Check candidate viability when generating an edit.
- Run focused regressions locally. Leave long test runs to the maintainer.
- Record open topics, known gaps and deferred decisions in `dev/todo.txt`, not only in private notes. Put long write-ups in `dev/architecture/todo.md`. Delete items when done.
- `vimfy_quality` (tools/Quality) is the source of truth for whether an optimizer change gives better answers. Do not write a one-off script for this; extend the tool if it lacks a measure.
  - Use a Release build. Save a run before the change and one after, then compare: `vimfy_quality run base.tsv`, `vimfy_quality run new.tsv`, `vimfy_quality compare base.tsv new.tsv`. For a parameter, use one build and `--set scope:key=value`.
  - Every run solves the same frozen problems, `quality/problems.jsonl` in the plugin's data directory. Never replace that file. `vimfy_quality freeze --problems <file>` picks another set from the current history.
  - Report cost with its 95% interval, answers lost, and states explored, for moves and edits. Report sessions and the journal separately and never pool them: sessions are the better data but few, the journal is cut at arbitrary points. An interval that includes 0 is no clear change. A change that explores more should beat the base at a lower `distanceWeight` that explores as much.
  - Problems and runs come from private history. Keep them out of the repo. Speed is measured by `vimfy_benchmarks`.
- For a shipping PR, coordinate the CMake version bump, user-facing release summary and exact main-commit tag with the maintainer.
