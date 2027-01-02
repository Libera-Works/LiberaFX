---
name: liberafx-coordinator
description: Run LIBERA FX development as a coordinator — the main session reviews, decides with the user, lands, pushes and closes issues, while background fork agents do all the implementation and testing, each in its own worktree and engine project copies. Use at the start of a working session, when asked to "work through the issues", when handing work to agents, or when landing an agent's branch.
---

# LIBERA FX coordinator workflow

The main session does **not** implement issue work (exceptions in §1.3). It keeps the batch moving:

| Main session (coordinator) | Fork agents (workers) |
|---|---|
| Picks the next issues, asks the user for product decisions | Read the issue and the skills, design, implement |
| Writes one brief per agent and starts it | Run tests in their own engine copies |
| Reviews reports, sends corrections | WIP-commit, report via SendMessage |
| Lands agent branches into the batch branch, runs the full suite once per batch, pushes | Quick tests only; never push, merge or edit issues |
| Ticks boxes, closes issues, files follow-ups | Stop at a clean boundary when short on turns |
| Keeps the user informed (Japanese, short) | |

This replaces the "reserved areas" split of `liberafx-parallel-work` for this mode: agents may touch Core, the C ABI and engine glue, because each works on its own branch and the coordinator integrates them one at a time.

## 1. Batches (decided with the user, 2026-12-15)

Work goes in **batches of about five issues**, not "a slot frees up, start the next one". The limit of five came from agents fighting over the engines (one lock per engine); engine runs now share the machine (#269: Unity has two slots, a separate `measure` lock only for timings), so a batch may run more agents at once (user, 2026-12-16). A full engine run per branch, repeated after every rebase as `main` moved, made the day slow; a batch runs the full suite once.

1. **Pick the batch.** Label **今やる** first, then **次** (`gh issue list --label <label>`); do not start issues the user has parked. About five issues, of similar size; issues that touch the same files go to one agent (for example #216 + #217, #215 + #227). Tell the user the batch.
   - **Every batch takes at least one of the small issues of #293** (node packs, #318 to #329; user, 2026-12-19). One is the minimum, not the size: take several together when they belong together (same files, or one is only useful or provable with the other), and split where a result must be seen first. Planned groups: #318 + #319; #320 + #321 + #322; #323 + #324; #326 alone (the prototype decides how to go on); then #327, #325, #328; #329 last.
   - **Small faults go together** (user, 2026-12-24): one agent, one branch, one build, one test run, one commit per issue. A branch, a build and an engine
     run for each cost far more than the faults themselves.
   - **Look first whether it is still true.** Several old issues were repaired by other work; an agent's first step is to show the fault on today's batch branch.
   - The same small thing never goes to two agents; the brief names what others are doing nearby.
2. **Create the batch branch** from `main`: `git branch batch/<N> main`, and each agent's worktree from it: `git worktree add -q -b feat/<n>-<short> G:/libera_agent_test_work_space/b<N>/wt<n> batch/<N>` (the batch's own folder, §1.7).
3. **Agents run quick tests only** (§2): `--check --base batch/<N>`, the .NET and native suites the selector picks, and the engine tests of what they changed, in their own copies. No full `--include-engines` run per branch.
4. **Integrate as each finishes**: rebase onto `batch/<N>` in the agent's worktree, `--check --base batch/<N>`, `git branch -f`/fast-forward `batch/<N>` to it (§4). Do not touch `main`, do not push.
5. **Timebox** (about half a day): an issue that is not done by then commits its progress at a clean boundary and moves to the next batch; the rest of the batch does not wait for it.
6. **When every issue of the batch is in**: rebase `batch/<N>` onto `main` (normally a no-op) and play on the engines **only what changed since the last green engine run** (user, 2027-01-02): `Select-Tests --base <commit of that run> --before-main --run --include-engines`, once (`--before-main` adds `unreal-single-files`, about 32 min from nothing). **The full check is for a release**, which finds what the selection misses; then write the missing link into the feature graph. Suites without an engine are not run again when the landing run was green on the same commit. When the batch changed what lies under everything, the selection is nearly everything by itself: the whole list of the everyday versions and one finished game for each engine, no more. One version per engine: Unreal 5.9, Unity 6.3 LTS, Godot 4.8; every other version, pipeline, renderer and all bundled samples only in the pre-release run (`--all-engine-versions`; see *Engine versions* in `liberafx-local-test-suites`, #246). Set `LIBERAFX_FIXTURE_CACHE=off`, so this run makes its fixtures anew, and `LIBERAFX_UNITY_GROUPS=off`, so each Unity verification starts its own editor. In the report, give the captures folder and the image counts the run prints at the end (`<work>/captures`, #279), and the engine image comparison table after it. On a failure, the feature graph (test → feature → files) points at the issue; send it to that issue's agent (or a fresh fork), fix on the batch branch and run the failed suites again, with what the repair can break.
   - **Without that run when the batch ended with work on the tests themselves** (user, 2026-12-30, batch 17): the engines have then played nearly everything already. Push after the cheap checks, and say what did not run since the last full run; that still comes before a release.
7. **Land**: `git merge --ff-only batch/<N>` on `main`, plain push, tick and close every issue of the batch (Japanese comments), file follow-ups, remove worktrees and branches, delete `batch/<N>`. Report the batch to the user, then pick the next one.

### 1.2 Keep work flowing (user, 2026-12-16)

The main session never waits for everything to finish. The parts that used to stall a day, and what replaces them:

- **Land each branch as it finishes**, not when the batch is complete: rebase it onto `batch/<N>`, `--check`, fast-forward (§4). Then tell every agent still running "batch/<N> is now <sha>, rebase onto it before your final report" in one message each, so nobody waits for a big merge at the end.
- **A finished agent with time left takes the next small piece** of the same batch (a follow-up it found, a test it could not write, the next 今やる issue in its area) on a new branch from the current `batch/<N>`, instead of stopping.
- **The full run goes to a lighter-model sub-agent** (§1 step 6) with the previous run's script to adapt; main keeps answering the user and integrating meanwhile.
- **After the push, CI goes to another light sub-agent** (`gh run watch`, failed-job summary). Main does not wait: it closes the issues, cleans up, and starts the next batch's agents at once. A CI failure comes back as a report and is fixed on `main` (hotfix) with the running batch rebased.
- **Correctness tests may share the machine; timings may not** (#269): engine tests that only decide pass/fail run side by side (engine lock slots: Unity 2, Unreal 1, Godot 1; each run in its own copy). Compiling an engine's plugin takes a slot of `compile` (2), never one of the engine, so that no test waits for a compiler. Anything that reports ms per frame runs under the measuring lock (`Tools/Invoke-WithEngineLock.py --engine measure -- ...`, taken by the benchmark scripts themselves): it waits until every engine run and build has ended and keeps new ones out while it measures — numbers taken while other agents build are noise. Tell fork agents which of their tests are timings.
- **Product questions do not block**: ask the user, and keep the agent working on everything else meanwhile (§3).

### 1.3 Exceptions the main session does itself

- Small things from the conversation with the user that are quick: doc wording, issue triage, settings, skills, a one-line fix. Main edits on `main` directly (or on the batch branch when they touch batch files), runs the tests the selector picks, and pushes.
- Something the user calls urgent (for example "今やる、いますぐ") may join the running batch as one extra issue instead of waiting.
- Anything bigger goes into the next batch.

### 1.4 Issue labels and order (user, 2026-12-14 and later)

- Every open issue has exactly one label for its turn: **今やる** (in the batch that runs now), **次** (taken as soon as that batch is on main), **その後** (after 次) or **いつか** (wanted, no time set). Label each new issue when you create it. These replaced RC前, RC中 and リリース後 (user, 2027-01-02). *Why:* before or after the RC no longer decides what is worked on; wanted features were hidden behind it.
- Every open issue also has exactly one label for the area that it touches (user, 2026-12-27): **土台** (Core, shared code, VM, memory, format, API for games, CI), **速さ**, **粒と動き**, **描画**, **形** (models, deformation, text), **流体**, **エディター**, **見せる物** (samples, docs). A fault of one engine gets the area it is in. A batch has one main area; repairs of faults go in whatever their area. *Why:* work on one place is measured, exported again and checked once. Batch 16 is 土台: all of its issues but browsers (#407), phones (#578) and the VM (#395, #225, #270: the first work of batch 17); it goes to main when they are finished, and then a preview release is made (user, 2026-12-27 and 28; the order is in a comment on #574).
- Take work from 今やる; when it runs out, continue straight into 次 without asking.
- **次** holds wrong results, crashes, stalls and the few features that the user wants first. Judge a newly found issue by this, so that 次 does not grow without end: what is only faster or more convenient is その後, unless it is the most common use (#336).
- **Before an issue is closed, move the open wishes in its text and comments to an issue of their own** (2027-01-02). *Why:* a search found wishes that stood only in closed or nearly finished issues.
- **One heavy item is always in work**, whatever its label, in parts that land on their own (user, 2026-12-26). One agent has this lane; its next part starts when the last one is handed in. *Why:* heavy issues that wait for their label pile up before the release.
- **What is half done is finished before the RC** (user, 2026-12-26). It comes before new heavy work, and an issue's boxes are compared with the code first: they lag behind.
- **Roots first (user, 2026-12-19).** 今やる still comes before 次. Inside each label, take the issue that others build on, or whose change would make their work be done again, before the ones that depend on it. A 今やる issue that only waits (a failure that has not come back, an answer from the user) holds nothing up: go on to 次 issues whose prerequisites are in. Judge prerequisites by the code and the design document's stage table, not by the issue's check boxes or comments, which lag behind.
- **The particle record is one piece of work**: #225 part B (declared layout) and #291 stage 1b (the layout generated from one definition) rewrite the same shaders and readers, so one agent does them together, before #309, #277 and #293.
- When reporting progress, quote the 今やる count, not the total.
- Runtime and missing features come before UI polish (2026-12-11): UI cleanup issues (for example #142) wait for a dedicated UI phase; functional UI changes stay minimal and follow existing conventions.
- Engine builds and engine tests may be run whenever a change needs them, without asking (2026-12-13), within the lock slots: builds with `--engine compile`, suites that need no engine with `--engine tests` after their build (`liberafx-local-test-suites`; all suites still run), runs with that of their engine.

### 1.5 Close a batch when it gets long (user, 2026-12-17)

**Foundation first, and no engine left behind for a date** (user, 2026-12-26). Before the RC, make what exists firm: parity of CPU and GPU, files that last, speed, equal pictures. A feature that draws lands when Unreal, Unity and Godot all have it, or when its table already said that an engine does not. A date (a demo, somebody trying the tool) decides only which finished work is in that build. It never makes a piece of work smaller, and the work goes on past it.

A batch grows while it runs (bugs found on the way, new decisions). When it has run for about half a day or holds many more changes than it started with, close it: land only the items that are nearly done, move the rest (and new design work) to the next batch, run the full suite, push. A long batch delays every issue in it and makes the full run harder to read.
### 1.6 Local CI: agents hand in, one runner tests (user, 2026-12-19)

Decided; the tool is `Tools/LocalCi.py` (#313, design: `docs/design/local-ci.md`). **In use since 2026-12-19:** it
replaces the engine runs of §1 step 3 and the hand landing of §1 step 4 and §4 steps 2-6. Why: agents
fought over the engines, and a one-minute test waited up to an hour for a lock.

- **Agents** build and run only the tests of what they changed (user, 2026-12-22: the queue was full of single try runs), then hand in their commit
  with the list of engine tests they want. The CI runs the whole selection, with several requests in one run; a try is only for a crash hunt or a picture. They
  do not run engines themselves.
- **Work that is green locally goes straight into the next landing** with its engine tests named (user, 2026-12-24). No trial first. The exception is a
  test that has never run in its engine, see §5.
- **The last landing of a batch is the full run.** Put everything that waits into one candidate and start its runner with `LIBERAFX_UNITY_GROUPS=off` and
  `LIBERAFX_FIXTURE_CACHE=off` (shared starts and kept fixtures are for the runs before). When `settings.json` shows both and `tests.txt` names every suite, the green candidate is the
  head that goes to `main`: no second full run.
  How: `stop`, set both variables, `start`, then `submit` the last commit with `--tests` naming every suite (`suite:<id>`, the ids that
  `Select-Tests --base main --before-main` prints; `unreal-single-files` must be among them). `try` takes three tests at most, and `Select-Tests --run` by hand has no engine projects.
- **When a red's cause is known, stop the runner** (`stop --now`) instead of letting it search. Repair on the commit of the request that caused it, hand
  the repair in as its own request, and run the red test by hand on the new combination while the fast suites of the next run already go.
- **Gather, then start.** A change of Core or of the converter selects nearly everything, so five requests in one run cost the same as one. When a run has just begun with a
  single request and others are minutes away: `stop --now`, gather, start again.
- **Landings before trials.** Try runs are taken first when both wait; hold them until the landing is through.
- **Never stack a hand-in on an unproven commit of another agent**, and do not hold a request that others stand on: `submit` refuses what is stacked on a held one.
- **The runner is a script**, not an agent: queue, collecting, running and results are fixed steps. An agent is used only when a
  failure cannot be traced to one change.
- **Collecting:** when idle, the runner waits at most 15 minutes for more requests; what arrives during a run goes into the next one.
- **The batch branch only moves to tested code.** Requests are put together on a candidate branch; green moves the batch branch. On
  red, the change that caused it is taken out and its agent gets the failed tests and log excerpts; the rest is tested again and lands.
- **Try runs** (one short engine test, not to be landed: crash hunts, looking at a picture) go between the collected runs.
  **Timings** run through the same queue, with nothing else running.
- The coordinator still reads every diff (§4 step 1), while the tests run.
- **Memory:** every agent builds with `MSBUILDDISABLENODEREUSE=1` and at most 8 compilers (`liberafx-local-test-suites`, "Pieces and order"); say it in the brief.
  An engine run that was stopped for want of memory goes back to waiting by itself. When its detail says "far more than usual", the editor itself took the memory: the
  request is held, and somebody looks at the test it names before `retry`.

**What the next piece of work starts from**, while the last one is being tested (never from `main`):

| Next work | Start from |
|---|---|
| Independent of what is being tested | the current batch branch (tested code) |
| Continues the agent's own piece, or touches the same files | the agent's own handed-in commit (stacked) |
| Touches the same files as another agent's waiting request | pick other work, or stack on that request |

- Hand in small pieces. The hand-in itself tries the merge with the batch branch and the waiting requests and reports a conflict at once.
- After a red result the agent first fixes the handed-in piece, then rebases the stacked work onto it. Stacked work stops only when the fix
  changes a design it builds on.

**Commands of the coordinator** (from a checkout that has the tool; every command finds the same queue, `G:\libera_agent_test_work_space\localci`):

```
python Tools/LocalCi.py prepare --unreal-source <an Unreal test project>.uproject   # once; Godot and Unity need nothing
python Tools/LocalCi.py start                     # the runner, hidden, survives the session; after a reboot start it again
python Tools/LocalCi.py status                    # red "NO RUNNER IS ALIVE" = nothing is being tested; --id 12 = one request
python Tools/LocalCi.py review --id 12             # the diff was read: it may land (also before the tests end)
python Tools/LocalCi.py reject --id 12 --note 'why'
python Tools/LocalCi.py review --id 12 --accept-notes  # green with an older or intermittent failure: read the evidence in status --id first
python Tools/LocalCi.py now                       # start collecting now; retry --id 12 = a held request again
python Tools/LocalCi.py stop                      # after the current run; stop --now = at once, its requests are tested again later
```

- A red suite shows in `status` and `runner.log` as it ends, with its failed tests; the other engines go on. When the reasons are clear, do not wait for
  the search: `reject` each bad request, `stop --now`, `start`. The rest is tested again without them.

- A candidate lands whole: one unreviewed request keeps the others of the same run waiting. `status` says which review is missing.
- The batch branch moves by itself when the last review is there. Do not commit to it by hand while a candidate is green: that sends the
  requests back to be tested again. Keep the batch worktree free of local changes; they stop the landing.
- `--accept-notes` is a decision of the coordinator alone, per run; file an issue for each accepted failure.
- Inside a batch, a test that passed on an earlier candidate does not run again unless the difference between the two commits selects it (`retest: affected`, user, 2026-12-22; before: `retest: all`, 2026-12-19). Reason: the batch has a line of its own, and its whole selection runs once more before `main` (§1 step 6); that run keeps nothing. Failed, intermittent and not-run tests run in any case, and in doubt everything does. A test named with `--tests` is wanted, but its earlier pass counts too. The result lists what was kept, with run and commit. Settings: `config.json` in the CI's folder. How: `docs/design/local-ci.md`.

**How to hand in** (block for agent briefs; §2 names it):

```
Engine tests go through the local CI; do not start engines or take engine locks yourself. Compile an engine's plugin only with
`python Tools/Invoke-WithEngineLock.py --engine compile -- <program> <arguments>`.
1. Commit; it builds, the tests of what you changed pass, and python Tools/Select-Tests.py --check --base batch/<N> says OK.
2. Hand in: python Tools/LocalCi.py submit --commit HEAD --batch batch/<N> --by wt<n> --note '<what>' --tests godot:<smoke>,unreal:<test path>,unity:<Class.Method>
   The tests your change selects run anyway; --tests adds to them. Your change repairs a test that is red in the run going on: add --repairs <test>,
   and the runner takes it into that run instead of searching for the cause. Exit 1 = nothing was queued (conflict, misspelt test): fix and repeat.
   Before it, whichever applies: a new .cs file under Editor/ that the converter needs is listed in Converter/Compiler/EditorFiles.props (Converter/Cpu needs no entry) and the converter was built; suite:fixtures-regen after a converter or
   sample change; suite:gpu-core after a fluid or shader change; suite:core-compile (GCC, Clang, Core as one file) after a C++ change; dotnet:--operator-skill when a page
   gets a picture; Godot's canonical GPU values after a formula change. A behaviour that changed on purpose: search the old expectation in ALL suites, each engine's too.
3. Wait in the background: python Tools/LocalCi.py wait --id <id>
   0 = green, it lands after the coordinator's review. 1 = not green: the text names the failed tests, the proof and the logs.
   3 = no runner is alive: tell the coordinator; the request stays queued.
4. Meanwhile go on: independent work from batch/<N>, work on the same files on top of your handed-in commit.
   After landing run the "git rebase --onto" line of the result.
5. Failed: fix it and hand in the new commit (a new request). "Not from any request" in a green result is not your failure; report it.
One short engine test without landing: python Tools/LocalCi.py try --commit HEAD --tests godot:<smoke>, then wait. It runs on the newest batch branch when it fits there
   (the result says which commit was tested); --as-is tests exactly the commit.
A timing: python Tools/LocalCi.py measure --commit HEAD --prepare <build command> --run <command>, then wait; it runs alone.
   Both are argument lists and come last (no quotes around a whole command, no shell).
   Smokes and verifications marked "manual": true are timings: run them this way, not with submit.
review, reject, retry, start, stop and above all review --accept-notes are the coordinator's, never yours.
```

### 1.7 One folder per batch (user, 2026-12-20)

Everything a batch makes lives in **`G:\libera_agent_test_work_space\b<N>\`** (short, because Unreal paths are long): worktrees `wt<n>`, engine copies and builds `t<n>`, trials, pictures, the pre-release run. Pass `--work-root` inside it to `Select-Tests`. **When the batch is on `main` and released, the whole folder goes.** *Why:* by batch 13 the workspace held 448 folders and 1.3 TB, and nobody could tell which were still needed.

- Outside it stay only the things every batch shares: `localci`, `.locks`, `.timings`, `.unity-templates`, `local-test-paths.json`, the Unreal 5.8 and Unity 7 projects of the pre-release run, and `films` (made for the user).
- **Before deleting the folder:**
  1. Work that goes on moves to the next batch: commit it, then `git worktree move <old> G:/libera_agent_test_work_space/b<N+1>/wt<n>`. Nothing uncommitted and no unlanded commit without a branch may be left.
  2. Make sure that no program still runs from it.
  3. Remove the junctions first (`os.rmdir` on the link, never a recursive delete through it: an Unreal project's plugin folder is a link into a worktree), then `git worktree remove` each worktree, then the folder, then `git worktree prune` and the merged branches.
- **A worktree goes as soon as its work has landed** (user, 2026-12-27), not only with the batch's folder: 111 worktrees had gathered and the drive was nearly full.
  Look first: every commit is in the batch branch, nothing uncommitted, nobody works or tests in it, no links inside, no pictures, films or
  measurements to keep. Then `git worktree remove` without `--force`. Branches stay until the batch is on `main`; a detached head gets a branch `keep/<name>`.
- **An agent's test folder is emptied when its work is finished, not before** (user, 2026-12-27). While it works, its caches and builds save build time.
  With its last landing the agent removes what can be made again: `bin`, `obj`, CMake builds, `Intermediate`, `Binaries`, Unity's `Library`, packaged games.
  Pictures, films and measurements stay until the batch's folder goes. The coordinator checks it when the agent reports the end, and does the same with test folders of its own in the turn after the push (user, 2026-12-31). *Why:* 319 old folders
  held 653 GB of such files. A script that deletes there needs paths with `\\?\` (longer than 260 characters) and must stop at links.
- The user allows deleting inside the test workspace without asking (2026-12-20). This does not cover any other folder.

## 2. The agent brief

Use `subagent_type: fork` so the agent inherits the conversation. The brief still states everything the agent must do, because the summary of a long session drops details. Template:

```
You are the fork for issue #<n>: <one-line goal>. Read #<n> (and comments), <design docs / code pointers>.
Worktree G:\libera_agent_test_work_space\b<N>\wt<n> (branch feat/<n>-<short>, from batch/<N>).
Read .agents/skills <the matching skills> first.
<design-first note when the issue is a new feature or a format/ABI change>
Rules: format versions stay 1 (prerelease, no old-format readers); after adding, renaming or removing a Core .cpp run `python Tools/Write-CoreWrappers.py`;
Converter/Compiler/EditorFiles.props names the files of Editor/ that belong to the library; kLb prefix; no anonymous namespaces in Core; files < ~1000 lines;
docs EN+JA, node reference, MCP descriptions, operator skill, Tools/test-features.json.
<the hand-in block of §1.6>
Before a hand-in: build, the tests of what you changed, and python Tools/Select-Tests.py --check --base batch/<N>. The CI runs the rest.
Own engine copies (G:\libera_agent_test_work_space\b<N>\t<n>, under the engine locks) only for what the CI cannot do, such as hunting a crash by hand;
never stage into another agent's project.
New scripts are Python (liberafx-local-test-suites, "Scripts are Python").
Every build with MSBUILDDISABLENODEREUSE=1 in the environment, and at most 8 compilers.
No full --include-engines run: the coordinator runs it once for the whole batch.
WIP-commit every ~30 turns (attribution line); no push, no merge, no issue edits.
If short on turns, stop at a clean boundary with the plan committed. Report via SendMessage.
```

- **Timings are milliseconds per frame** (user, 2026-12-16): steady state after warm-up, with the scene (effects, live particles) and thread count. Never totals over N frames; only the per-frame cost matters in a game. Unreal's timing tests give them only with `run-ue-tests.py --project <project> --fixtures <fixtures> --output <work> --timings`; a normal run and the CI only check that every case plays (2026-12-22).
- Ask for **interim reports** on multi-part issues (after the design note, after each stage), so decisions reach the user early.
- Pass the user's decisions to the agent word for word, then record them on the issue (`gh issue comment`).

## 3. While agents run

- **Turn limit:** an agent that stops "at its 200-turn limit" is resumed with SendMessage: "WIP-commit now, record progress in the design note, then continue <next step>".
- **Waiting notifications** ("waiting for the run"): answer the user with one short line, do not poll output files, do not read agent transcripts.
- **Product decisions** (behaviour the user will notice, naming, what to keep): ask the user with options and a recommendation. Keep the agent working on everything else meanwhile.
- **Permission laundering:** if an agent reports an action was denied, never do it for the agent. Surface it to the user, or ask the agent that owns the resource (for example its own engine copy) to redo its own step.
- New ideas from the user mid-session become issues right away, with a label, then go to an agent or the queue.

## 4. Integrating an agent branch into the batch

Run every step joined with `&&`, never `;` — a rebase that stops on a conflict must stop the chain, or the cleanup deletes the branch mid-rebase.

1. Read the report. Push back on gaps before landing: skipped engine runs after an ABI change, tests weakened to pass, a failing test left "pre-existing", missing docs.
2. Rebase in the agent's worktree (or a landing worktree at the agent's commit):
   `cd wt<n> && git status --short && git rebase batch/<N>`
3. Resolve conflicts (common ones below), `git add`, `GIT_EDITOR=true git rebase --continue`.
4. Check ownership **in the rebased worktree**: `python Tools/Select-Tests.py --check --base batch/<N>`. Run after the merge, it checks an empty diff and always says OK.
5. If the rebase merged two changes to the C ABI, engine code or `verifications.json`, ask the agent to re-run its quick tests on the rebased branch; the full engine run waits for the batch (§1 step 6).
6. Integrate: `git checkout batch/<N> && git merge -q --ff-only <branch>` (from a worktree or with `git branch -f batch/<N> <branch>` when it is a fast-forward). No push yet: `main` and the push happen once per batch (§1 step 7, plain push, never force).
7. When the batch lands, tick the boxes and close in Japanese:
   `gh issue view <n> --json body -q .body | sed 's/- \[ \]/- [x]/' > <tmp> && gh issue edit <n> --body-file <tmp> && gh issue close <n> -c "<what landed, tests, leftovers → #issues>"`.
   Leave boxes unticked (and the issue open) for parts that are really not done.
8. Clean up: `git worktree remove --force <wt> && git worktree prune && git branch -D <branch>`.
9. File follow-up issues for leftovers the agent listed (label each one), and mention them in the closing comment.

### Conflicts seen often

| File | Resolution |
|---|---|
| `run-ue-tests.py`, table `FIXTURES` | Keep main's entries and add the branch's new ones (union). |
| Unity `LiberaFxNativeDescriptions.cs` `ValidateLayout()` sizes | Take each struct's size from the branch that changed it (both ABI changes stay). Then re-run engines. |
| Unity components (`LiberaFxEffect.cs`) | Keep both sides' new serialized fields. |
| `node-reference.md`, `feature-graph.md` | The local CI writes them itself (local-ci.md, *Generated pages*). By hand: take either side, then regenerate (`python Tools/Generate-NodeReference.py docs/site`, `python Tools/Write-FeatureGraph.py`). |
| A test fix the branch and `main` both made | Skip the branch's commit (`git rebase --skip`) when `main` already has the same fix. |

## 5. Lessons that keep repeating

- `feature-graph.md` shows as modified after regeneration even without a content change (line endings); `git commit` then says "nothing to commit", which breaks `&&` chains — push separately.
- .NET test scratch lands in the repo root when `LIBERAFX_DATA_ROOT` is relative or unset; use an absolute path under `G:\libera_agent_test_work_space`. `.gitignore` covers the known folders.
- Tests that fail only under load (frame-count limits on readbacks) are bugs: file them as 今やる, do not re-run until green.
- An agent's own engine copy can get into a broken state (importer errors in one copy only). Before blaming the code, the agent reruns in a fresh copy and reverts its change in the broken copy to compare.
- A test that only checks positions or counts can pass while nothing is drawn: pixel/visual checks found real bugs (Unity decals, URP soft particles).
- **A lane runs what its change touches, the landing runs everything** (user, 2027-01-01). A lane plays what `Select-Tests --base <its batch head> --run` selects, not every suite. Every .NET suite plays **once on the stack that lands**, and the whole run once more before `main`. So a red suite that no selection named shows only at the landing: the lane that caused it repairs it, and the rule or feature that failed to select the suite is repaired in the same change. Never leave out the landing's run because the lanes were green.
- **Finish before beginning** (user, 2027-01-03): a lane takes the next issue only when the last one can be closed: built, asked in the engines, documented, its closing text written. What is really another wish becomes an issue of its own, and
  the old one closes. A new wish of the user goes into an issue at once and waits its turn, unless the user says that it goes first. After a landing, the issues that it finishes are closed and the rest of each half-done one is named.
- **Watch CI after every landing** (batch 5, 2026-12-16): Linux GCC and Mac builds run only in CI, and the fixture tests under ASan only in a run started by hand (`gh workflow run build.yml`; before a release), so a green local full run can still fail there (a GCC-only nested-initializer error, a 90 s ctest timeout, a first-frame allocation). `gh run watch <id> --exit-status` after the push; fix on `main` at once and rebase the running batch branch. Before the push, run the commands of its job `feature-graph` in the tree that goes up: they take a minute, and two of five red runs were only that.
- **Build a new stack before any lane hears of it** (batch 18, 2027-01-02). Two branches that stack without a conflict can still not compile: a tip went out to four lanes after the quick checks alone, and the editor did not build. `dotnet build LiberaFx.slnx -c Release` runs beside the quick checks (45 s); only then name the hash.
- **Zero failing tests** (user, 2026-12-14). Never carry a "known failure" forward: fix the code, the test or its setup (missing arguments, stale fixtures) before the next batch lands.
- **Every finding becomes an issue the same day**, small ones too (user, 2026-12-24): what only stands in a report or a hand-off is forgotten. More open
  issues are fine.
- **A new engine test runs once in its engine before the last landing** (batch 15). "Written, not run yet" hid a wrong step length in the test, and behind it a real
  fault: effects on bones were a frame late in Godot.
- **When a test is red, print both sides before changing either.** Compare the seen value with what each explanation predicts (this frame, the frame before, twice
  the step). The one that fits to the last digit is the cause; a wider tolerance would have hidden it.
- **A change of a bundled sample can break tests elsewhere** (batch 15, three reds): search `Tests/` for its name, also in fixture builders. See "Past assets" in `liberafx-local-test-suites`.
- **"Drawn at last" can be late for one of two views** (batch 16, #485): work put off until a camera needs it is asked again by a second camera, and by the same camera moved within
  one frame. A test with two views in one frame finds it.
- **An agent's "done" and "does not exist" are claims.** Search the samples and nodes before telling the user that something has to be made; look at the red run of a new test.
- **Read the list of files of a commit against the project files**, not only its lines: a missing entry in a .csproj passed the review and turned nine suites red (batch 16).
- **Split a cost before believing its cause.** Water drawn from metaballs was slow in the CPU mesher and because the mesh was built twice, not where everybody looked: from 35 to about 5 ms
  a frame with the same picture. A sample made in earnest finds such things; follow it up.
- **An effect is judged in motion, at real speed** (user, 2026-12-24), not by its best stills. Two ways side by side in one film make a choice easy.
- **Sketch a film or a look cheaply first.** Flat shapes and one table of times (a Python script) settled story, order and size of a 34 s film in a few rounds; only then were nodes built.
- **Picture tests compare numbers**, not ">" alone, and play in even steps (`Time.captureFramerate` and its like).
- **A lock for measuring stops everybody.** Collect timings for one quiet window, tell the user when it begins and ends.
- **The weekly limit** (user, 2026-12-24): at about 85 % start nothing new, put all that waits into one last landing, and say which work moves to the next batch.
- **Waiting on the user:** #199 (docs review) and #200 (screenshots, after #199) start only when the user says so. #243 is closed: the user decided not to report the Godot bug upstream (2026-12-16); keep the workaround.
- **Synthetic load only inside your own engine slot** (batch 10, 2026-12-18): an agent that loads the machine on purpose (to reproduce a failure under load) starts that load only while it holds an engine lock slot, which keeps measure-lock timings out. Load started outside a slot ran during another agent's timing and spoiled it; those timings were thrown away.
- An agent run of the editor can write its app data into the repo root (`LiberaFx/`, now ignored): look at `git show --stat` of each agent commit for files that are not source.

### 5.1 Lessons of batch 16 (2026-12-25)

- **Many small requests: join them into one candidate.** One agent merges them in a worktree of its own, runs the fast suites, then makes one straight line of it (the batch branch
  takes no merge commits): `git rebase <batch>`, then `git diff <merged form> HEAD` must show nothing but generated pages. Hold the single requests first and cancel them just before the
  join is handed in; the CI refuses work that is stacked on a held request.
- **A change of the engine lock lands at once, and the runner moves to it.** Agents drew tickets with the new lock, the CI waited with the old one that has none: a landing waited one
  hour and a half for Unreal. Until both are the same, agents ask for no turn of an engine that the CI waits for.
- **A lock that is held long is not proof of a hang.** Look for the engine process with the holder's own project path, and at the last lines of its log, before asking anybody to end it.
- **Large requests get a second, read-only reviewer** while the CI runs. For #455 and #469 this found real faults that every test had passed.
- **Small samples made in earnest find product faults.** The logo film and three weather samples found a copied material lost from the package (#527), a node that the reference
  promises and the export refuses (#534), and a warm-up that stopped the game for 1.4 s. When a promise of the reference is wrong once, add a test over all nodes and all places.
- **Heavy material: count the steps first.** A material holds eight values at a time; beyond that the converter computes values again (94 steps became 299, 12.9 ms). What does not move
  belongs into the picture that is drawn once; the material does only what moves (26 steps, 1.1 ms).
- **A film from fixed steps needs a check of the effect's own clock** against the steps given, for each recorded frame. In Godot the effect also ran in real time, because its internal
  processing goes on again after play: `set_process_internal(false)` after each start. Compare engines only with the same seed and the same time.
- **Withdrawing is normal.** An author who finds that a new test cannot fail, or fails for its own reason, takes the request back at once and says why.

## 6. Where decisions live

Every decision the user makes is written into a skill the same day, so any session or agent applies it again without asking (user, 2026-12-17). Pass the relevant lines to agents in their briefs.

| Kind of decision | Where |
|---|---|
| Product and design (drawing, runtime, domains, formats, engines' behaviour, samples, Pages) | `liberafx-design-decisions` and its references |
| How a new feature must be shaped | `liberafx-new-feature` |
| Engine targets, versions, Core vs engine split, coding rules | `liberafx-cross-engine-feature` (§0 engines) |
| Tests, engine runs, locks, timings | `liberafx-local-test-suites` |
| Docs content and the site | `liberafx-docs-sync`, `liberafx-documentation` |
| Releases | `liberafx-distribution-ci` |
| How the work is organised (batches, labels, landing, closing) | this skill |

## 7. Talking to the user

- Japanese, short. One line for "still waiting"; a short table or list when something lands.
- Questions the user must answer go last, in their own paragraph, with options and a recommendation.
- Say plainly when the coordinator made a mistake (a lost branch, a wrong claim) and what was done about it.
