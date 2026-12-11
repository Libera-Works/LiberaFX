---
name: liberafx-issue-delivery
description: Triage and deliver LIBERA FX GitHub issues or batches, track dependencies, define acceptance criteria, and decide whether an issue is ready to close.
---

# LIBERA FX issue delivery

1. Read the issue and relevant comments and linked work before coding. Turn each agreed requirement into an observable outcome, and separate explicitly deferred scope from unresolved blockers. Reconcile the issue with the current implementation; a merged commit or closed label is not evidence that every requirement works.
2. For batches, track each issue and its actual prerequisites in session todos. Identify shared contracts and files (CMake, test runners, graph mappings, and localization dictionaries) before parallel edits. Give each shared file one owner; integrate dependent changes in order rather than running competing builds against the same intermediates.
3. Keep acceptance evidence per issue: what changed, what was checked, and what is pending. Build-only means build-only: do not infer permission to run tests or launch the editor or engine. Distinguish source review, build, automated behavior, and observed editor or engine behavior. Use `liberafx-engine-acceptance` when an engine-side result is material.
4. Report partial delivery against each unmet criterion, with the missing prerequisite or evidence. Do not silently simplify the feature or substitute a successful build for UI, persistence, runtime, or engine acceptance.
5. Treat commit, push, Issue close, and Project status changes separately; follow the user's authorization or the agreed workflow for each. Avoid auto-closing keywords while required work remains. When authorized, record the exact commit or run and concise evidence, then confirm the Issue and any requested Project update independently.
6. Cadence: write → commit → write → commit → … → test once → push. Before each commit only check that the code compiles; run the impacted test suites (and engine checks) once before the push, fix failures in new commits, then push. Do not test after every commit.
7. Integrate worker-agent branches (`worktree-agent-*` and similar) by rebasing them onto `main` and fast-forwarding (`git rebase main`, then `git merge --ff-only <branch>` on `main`); never create merge commits. Delete the branch and remove its worktree (`git worktree remove`, `git branch -d`) as soon as it is on `main`. Briefing, conflict and post-merge details: `liberafx-agent-integration`.
8. Design conversations with the user belong in the issue. Post each proposal or decision as a Japanese comment: the trigger, the proposal, why, and new "決めること" checkboxes. When a later message changes the design, post a short superseding comment rather than editing the old one. Keep future and vision issues (post-RC) out of the active loop.
