# C++ style

Use Google C++ style with two-space indentation, attached braces, `#pragma once`, west `const` and left-binding references and pointers. Early returns are encouraged. Implementation files may use `using namespace`.

## Names

| Construct | Convention | Reason for local deviations |
|---|---|---|
| Functions and public struct fields | `camelCase` | Existing function naming convention |
| Compile-time constants and macros | `UPPER_SNAKE_CASE` | The few macros use the `VIMF` prefix, so collisions are unlikely |
| Scoped enumerators | `PascalCase` | The enum already provides the namespace |
| Classes, structs, template parameters and namespaces | `PascalCase` | A single capitalization convention keeps qualified names readable |
| Private members | Trailing underscore | |
| Source files | `PascalCase.cpp` or `PascalCase.cppm` | The original decision deferred reconsidering filename case until Windows support |

## Types and linkage

- Use scoped enums, `using` aliases and `static_cast` for ordinary conversions. Prefer value semantics. Use `auto` for iterators, lambdas and complex types. Spell out simple types.
- Use a struct for data and a class when encapsulation protects meaningful invariants. Either can have private members.
- Assert internal invariants. For expected failures prefer a sentinel when it is unambiguous and a typed error when a caller needs the reason. [Error handling at the FFI](history/architecture-decision-record.md#error-handling-at-the-ffi)
- Match a module's declaration and filename. Put necessary textual includes in its global module fragment, followed by the named module declaration, `import std.compat;`, and project imports. Use one export block in the interface. Put out-of-class member definitions after it. Place file-local helpers in an anonymous namespace.
- A member defined in-class in a named module loses the usual implicit inline behavior. Searches measured 1.2–2.5× slower before the project required explicit inline. Move definitions intended for out-of-line calls into the implementation unit. [CI inline check](../scripts/lint-module-inline.sh)
- Use `//` for a non-obvious reason, invariant or workaround. [Comment policy](decisions.md#format-conventions)

Put tests under `tests/` near their source counterpart. Use PascalCase fixture and test names. The fixture-name check detects a test fixture sharing a production type's name. [Fixture check](../scripts/check-test-fixture-names.sh)
