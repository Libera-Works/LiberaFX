---
name: liberafx-coordinator
description: Run LIBERA FX development as a coordinator — the main session reviews, decides with the user, lands, pushes and closes issues, while background fork agents do all the implementation and testing, each in its own worktree and engine project copies. Use at the start of a working session, when asked to "work through the issues", when handing work to agents, or when landing an agent's branch.
---

# LIBERA FX coordinator workflow

The main session does **not** implement. It keeps the queue moving:

| Main session (coordinator) | Fork agents (workers) |
|---|---|
| Picks the next issues, asks the user for product decisions | Read the issue and the skills, design, implement |
| Writes one brief per agent and starts it | Run tests in their own engine copies |
| Reviews reports, sends corrections | WIP-commit, report via SendMessage |
| Rebases, checks, fast-forwards `main`, pushes | Never push, merge or edit issues |
| Ticks boxes, closes issues, files follow-ups | Stop at a clean boundary when short on turns |
| Keeps the user informed (Japanese, short) | |

This replaces the "reserved areas" split of `liberafx-parallel-work` for this mode: agents may touch Core, the C ABI and engine glue, because each works on its own branch and the coordinator lands one branch at a time.

## 1. Picking work

- Work the label **今やる** first, then **RC前**, without asking (`gh issue list --label <label>`). Do not start issues the user has parked (ask when unsure).
- Run about **five agents at once**. More than that makes engine locks the bottleneck and rebases conflict more.
- Group issues that touch the same files into one agent (for example #216 + #217, #219 + #210, #215 + #227) so they do not conflict with each other.
- Before an agent starts, create its worktree from current `main`:
  `git worktree add -q -b feat/<n>-<short> G:/libera_agent_test_work_space/wt<n> main`

## 2. The agent brief

Use `subagent_type: fork` so the agent inherits the conversation. The brief still states everything the agent must do, because the summary of a long session drops details. Template:

```
You are the fork for issue #<n>: <one-line goal>. Read #<n> (and comments), <design docs / code pointers>.
Worktree G:\libera_agent_test_work_space\wt<n> (branch feat/<n>-<short>, from main).
Read .agents/skills <the matching skills> first.
<design-first note when the issue is a new feature or a format/ABI change>
Rules: format versions stay 1 (prerelease, no old-format readers); a new Core .cpp needs an Unreal wrapper;
the Converter csproj lists files one by one; kLb prefix; no anonymous namespaces in Core; files < ~1000 lines;
docs EN+JA, node reference, MCP descriptions, operator skill, Tools/test-features.json.
Engine tests only in your OWN copies under G:\libera_agent_test_work_space\t<n>, with the engine locks
(never stage into another agent's project); stage-unity adds URP; Unity batchmode needs Time.captureFramerate = 60.
Before reporting: Tools/Select-Tests.ps1 -Check -Base main and Select-Tests -Base main -Run -IncludeEngines.
WIP-commit every ~30 turns (attribution line); no push, no merge, no issue edits.
If short on turns, stop at a clean boundary with the plan committed. Report via SendMessage.
```

- Ask for **interim reports** on multi-part issues (after the design note, after each stage), so decisions reach the user early.
- Pass the user's decisions to the agent word for word, then record them on the issue (`gh issue comment`).

## 3. While agents run

- **Turn limit:** an agent that stops "at its 200-turn limit" is resumed with SendMessage: "WIP-commit now, record progress in the design note, then continue <next step>".
- **Waiting notifications** ("waiting for the run"): answer the user with one short line, do not poll output files, do not read agent transcripts.
- **Product decisions** (behaviour the user will notice, naming, what to keep): ask the user with options and a recommendation. Keep the agent working on everything else meanwhile.
- **Permission laundering:** if an agent reports an action was denied, never do it for the agent. Surface it to the user, or ask the agent that owns the resource (for example its own engine copy) to redo its own step.
- New ideas from the user mid-session become issues right away, with a label, then go to an agent or the queue.

## 4. Landing an agent branch

Run every step joined with `&&`, never `;` — a rebase that stops on a conflict must stop the chain, or the cleanup deletes the branch mid-rebase.

1. Read the report. Push back on gaps before landing: skipped engine runs after an ABI change, tests weakened to pass, a failing test left "pre-existing", missing docs.
2. Rebase in the agent's worktree (or a landing worktree at the agent's commit):
   `cd wt<n> && git status --short && git rebase main`
3. Resolve conflicts (common ones below), `git add`, `GIT_EDITOR=true git rebase --continue`.
4. Check ownership **in the rebased worktree**: `pwsh -NoProfile -Command "./Tools/Select-Tests.ps1 -Check -Base main"`. Run on `main` after the merge, it checks an empty diff and always says OK.
5. If the rebase merged two changes to the C ABI, engine code or `verifications.json`, ask the agent to re-run `Select-Tests -Base main -Run -IncludeEngines` on the rebased branch before landing.
6. Land: `git merge -q --ff-only <branch> && git push -q` (plain push, never force).
7. Tick the boxes and close in Japanese:
   `gh issue view <n> --json body -q .body | sed 's/- \[ \]/- [x]/' > <tmp> && gh issue edit <n> --body-file <tmp> && gh issue close <n> -c "<what landed, tests, leftovers → #issues>"`.
   Leave boxes unticked (and the issue open) for parts that are really not done.
8. Clean up: `git worktree remove --force <wt> && git worktree prune && git branch -D <branch>`.
9. File follow-up issues for leftovers the agent listed (label each one), and mention them in the closing comment.

### Conflicts seen often

| File | Resolution |
|---|---|
| `run-ue-tests.ps1` fixture-argument line | Keep main's line and append the branch's new `-Libera...Fixtures=` arguments (union). |
| Unity `LiberaFxNativeDescriptions.cs` `ValidateLayout()` sizes | Take each struct's size from the branch that changed it (both ABI changes stay). Then re-run engines. |
| Unity components (`LiberaFxSpawnableComponent.cs`) | Keep both sides' new serialized fields. |
| `node-reference.md`, `feature-graph.md` | Take either side, then regenerate (`python Tools/Generate-NodeReference.py`, `python Tools/Write-FeatureGraph.py`). |
| A test fix the branch and `main` both made | Skip the branch's commit (`git rebase --skip`) when `main` already has the same fix. |

## 5. Lessons that keep repeating

- `feature-graph.md` shows as modified after regeneration even without a content change (line endings); `git commit` then says "nothing to commit", which breaks `&&` chains — push separately.
- .NET test scratch lands in the repo root when `LIBERAFX_DATA_ROOT` is relative or unset; use an absolute path under `G:\libera_agent_test_work_space`. `.gitignore` covers the known folders.
- Tests that fail only under load (frame-count limits on readbacks) are bugs: file them as 今やる, do not re-run until green.
- An agent's own engine copy can get into a broken state (importer errors in one copy only). Before blaming the code, the agent reruns in a fresh copy and reverts its change in the broken copy to compare.
- A test that only checks positions or counts can pass while nothing is drawn: pixel/visual checks found real bugs (Unity decals, URP soft particles).

## 6. Talking to the user

- Japanese, short. One line for "still waiting"; a short table or list when something lands.
- Questions the user must answer go last, in their own paragraph, with options and a recommendation.
- Say plainly when the coordinator made a mistake (a lost branch, a wrong claim) and what was done about it.
