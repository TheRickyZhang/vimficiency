# Keyboard effort

The parser's motion vocabulary and the optimizer's search set serve different
purposes. Viewport-dependent commands can have a spelling and a typing cost
even when Vimficiency cannot predict where they land.

Merging two effort totals needs only the bigram at the join. A metric that
depends on a longer history would invalidate both constant-time merging and
prefix subtraction. [Effort decomposition tests](../../tests/Unit/Misc/EffortDecompositionTest.cpp)
