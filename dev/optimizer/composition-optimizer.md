# CompositionOptimizer

Composition chooses how to reach and apply each planned edit. VimDiff prices the movement between regions and the typing saved by keeping them separate. Myers remains useful as a fast comparison when diagnosing a costly partition. [Planner decisions](diff-generation.md)

## Composition Logic

A landing inside a diff can miss every solved Transform start. In particular, a gap between solved starts can consume the navigation result quota before a reachable start on the far side is found. If the journal shows this shape, a hull interval with excluded positions would preserve the existing heuristic and directional pruning. A union of ranges would require changing both. [StartDistribution](../../tests/Debug/JournalNoResult.cpp)

A vertical movement can reach the right visible cell with a different desired column. Whether a transform can start there depends on what its first command reads. An exact-curswant goal lets Nav keep searching for a usable landing when all alternatives at that cell require it. [Entry curswant tests](../../tests/Unit/TransformOptimizer/EntryCurswantTest.cpp)

### Explore boundary

Explore consumes the transform and the fenceposts on either side of the same planned edit. A refactor can preserve every final sequence while breaking that association. [Planned edit view contract](../../tests/Unit/CompositionOptimizer/PlannedEditViewTest.cpp)

## J (Join Lines) Plans

A join can be cheaper than typing. Turning `aaa\nbbb` into `aaa bbb` can produce a diff scoped to `\nbbb` and ` bbb`. The physical `J` must begin on the line containing `aaa`. Composition can offer that start because it sees the full intermediate buffer. Requiring the join as the first action also makes the entry line valid from any column. If the first group needs a residual edit before a join, ordinary search handles it. [Join plan cases](../../tests/Unit/CompositionOptimizer/JoinLinesManualTest.cpp)

Partitioning source lines into target-line groups fixes each group's join count. Search need only compare the spellings and their residual transforms. A rough similarity test can save that search, except when one target line preserves text on both sides of the deleted newline. In that case the surviving pieces must meet regardless of similarity. A planner split between newlines can still prevent a single counted join across them. [Join plan construction](../../src/Optimizer/CompositionOptimizer/PlannedEditArtifacts.cpp)

## Quote/Bracket Motions

An earlier edit can introduce a quote or opener that takes precedence over the intended partner. Establish text-object eligibility against each intermediate buffer. Hidden rows can make a forward bracket search ambiguous even when the visible pair looks correct. [Delimiter context cases](../../tests/Unit/CompositionOptimizer/BracketQuoteContextTest.cpp)

## Insert-mode entries

A pure insertion has no deleted text from which to seed a Transform. Composition can instead activate an insertion from any position where the entry command reaches the same point. Line-open candidates depend on the chosen diff anchoring. A planner that keeps matching indentation can place an otherwise line-shaped insertion mid-line, where `o` and `O` cannot reproduce it. [Insertion cases](../../tests/Unit/CompositionOptimizer/PureInsertionManualTest.cpp)
