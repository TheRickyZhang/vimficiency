# Coverage-guided fuzzing

Use a coverage-guided campaign to investigate a selected property over a longer run. Build a separate Clang tree so the core and test executable share sanitizer coverage and ASan instrumentation.

```sh
cmake -G Ninja -B build_fuzz -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DFUZZTEST_FUZZING_MODE=on -DVIMF_BUILD_TESTS=ON
cmake --build build_fuzz --target vimfy_property_tests
./build_fuzz/tests/vimfy_property_tests --list_fuzz_tests
```

Run one property with a time or iteration budget.

```sh
VIMFY_BUILD_DIR=build_fuzz VIMFY_FUZZ_FOR=10m scripts/vimfy_tests property VerifyCharOperators.CharOperatorsMatchOracle campaign
FUZZTEST_MAX_FUZZING_RUNS=200000 ./build_fuzz/tests/vimfy_property_tests --fuzz=VerifyCharOperators.CharOperatorsMatchOracle
```

Pass `--corpus_database=<dir>` to the binary to choose a persistent corpus. On a finding, retain the reproducer path FuzzTest prints. `FUZZTEST_REPRODUCERS_OUT_DIR` selects the output directory. ASan includes the oracle's IPC code. Neovim runs as a separate process. If leak reports obscure an earlier finding, temporarily use `ASAN_OPTIONS=detect_leaks=0` to isolate it.

On a FuzzTest upgrade, compare the root instrumentation with the dependency's `cmake/FuzzTestFlagSetup.cmake`. Flags applied only to the test target miss the code the campaign is trying to explore. [Root build configuration](../../CMakeLists.txt)
