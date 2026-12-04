# Inline benchmark parameter investigation

In an Arch Linux CMake build with GCC 15.2.1, C++23 and a static `vimfy_core.a`, two inline parameter factories passed directly to `runUnifiedBenchmark` appeared to return corrupted `NavOptimizerParams`. The pruning flag showed 160 or 224, sometimes matching loop counters 1, 5, 10, 15 or 20. The second factory showed 96 or 16. The find threshold was zero instead of three and diagnostic output from the factories was absent.

Changing the factories to `static` coincided with recovery. A minimal comparison, a template/loop variant, a multi-file static-library build with and without Google Test, and a test using project headers all passed with either linkage. The original benchmark later passed with `inline` too. [Benchmark](../../../tests/Benchmarks/NavOptimizerBench.cpp)

Possible causes included stale build artifacts, differing definitions across translation units, include order, template instantiation or a compiler defect. The investigation produced no reproducible failure and no compiler report. A fresh build of the affected target is a practical next comparison if the symptom recurs.
