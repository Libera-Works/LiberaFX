---
name: liberafx-structural-refactoring
description: Refactor large LIBERA FX C++ Runtime or C# Editor files, split built-in node implementations, and remove anonymous namespaces while preserving public behavior.
---

# LIBERA FX structural refactoring

- Split by responsibility and dependency direction, not line count. Map entry points, state ownership, sibling call sites, and build consumers before moving code. Keep one coherent move per change so regressions are attributable.
- For built-in nodes, keep registration, stable IDs, and any order-dependent tables easy to find. Put implementations in files grouped by node family and share only helpers that multiple families need.
- When removing an anonymous namespace, preserve encapsulation and linkage. Do not export new C ABI symbols, make private implementation headers public, or pull engine code into portable Core.
- **No anonymous namespaces in `Core/Source`.** Unreal compiles Core through `LbUnreal<Name>.cpp` wrappers (written by `python Tools/Write-CoreWrappers.py`) and may merge several of them into one unity translation unit, where every anonymous namespace (and every `static` helper) of those files shares one scope.
  - File-local helpers go in a per-file namespace named after the file: `Lb<Name>.cpp` uses `<name_in_snake_case>_detail` (`LbInteropLiveGame.cpp` → `interop_live_game_detail`), nested in whatever namespace the helpers sat in before. Close it with `} // namespace <name>_detail` and follow with `using namespace <name>_detail;` so the file reads as before.
  - A second block of the same file in a different enclosing namespace that can see the first gets its own suffix (`interop_adapters_c_detail`).
  - Helpers that genuinely cross files go in a shared internal header namespace (`liberafx::<area>::detail`), not in a per-file one.
  - The using-directives stay visible to the files after it in a unity unit, so two files may still clash on the same name with the same signature. Qualify the uses outside the detail namespace (`spawnable_package_detail::Reader(...)`) or rename. Never put a file-scope `using namespace` of a public namespace in a Core file Unreal compiles; open it inside the function bodies instead (`LbRibbonDraw.cpp`).
  - Check with `cmake -S Core -B <dir> -DLIBERAFX_UNITY_CHECK=ON` and build `liberafx_unity_check liberafx_unity_check_reverse`: they compile exactly the files the Unreal wrappers include as one translation unit, in order and reversed. CI runs them with Clang. The C ABI files (`LbInterop*.cpp`) are not in Unreal's set and still share helper names (`guarded`, `copyOut`, `copyText`, `nextHandle`); they only need to be unity-safe if an engine starts compiling them.
- Preserve editor bindings, command and undo semantics, saved identifiers, runtime ABI, and evaluation order. Update explicit source lists and linked converter or engine builds when files move; inspect those consumers rather than assuming the primary editor build covers them.
- Follow the debugging style in `概要書.md`: use multiline braced `if` and `for` bodies, including guards and one-statement bodies. Limit formatting to touched code; do not hide behavioral changes in a mechanical move.
- Scope validation to user authorization. If only a build is authorized, check the affected targets without running tests or launching apps. For authorized behavior tests, select the existing cases that cover the moved boundary and use isolated output directories.
