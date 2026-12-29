---
name: liberafx-parallel-work
description: Run LIBERA FX work in parallel with a second AI (or person) that works on its own branch while the main session reviews, tests and lands it. Use when handing a task to another AI, when asked to review a branch made by another AI, or when deciding which areas a parallel worker may touch.
---

# LIBERA FX parallel work: worker branch, reviewer lands it

For the coordinator mode (main session only reviews and lands; fork agents do all the work, Core included), see `liberafx-coordinator`.

Two roles:

- **Worker**: another AI (or a person) that implements one task on its own branch.
- **Reviewer**: the main session. It reviews the branch, tests it on top of current `main`, rebases, lands it and pushes.

The worker never commits to `main` and never pushes `main`.

## 1. Before handing out a task

- **An issue with the label `並列禁止` runs alone** (user, 2026-12-22, #366): it touches files everywhere, such as a move of folders. While it is open and started, begin no other task, make no branch and land nothing else; before it starts, land or park what is running. A parked branch is rebased afterwards. Set the label on such an issue when you file it.
- Pick work that does not overlap the reviewer's current work. Ask the reviewer which areas are busy; by default these are **reserved for the main session**:
  - `Core/Source/**`, `Core/include/**`, `Plugins/**` (runtime, ABI, engine glue)
  - `.github/workflows/**` (CI) and `docs/site/releases/**`, `docs/site/ja/releases/**` (release notes)
  - anything an open main-session issue is changing right now (for example a #144 stage, #153)
- Good worker tasks: editor UI (`Editor/Views/`, `Editor/ViewModels/`, `Editor/Assets/Translations/`), editor-only models and services, documentation wording, small cleanups from a review, editor-contained issues.
- Heavy engine jobs take the **lock of their engine** (`Tools/liberatools/engine_lock.py`: `unreal`, `unity`, `godot`), so that only as many test runs per engine happen at a time as it has slots, while different engines run side by side. Compiling takes a slot of `compile`, never one of an engine. The packaging scripts and the engine test runners (`run-ue-tests.py`, `run-unity-verifications.py`, `run-godot-smokes.py`) take theirs themselves and wait while someone else holds it; `Select-Tests --run --include-engines` runs the engines and packaging side by side. Run any other engine command through `python Tools/Invoke-WithEngineLock.py --engine <unreal|unity|godot|compile> --purpose "<what>" -- <program> <arguments>`; check the holders with `--status`. A lock-taking script started inside that wrapper shares its parent's lock rather than waiting on it. The lock is freed when the process that holds it ends. Keep engine runs targeted while working on a feature (only the tests the change selects); run everything once when the work is integrated. All scratch goes under `G:\libera_agent_test_work_space\b<N>\<task>` (the folder of the batch, `liberafx-coordinator` §1.7), never drive C.

## 2. Worker rules

- Branch from current `main`: `feat/<issue>-<short-name>` (for example `feat/ui-142-review`). One topic per branch; several commits are fine.
- Follow the repository rules the reviewer will check (section 4). Read the matching skill first (`liberafx-editor-ui` for UI, `liberafx-docs-sync` for any user-visible change, `liberafx-change-completeness` before calling it done).
- Run the tests that cover what you changed (`python Tools/Select-Tests.py --base main --run --engines None`, see `liberafx-local-test-suites`). Update UI tests when you move or rename controls they look up by name or text.
- Fix review findings with **new commits on the same branch** (no force-push, no history rewrite), then hand over again.
- Do not rebase onto `main` yourself unless the reviewer asks; the reviewer rebases when landing.

### Handover note (give this to the reviewer)

```
Branch: feat/<...>   Head: <sha>
What: <one line per change>
Issues: #<n> (done / partly)
Tests run: <command> -> <result>
Not done / unsure: <...>
```

## 3. Reviewer steps

1. **Size and overlap**: `git log main..<branch>`, `git diff --stat $(git merge-base main <branch>) <branch>`. List files that `main` also changed since the merge base; those are the rebase risk.
2. **Read the code**, models and view-models first, then views. Look for behaviour bugs (wrong index or group, state not kept, two undo steps for one action), not only style.
3. **Check the rules** in section 4.
4. **Test on top of `main`, without touching the worker's branch**: `git worktree add G:\libera_agent_test_work_space\<task>\wt -b <task>-test <branch>`, `git rebase main` there. If a conflict is only because `main` already fixed the same thing, keep `main`'s side. Then hand the full .NET selection, shader-sdk, gpu-core, engine-parity, ctest, docs and packaging checks to a lighter-model sub-agent (`liberafx-local-test-suites`, "Delegate test runs to a lighter model"). `Select-Tests.py` stops at the first failure: ask it to run the remaining tiers too, so all failures show at once.
5. **Report findings** to the user as "must fix before landing" and "nice to fix", with `file:line` and a concrete fix. The worker fixes them on the branch; repeat from step 1 for the new commits only.
6. **Land**: when everything passes, fast-forward `main` to the tested rebased branch (`git merge --ff-only <task>-test`), push, and confirm the push CI goes green. Small fixes found during testing (for example a missing csproj link) may be committed by the reviewer on the test branch as a separate commit. Remove the test worktree and branch afterwards.
7. **Close** the finished issue with a completion comment (Japanese), per `liberafx-issue-delivery`.

## 4. Review checklist (what the worker must already satisfy)

- Nothing old left behind (old UI, dead code, stale numbers, old names in docs): `liberafx-change-completeness`.
- User-visible behaviour changed → docs EN **and** JA updated in the same branch (`liberafx-docs-sync`): the page text, not only the screenshots. Docs that now say the opposite of the new behaviour are a must-fix.
- Every UI string goes through `LocalizationService` with EN and JA keys; no literal `"Move Up"`-style headers, no raw enum names in combo boxes.
- Files stay under about 1000 lines (split by responsibility; generated files exempt).
- No empty or swallowing `catch`; catch only the expected exception types.
- One user action = one undo step (use the history's compound edit when an action makes several edits).
- `Converter/Compiler/EditorFiles.props` names the `Editor/Models/` and `Editor/Services/` files that belong to the library `LiberaFx.Compiler` (#395): a new type used by one of them must be named too, or the library stops compiling. The parts of a `partial` type are all in the library or all in the editor; what only the editor does with a class of the library is a class of `extension` members (`GpuParticleEditing`). A new `internal` type of the library is seen by the editor, the converter and the tests.
- Tests updated for moved/renamed controls; new behaviour has a test.
- No company, product or project names from anyone's past employment in public text.
- Commit messages describe what changed; agent commits end with the attribution line the session requires.
