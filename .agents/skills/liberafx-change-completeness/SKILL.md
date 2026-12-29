---
name: liberafx-change-completeness
description: Finish a LIBERA FX change completely — no old UI, dead code, stale docs, old numbers or leftover names behind it. Use before calling any feature, replacement, removal, default change or UI rework done, when reviewing a branch, and when asked to find leftovers of an old design.
---

# LIBERA FX change completeness: leave nothing old behind

A change is done when **nothing still describes or does the old way**. Typical
leftovers this skill exists for:

- the new UI was added but the old button, palette or panel is still there (or only hidden);
- a default changed (256 → 16 prepared hosts) but one page still says 256;
- a version policy changed (UE 5.7 → 5.8/5.9) but `USAGE.txt` still says "use 5.7";
- the docs page still says the opposite of the new behaviour ("an entry never changes its Target by dragging") while only the screenshots were refreshed.

Use together with `liberafx-docs-sync` (what each kind of change must update)
and `liberafx-documentation` (how to write it).

## 1. Write the "old → new" list first

Before or right after the change, write down every name and number that the
change makes old, in both languages:

| Kind | Examples |
| --- | --- |
| Code identifiers | class, method, node kind, parameter id, enum value, control `Name` |
| UI labels | menu, button, card, inspector label — EN **and** JA text from `Editor/Assets/Translations` |
| Translation keys | `Procedural.Palette.*`, `Cpu.Flow.RemoveRenderer` |
| Numbers and defaults | capacities, limits, versions, timings (`256`, `5.7`, `4.7.2`) |
| Terms in prose | "palette", "left list", "Distortion Renderer card", 「左の一覧」 |
| Files | screenshots, samples, fixtures, design notes about the old way |

This list drives the sweep. Keep it in the commit message or the handover note.

## 2. Sweep for every old item

For each entry, search the whole repository (skip `docs/site/releases/**`,
past release notes and dated "passed on …" records, which stay as history):

```
git grep -n -i -e "<old name>" -e "<old JA label>" -- . ':!docs/site/releases' ':!docs/site/ja/releases'
git grep -n -w "<old number>" -- docs Plugins/*/USAGE.txt README.md SDK
```

Then, for each hit:

- **Code**: delete the old path. Do not keep an unused control, a hidden
  (`IsVisible = false`) old panel, a dead branch, a "legacy" fallback or an old
  reader (prerelease rule: tool = runtime, no old-format readers). Remove
  translation keys, icons, styles and node JSON that nothing uses anymore.
- **Tests**: rewrite tests that drove the old UI to drive the new one; delete
  tests of removed behaviour; add a test for the new behaviour. A test that
  still finds the old control by name means the old control is still there.
- **Docs** (EN and JA): rewrite the sentence to the new behaviour; remove
  instructions that no longer work; check headings, anchors and links that
  pointed at removed sections.
- **Everything else that describes it**: node help, MCP `[Description]`,
  `Skills/liberafx-operator/**`, `.agents/skills/**`, engine `USAGE.txt`,
  `SDK/compatibility.json`, samples and their guides, design docs (mark a design
  note as superseded rather than leaving it to read as current).

## 3. Look for the old UI on screen

Text search misses UI built in code. For a UI rework also:

- open the changed views' code (`Editor/Views/**/*.cs`, `.axaml`) and check that the
  old controls' construction code is gone, not just skipped;
- list `x:Name`/`Name =` values in the changed views and confirm each is still
  used by the new layout;
- refresh the screenshots that show the changed area (`liberafx-documentation`)
  and look at them: an old control visible in a new screenshot is a leftover.

## 4. Done checklist

- [ ] Old → new list written; every entry swept; no hit left outside history.
- [ ] Old UI, code paths, keys, styles and assets deleted (not hidden).
- [ ] Docs EN and JA describe only the new behaviour; numbers and versions match the code and `SDK/compatibility.json`.
- [ ] Node help, MCP descriptions, operator skill, `.agents/skills`, `USAGE.txt` updated.
- [ ] Tests drive the new behaviour; removed behaviour has no tests left.
- [ ] Home cards (`docs/site/index.md`, `ja/index.md`) have plain text only — no code spans (the rendered-pages check rejects them).
- [ ] **No compiler warnings** (user, 2026-12-21): C# and C++, on Windows, Linux and macOS. CI and `Tools/Select-Tests.py` set `LIBERAFX_WARNINGS_AS_ERRORS`, which makes a warning an error (`Directory.Build.props`, `Core/CMakeLists.txt`). Fix the cause; do not switch a warning off without a written reason. Sources are UTF-8 without a BOM and MSVC gets `/utf-8`, so a PC with code page 932 builds without C4819.
- [ ] `python Tools/Test-DocumentationLinks.py` passes; the converter still builds. A file under `Editor/` that turns a graph into a package is named in `Converter/Compiler/EditorFiles.props`; `Converter/Cpu` needs no entry (#395).

Report what the sweep found and removed, so the reviewer can see the old way is gone.
