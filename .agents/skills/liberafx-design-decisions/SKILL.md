---
name: liberafx-design-decisions
description: The product and design decisions made with the user for LIBERA FX, by area — drawing and Render Graph, runtime and speed, domains (Field, Topology, Point Sets, Attribute, extensibility), authoring and formats, engines and samples. Read the matching reference before designing, implementing, reviewing or documenting a feature in that area, and record every new decision here the same day.
---

# LIBERA FX design decisions

These are decisions the user made, not suggestions. A design, an implementation, a review or a page that goes against one of them is wrong until the user changes the decision. Each line says what was decided, the issue or date, and a short reason, so the decision can be applied again without asking.

The aim behind all of them, with six questions for every new feature: `docs/design/vision.md` (#78).

## Where to look

| Area | Reference |
|---|---|
| Drawing: Render Graph, renderers, matrices, materials, per-view work, sort order, render targets | [references/drawing.md](references/drawing.md) |
| Runtime and speed: VM, optimizations, determinism, threads, time steps, budget, quality and LOD, spawning | [references/runtime.md](references/runtime.md) |
| Domains: Field, Topology, Point Sets, Attribute, Constraint, motion graphics, extensibility | [references/domains.md](references/domains.md) |
| Authoring and formats: versions, nodes, editor, project settings, engine resources, Live Game, terms | [references/authoring.md](references/authoring.md) |
| Engines, samples and documentation site | [references/engines-and-samples.md](references/engines-and-samples.md) |

Decisions about **how the work is done** live in the process skills, not here:

| Kind | Skill |
|---|---|
| Batches, agents, landing, issue labels, closing issues, CI watch | `liberafx-coordinator` |
| A new feature's promises (domains independent, contract first) | `liberafx-new-feature` |
| An issue end to end | `liberafx-issue-delivery` |
| Engine targets and versions, Core vs engine split, coding rules | `liberafx-cross-engine-feature` (§0 for engines) |
| Where a file goes: top folders, feature folders shared by Core and the engines, public headers, moving files | `liberafx-file-placement` |
| Tests, engine runs, locks, timings, captures | `liberafx-local-test-suites` |
| Docs: what to update, top page, Pages | `liberafx-docs-sync`, `liberafx-documentation` |
| Releases | `liberafx-distribution-ci` |
| Architecture (one `.lfxp`, faithful execution, Render Graph) | `.agents/rules/liberafx-architecture.md` |

## Recording a new decision

1. When the user decides something, write it in the matching reference the same day: one bullet, **what** (with the issue number and date), then **why** in one short clause. Also comment it on the issue.
2. A later decision replaces the old line; do not keep both. Write "(replaces …, date)" only when the change is easy to get wrong.
3. Public text: no names of anyone's past employers, engines or projects, no personal details. Describe experience generically ("past game projects").
4. Progress, commit hashes and "who is doing what" do not belong here — they go on the issue.
5. Keep each file under about 1000 lines; split a reference by topic when it grows.
