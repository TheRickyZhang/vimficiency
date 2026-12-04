# Interactive Explore

The scratch tab starts from the recorded session so later changes to the source file cannot change the exercise. Neovim executes both free input and suggestions. The backend sees the resulting text, cursor and mode for either input path. This keeps a user's progress independent of how many recommendations the menu showed. [Snapshot acceptance](../../tests/Unit/Explore/NativeFlowTest.cpp) · [UI recovery](../../tests/lua/explore/flow_restore.lua)

## Phase machine

A planned edit has two buffer fenceposts. Navigation can land inside the edit's range without landing where a Transform can execute. After each accepted action, derive the next phase from the actual landing and remaining edit. An Insert exit advances to the next edit only after the new text matches the second fencepost and the cursor is valid. Once all edits have advanced, only motion to the final cursor remains. [Phase transitions](../../src/Explore/Explore.cpp)

A replacement can take several actions, including a delete followed by an insertion. Undo should return to the state before that replacement. Keeping partial delete and Insert states out of the committed history makes that possible. A settings change can preserve those checkpoints when the new plan has the same fenceposts. [Checkpoint cases](../../tests/Unit/Explore/NativeFlowTest.cpp) · [Live plan cases](../../tests/lua/explore/live_plan.lua)
