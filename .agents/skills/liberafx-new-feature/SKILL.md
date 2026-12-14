---
name: liberafx-new-feature
description: The promises every new LIBERA FX feature must keep before any code is written — especially that a big conceptual feature (a pillar such as Attribute, Field, Topology, Constraint or geometry) stays independent and works with the other pillars only by exchanging data. Read it when designing, proposing, writing an issue for, or reviewing a new feature.
---

# Promises for a new feature

Decided with the user on 2026-12-14. Read this before you design a feature,
write or rewrite its issue, or review someone else's design. Then follow
`liberafx-issue-delivery` (and `liberafx-cross-engine-feature` for runtime work).

## 1. Pillars stay independent and connect only through data

LIBERA FX is built from **pillars**: Attribute (values that belong to a point or
particle), Field (values evaluated from a position), Topology (which points join,
in what order, and their history), Constraint (moves positions back so links hold,
#193), geometry (Procedural Model as a simple SOP, #192) and drawing (Render Graph
and renderers). Every future big conceptual feature is a pillar too, and keeps
these rules:

1. **A pillar does one job.** Constraint only corrects positions: it does not make
   links (Topology does), add forces (Update and Field do) or draw.
2. **A pillar does not hold another pillar's job inside it.** No second copy of a
   mechanism another pillar already has. If you find one, plan to remove it
   (example: the Constraint Solver's own Chain / Grid links move to Topology).
3. **Pillars connect through explicit inputs and outputs** — ◆ topology names,
   Point Set names, Attributes, Tags, typed pins. No hidden dependency, and no
   pillar reads another pillar's internals.
4. **The order between pillars is decided in one place** and written down (for
   example Update → Constraint → Topology update → draw). A pillar does not
   reorder it on its own.
5. **Write the contract first.** Before any code, write in the issue and in
   `docs/design/<feature>.md`:
   - what it takes, and from which pillar;
   - what it gives, and to whom;
   - where it runs in the order;
   - the limits on CPU, GPU and each engine (Unreal, Unity, Godot);
   - what happens when an input is missing or empty.
6. **Prefer reconnecting pillars to adding a mechanism.** Many new effects are a
   new connection between existing pillars (#183: Point Set → Topology → Direct
   Ribbon with no particles). Look for that first.

7. **A new node is a pillar's entrance or exit, not a single-purpose effect node.**
   Adding one node to one feature adds one thing you can do; adding an entrance or
   exit to a pillar adds every combination with every pillar it connects to. Before
   adding a node, write which pillar combinations it opens. If it helps only one
   effect, first try to build that effect by connecting pillars, and add the node
   only when that cannot work. (Example: the hit shield in #192 needs only Copy to
   Points; everything else is existing Game I/O, Point Set, Topology and drawing.)

## 2. Check a design against the promises

Answer these in the issue before starting:

- Which pillar does this belong to, or is it a new pillar?
- Does it do anything another pillar already does? If yes, use that pillar instead.
- Are all its inputs and outputs explicit and named?
- Is its place in the order written down?
- Does it still work when each input is unconnected?
- For each new node: which pillar combinations does it open? If only one effect, why can connecting pillars not do it?

If an answer is "no" or "not sure", fix the design or ask the user before coding.

## 3. Also keep

- The architecture rules in `.agents/rules/liberafx-architecture.md` (one `.lfxp`
  format, faithful execution, Render Graph mandatory and generic).
- Core keeps the meaning; engines only carry it out (`liberafx-cross-engine-feature`).
- Prerelease: format versions stay 1, no old-format readers.
