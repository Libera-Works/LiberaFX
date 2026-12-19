---
name: liberafx-engine-differences
description: Record where Unreal Engine, Unity and Godot differ in LIBERA FX, in one place (docs/site/engine-differences.md, EN + JA). Use whenever a feature, test or doc change touches what one engine can or cannot do, when writing documentation that would mention a single engine's support or verification, when an engine gap is closed, or when asked which engines support something.
---

# LIBERA FX engine differences

## The rule

**Everything works the same in Unreal, Unity and Godot unless
`docs/site/engine-differences.md` says otherwise.** Supported-everywhere needs
no words. Only real gaps are written down, and only on that page
(`docs/site/engine-differences.md` and `docs/site/ja/engine-differences.md`).

Feature pages, node help, MCP descriptions and the operator skill do **not**
say "works in Unreal, Unity and Godot", "verified by tests in …", "not yet
tested in Godot" or "Unity and Godot only". When a feature page needs to
point at a gap, it links the page:

- EN: `See [Engine differences](engine-differences.md) for what differs between engines.`
- JA: `エンジンごとの違いは[エンジンごとの違い](engine-differences.md)を参照してください。`

## What goes where

| Kind of text | Where |
| --- | --- |
| A feature cannot be done in an engine | Row in the table: ✗ |
| Implemented, but no test ran in that engine | Row: ? |
| Works with a limit in that engine (one camera, drawn after tone mapping, …) | Row: △ |
| Renderer/backend requirement of one engine (Godot Compatibility, …) | Row, with — for engines it does not apply to |
| The same result reached a different way (Blueprint event instead of a C# callback, explicit binding call) | "Same feature, different call" list on the page, not the table |
| How to do it in each engine (API names, component names, setup steps, per-engine tables of how something is captured) | Stays on the feature page; it is usage, not a difference |
| Engine versions, platforms, release checks | `engine-integration.md` "Verification boundaries" and release notes |

Pages that are about engines by nature (`engine-integration.md`,
`production-workflow.md`, `getting-started.md` install notes, engine-specific
tutorials) keep their per-engine instructions.

## Page format

- Table columns: Feature (linked to its page/section) | Unreal | Unity | Godot,
  marks only: ✓ supported, ✗ not supported, ? implemented but not verified,
  △ works with a limit, — not applicable. Legend line under the table.
- **Notes**: one bullet per row, "**Feature, Engine:** why / what exactly".
- **Same feature, different call**: bullets with the per-engine call and a link.
- EN and JA say the same thing; JA in natural Japanese.

## Before adding or changing a row

1. Find the code that decides it: `Runtime/Integrations/Unreal/`,
   `Runtime/Integrations/Unity/`, `Runtime/Integrations/Godot/` (adapters,
   bindings, `USAGE.txt`) and the shared `Runtime/Core/`.
2. For ? (not verified), look for the engine's tests (Unity `Editor/Tests`,
   Unreal automation tests, Godot test hooks/scenes). If a test exists, it is
   ✓, not ?.
3. Is it really a gap, or only a different way? A different way goes to
   "Same feature, different call".
4. Do not launch engines to check (ask the user first, per repository rules).

## When a gap closes or appears

- Gap closed (feature added, test added): delete the row and its note in EN
  and JA. Do not leave a ✓-only row.
- New gap (a feature lands in one engine first): add the row in the same
  change as the feature; do not mention it on the feature page.
- When editing any page, remove stray support/verification sentences you find
  and move real gaps to this page.

## Verify

- `python Tools/Test-DocumentationLinks.py` (row links and section anchors).
- Search for strays: `grep -n -i -E "unreal|unity|godot" docs/site/*.md docs/site/ja/*.md`
  and check each hit outside the engine pages is usage, not a support claim.
