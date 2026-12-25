# Vim operator edge cases

The matching delete and change can have different geometry. An exclusive motion reaching column zero on a later line can promote to linewise. A linewise change leaves an insertion line and can preserve the original indentation. A characterwise deletion that joins two lines can also leave a different number of lines in Normal and Insert modes. A shared motion endpoint alone cannot tell the optimizer which shell remains for typing. [Edit resolution](../../src/VimCore/VimEditUtils.cpp) · [Transform replay regressions](../../tests/Unit/TransformOptimizer/RegressionTests.cpp)

The same distinction matters for `dw`. From a word it can consume trailing blanks that `cw` would leave behind. A terminal `dw` followed by `i` preserves the delete's geometry. At a protected suffix the actual Insert cursor still has to be a valid typing position. [Change goal handler](../../src/Optimizer/TransformOptimizer/ChangeGoalHandler.cpp)

Linewise deletion can read a desired column carried in from an earlier vertical motion, while a linewise change can supply indent bytes before the first typed character. Verify the resulting cursor and text together when changing these conversions. [Entry curswant cases](../../tests/Unit/TransformOptimizer/EntryCurswantTest.cpp) · [Autoindent replay cases](../../tests/Unit/TransformOptimizer/AutoindentManualTest.cpp)
