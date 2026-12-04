# Myers diff separation

Short matches can be coincidental. Newlines can separate independent edits,
while common indentation can join unrelated lines. The planner uses word and
line boundaries to distinguish these cases. [Rules](../src/Optimizer/DiffPlanner/MyersDiff.cpp) · [Regression cases](../tests/Unit/DiffPlanner/DiffStateTest.cpp)

Myers can align an original newline with the first of two goal newlines.
Only after alignment are both adjacent insertions visible for merging.
Merging deletions across that same boundary would turn them into a replacement
and remove deletion commands from the optimizer's choices.
