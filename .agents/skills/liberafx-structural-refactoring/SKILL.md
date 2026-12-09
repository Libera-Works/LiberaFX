---
name: liberafx-structural-refactoring
description: Refactor large LIBERA FX C++ Runtime or C# Editor files, split built-in node implementations, and remove anonymous namespaces while preserving public behavior.
---

# LIBERA FX structural refactoring

- Split by responsibility and dependency direction, not line count. Map entry points, state ownership, sibling call sites, and build consumers before moving code. Keep one coherent move per change so regressions are attributable.
- For built-in nodes, keep registration, stable IDs, and any order-dependent tables easy to find. Put implementations in files grouped by node family and share only helpers that multiple families need.
- When removing an anonymous namespace, preserve encapsulation and linkage: keep TU-only functions `static` when appropriate, and use a named internal namespace for helpers that genuinely cross files. Do not export new C ABI symbols, make private implementation headers public, or pull engine code into portable Core.
- Preserve editor bindings, command and undo semantics, saved identifiers, runtime ABI, and evaluation order. Update explicit source lists and linked converter or engine builds when files move; inspect those consumers rather than assuming the primary editor build covers them.
- Follow the debugging style in `概要書.md`: use multiline braced `if` and `for` bodies, including guards and one-statement bodies. Limit formatting to touched code; do not hide behavioral changes in a mechanical move.
- Scope validation to user authorization. If only a build is authorized, check the affected targets without running tests or launching apps. For authorized behavior tests, select the existing cases that cover the moved boundary and use isolated output directories.
