# Buffer slicing in optimizers

A movement search can take a short route that overshoots its destination, such as `$b` or `}k`. Padding gives it room to do so without searching the whole file. Transform needs the exact deleted region and its protected neighbors because a motion that would change either neighbor cannot replay the requested edit. [Composition motion window](../../src/Optimizer/CompositionOptimizer/CompositionMotionSearch.cpp) · [Transform boundary](../../src/Boundary/TransformBoundary.cppm)

## Boundary vs Target Range

The target interval specifies acceptable landings. The boundary describes the actual navigable subset. Substituting the target for the boundary could make `$` appear to land at the last edited character when Neovim would land at the end of the line. Preserve the cursor's desired column when remapping line numbers. [Nav boundary cases](../../tests/Unit/NavOptimizer/BoundaryTest.cpp)

Session capture can observe several commands before observing their net text change. After a height change, using the smallest observed height avoids counting potentially changed lines as untouched suffix context. The request builder can then trim genuinely matching rows on each side of the change and apply the session's padding and size limit. [Search region cases](../../tests/lua/search_region.lua) · [Capture history](../../tests/lua/capture/buffer_history.lua)
