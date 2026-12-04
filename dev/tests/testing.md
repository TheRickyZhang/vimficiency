# Testing guide

Choose the suite by the evidence needed. A concrete Vim regression belongs with its commands or optimizer in `tests/Unit/`. Use a property for generated inputs, Safety for malformed input or limits, and approval when reviewing the full production text is clearer than asserting fields. [Test targets](../../tests/CMakeLists.txt) · [Approval workflow](../../tests/Approval/README.md)

## Running tests

Configure once, rebuild after C++ changes, then run a focused filter or Lua file from the repo root.

```sh
cmake -G Ninja -B build -DVIMF_BUILD_TESTS=ON
cmake --build build -j
scripts/vimfy_tests unit 'EditPrimitiveTest.*'
scripts/vimfy_tests lua tests/lua/session/store_invariants.lua
```

Use `--gtest_list_tests` on a binary under `build/tests/` to find test names. The [editor helper](../editor/vimfy-test-helper.lua) builds the target and runs the test at the cursor.

## Generated cases

Give FuzzTest the lines, cursor, command and goal through its domain so it can shrink the failing case. Print enough of the converted input to reproduce it. [Diff round-trip property](../../tests/Property/DiffStateProperty.cpp)

To repeat an exploratory failure, use the printed seed with the same filter and budget. A time budget can stop the run at a different point in the same input stream.

```sh
FUZZTEST_PRNG_SEED="$printed_seed" scripts/vimfy_tests property 'InterpreterMatchesOracle.*' --for 500ms
```

Reduce the case in `tests/Debug/` and keep the regression as a unit test or an explicit corpus seed. Seed a rare case when it should run every time. [Coverage-guided campaigns](fuzzing.md)

## NeovimOracle

Compare buffer, cursor and mode at the first divergent command in `tests/Debug/Debug.cpp`. The C++ oracle uses zero-based positions. For search traces, enable `-DVIMF_TRACK_STATES=ON` and run the focused repro through `build/tests/vimfy_debug`. [Replay helper](../../tests/Utils/OracleReplay.cppm) · [Checking optimizer results](../../tests/Property/OptimizerResultChecks.cppm)

## Scoring signature

Investigate an unexpected signature change before replacing it. For a deliberate change in scoring, update the revision and check both Neovim and legacy signatures in Debug and Release. Add a reference window when a component can change the winning cost and the existing windows miss it. Keep the window below the node cap so search termination does not obscure the cost being tested. [Signature cases](../../tests/Unit/Journal/ScoringSignatureTest.cpp) · [Recorded versions](../../src/Versions.cppm)

For stored protobuf changes, use the schema fingerprint printed by the [Lua schema check](../../tests/lua/proto_schemas.lua). A changed field meaning also needs a format bump.

## Benchmarks

Compare Release builds with the same fixtures and let Google Benchmark control measured iterations. [Running and publishing benchmarks](../ci-and-benchmarks.md)
