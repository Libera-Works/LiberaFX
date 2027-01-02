---
name: liberafx-issue-delivery
description: Work a LIBERA FX GitHub issue (or a batch) from reading it to closing it, calling the other repository skills at each step so nothing is missed — requirements, design decisions, implementation, leftovers, docs, tests, CI, landing and the closing comment. Use whenever asked to work on, continue, finish, triage or close an issue.
---

# LIBERA FX issue delivery

This is the top-level procedure for an issue. Each phase names the skill that
holds the details; read it at that phase. Do not skip a phase because the
change looks small — skipped phases are where leftovers come from.

## Phase 1 — Read and plan

1. Read the issue, every comment and linked work (`gh issue view <n> --comments`). Reconcile it with the current code: a merged commit or a closed label is not evidence that a requirement works.
2. For a new feature, check the design against `liberafx-new-feature` (domains stay independent and connect only through data; write the input/output contract first).
3. Turn each agreed requirement into an observable outcome (a checkbox). Separate deferred scope from blockers.
4. Open design questions belong in the issue: post a Japanese comment with the trigger, the proposal, why, and "決めること" checkboxes. A later change of mind gets a short superseding comment, not an edit. Do not start code that depends on an undecided point.
5. Decide who does what. If part of it goes to another AI or worker, follow `liberafx-parallel-work` (reserved areas, branch rules, handover note). For batches, track each issue and its prerequisites in session todos and give every shared file (CMake, test runners, graph mappings, localization dictionaries) one owner.

## Phase 2 — Implement

Read the skill for the area before editing:

| Area | Skill |
| --- | --- |
| Runtime feature across engines | `liberafx-cross-engine-feature` (engine policy in §0) |
| Shaders / `.lsl` | `liberafx-shader-sdk` |
| Editor UI | `liberafx-editor-ui` |
| Effects, samples | `liberafx-game-effects` |
| A new file, or a folder that mixes features | `liberafx-file-placement` |
| Large moves and splits | `liberafx-structural-refactoring`, then `liberafx-file-placement` §5 |
| Engine-visible behaviour | `liberafx-engine-differences` |

Cadence: write → commit → write → commit → … → test once → push. Before each commit only check that it compiles. Repository rules: no anonymous namespaces in Core (`<file>_detail`), `kLb` header constants, `python Tools/Write-CoreWrappers.py` after a Core `.cpp` was added, renamed or removed, files under about 1000 lines, no names from anyone's past employers in public text.

## Phase 3 — Leave nothing old behind

Run `liberafx-change-completeness`: write the old → new list (names, labels EN/JA, keys, numbers, versions, terms), sweep the repository, delete old UI and code (do not hide them), rewrite or delete tests of the old way.

## Phase 4 — Docs and descriptions

Run `liberafx-docs-sync` (what to update: pages EN+JA, node help, MCP descriptions, operator skill, `USAGE.txt`, navigation) and write with `liberafx-documentation`. Update design-doc progress notes when the issue is a stage of a plan.

## Phase 5 — Test

1. Select and run the impacted suites with `liberafx-local-test-suites` (`Tools/Select-Tests.py`). A small UI change (one view, its axaml, its translation) selects only that view's UI tests; check the printed layer and reason per test, and add unassigned files to the feature graph (`Select-Tests.py --check`). Hand full suite and engine runs to a lighter-model sub-agent with exact commands, paths and the known-failure list; keep root-causing on the main model.
2. Engine results that matter: `liberafx-engine-acceptance`. Build-only means build-only: do not infer permission to launch an engine or editor; ask before engine builds unless the session already allows them.
3. Run the whole gate, not just until the first failure, so every failure shows at once. Fix failures in new commits, then rerun what they touch.

## Phase 6 — Land and confirm CI

1. Worker branches: rebase onto `main`, fast-forward (`git merge --ff-only`), never a merge commit; delete the branch and worktree once on `main` (`liberafx-agent-integration`, `liberafx-parallel-work`).
2. Push, then **check the push CI** (`gh run list --branch main`) until every job is green, including the Documentation workflow. A red CI is part of this issue until fixed; jobs after a failing gate are skipped and hide more failures.

## Phase 7 — Close or report

1. When every checkbox is met with evidence, tick the boxes, post a Japanese completion comment (what changed, commits, what was tested where, what stays out of scope and where it went), then close the issue. Avoid auto-closing keywords while work remains.
2. If not complete, report per unmet checkbox: what is missing (prerequisite, evidence or decision). Do not substitute a build for UI, runtime or engine acceptance, and do not silently simplify the feature. New follow-up work gets its own issue or new checkboxes, linked from the comment.
3. Keep evidence per issue: what changed, what was checked (source review, build, automated test, observed editor/engine behaviour), what is pending.

## Final checklist

- [ ] Every requirement has a checkbox, and every checkbox has evidence.
- [ ] Decisions are recorded in the issue.
- [ ] Old UI, code, numbers and names swept (`liberafx-change-completeness`).
- [ ] Docs EN+JA, node help, MCP descriptions, operator skill updated (`liberafx-docs-sync`).
- [ ] Impacted suites and engine checks run; failures fixed.
- [ ] Landed on `main` by fast-forward; branches and worktrees removed.
- [ ] Push CI and Documentation workflow green.
- [ ] Issue closed with a completion comment, or a per-checkbox status report posted.
