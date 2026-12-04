# Boundary logic

A motion that works in a slice can land elsewhere in the parent buffer. Navigation needs offsets to rule out those paths. Transform also needs the protected characters because an operator can promote a character selection to a whole-line edit. Check the resolved range before offering the edit. [Boundary types](../../src/Boundary) · [Navigation regressions](../../tests/Unit/NavOptimizer/BoundaryTest.cpp)
