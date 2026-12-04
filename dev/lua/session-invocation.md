# Session kinds and output

The trigger chooses the kind at session creation. A finished suggestion identifies the trigger that promoted its Recall record. [Kind invariants](../../tests/lua/session/kinds.lua) · [Watch lifecycle](../../tests/lua/session/watch.lua) · [Suggestion triggers](../../tests/lua/capture/auto_suggest.lua)

## Handles

Use `alias`, `filename` or `alias_or_filename` according to what a command accepts. Recall aliases rotate, so deferred mutations need the resolved session id. The workspace's named-session cap guards against runaway accumulation. [Alias grammar and selectors](../../doc-src/11-commands.md#aliases-and-filenames) · [Resolution order](../../tests/lua/session/workspace_storage.lua) · [Retention](session-storage.md#indexing)

Review manual finish output in the [approval fixtures](../../tests/Approval/fixtures/) and the replaceable auto-suggest notice in the [suggestion listener](../../lua/vimficiency/capture/auto_suggest.lua).
