# Local CI (#313)

Several agents work on one machine, each in its own git worktree. When each ran its own engine tests, they waited for each other's
engine locks, sometimes an hour for a one-minute test. With the local CI an agent builds, runs the tests that need no engine, hands in
a commit and goes on working. One runner tests what was handed in, several requests at a time, and moves the batch branch when the
result is green and reviewed.

The CI is `Tools/LocalCi.py` (commands) and `Tools/liberatools/local_ci/` (logic). It decides *what to put together, what to run next and who
caused a failure*. Choosing tests, building and running them stays in `Tools/Select-Tests.py`, and the engine locks stay in
`Tools/liberatools/engine_lock.py`.

## Commands

| Command | Who | What |
|---|---|---|
| `submit --commit <ref> --batch batch/<N> [--tests a,b] [--repairs a,b] [--note ..]` | agent | Hand in a change for landing. Tries the merge first, then runs `Select-Tests --check` on the queue with the change on top: on a conflict or a file in no feature nothing is queued and it exits 1. `--repairs` names tests that are red now and pass with this change; see *After red*. |
| `try --commit <ref> --tests godot:<smoke> [--as-is]` | agent | One short engine test, never landed. The commits of the branch that have not landed are put on the newest batch branch first, as a landing does, so that little differs from the last build (#430). When they do not fit there, the commit is tested as it was handed in. The result's line `Tested commit` says which commit ran and why. `--as-is` always tests the commit itself. |
| `measure --commit <ref> [--prepare <build command>] --run <command>` | agent | A timing, alone, under the `measure` lock. `--prepare` runs before the lock. Both are argument lists, not a shell text, and come last: everything after them belongs to them. |
| `wait --id <id> [--until green\|landed] [--timeout-minutes <n>]` | agent | Ends when the result is there: exit 0 good, 1 not good, 2 `--timeout-minutes` is over, 3 no runner was alive for `noRunnerMinutes` (10). |
| `status [--id <id>]` | all | Queue, runner, results. |
| `cancel --id <id>` | agent | Withdraw a request. |
| `review --id <id> [--accept-notes]` / `reject --id <id> --note ..` | coordinator | The diff was read: it may land / it must not. `--accept-notes` is the coordinator's alone. |
| `hold --id <id> --note <why>` | coordinator | Keep a waiting request, and those stacked on it, out of the runs until `retry`. Its review stays. |
| `retry --id <id>` | coordinator | Queue a held request again. |
| `prepare --unreal-source <project>` | coordinator | Once: copy an Unreal test project for the CI. Godot and Unity need nothing. |
| `start`, `run [--once]`, `now`, `stop [--now]` | coordinator | Start the runner hidden, or in this window; start collecting now; stop. |

A test is named `<kind>:<name>`: `dotnet:--switch`, `ctest:<name>`, `unreal:<test path>`, `godot:<smoke>`, `unity:<Class.Method>`, or
`suite:<id of Tools/test-impact.json>`. `<kind>:*` is every test of the kind. Names are checked against the commit at submit, because a
misspelt name would otherwise fail the whole collected run.

## Files

The root is `G:\libera_agent_test_work_space\localci` (`liberafx-localci` in the temp folder on a machine without that workspace);
`--root` or `LIBERAFX_CI_ROOT` changes it (the tests use their own).

```
config.json                 machine settings, all optional
requests/<id>/request.json  what was asked; written once
requests/<id>/state.json    where it is now
requests/<id>/reviewed.json, rejected.json, cancel    written by the commands
requests/<id>/result.json, result.txt                 for the agent
candidates/<run>.json       a green candidate: commit, base, requests, notes
runs/<run>/<step>/          select.log, results.json, settings.json, logs/, captures/, and what the suites wrote: godot/, unity/, unreal/, unreal-ship/, unity-compile/
runner.json, runner.lock    the runner and what it is doing
wt, work, godot, unity, ue  the CI's worktree and its one warm build per engine
replayed/<key>.json         what one request gave on top of one commit; a day old at most, and safe to delete
stamps/<engine>.json        which sources the built binaries came from
stamps/<engine>.attempt.json  since when every build was of the same sources
```

A request holds: id (a number, the order of arrival), kind (`land`, `try`, `measure`), commit, batch branch, its own commits, the requests
it is stacked on, wanted tests, note, who, when. Every file is written to a temporary name and renamed, so a reader never sees half a
file. Changes of state happen under one short file lock (`queue.lock`). `submit` replays the queue without it (seconds, or about a minute when the batch branch has just moved), takes it to see that
nothing changed that decides whether the work fits, and looks again if something did. Git refs `refs/liberafx-ci/*` keep the commits from being
collected when an agent rebases or deletes its branch.

## States

```
land:     waiting -> testing -> green -> landed
                         |        +--> waiting      (the batch branch moved, or a request of the same candidate was taken out)
                         +--> failed | blocked | conflict | held
try, measure:  waiting -> running -> passed | failed | held
any open state -> cancelled, and for land also -> rejected
```

- **failed**: this request caused a failure, with proof.
- **blocked**: it is stacked on a request that failed, was rejected or was cancelled.
- **conflict**: the batch branch moved and the change no longer applies.
- **held**: the CI could not decide or could not run (cause not found, build folder broken, time limit). The coordinator looks, then
  `retry` or `cancel`. Held requests never hold up the others.

## Collecting

- When idle, a collected run starts 15 minutes (`collectMinutes`) after the oldest waiting request, or at once with `now`.
- What arrives during a run waits for the next one. A long run uses up the 15 minutes, so the next one then starts directly.
- Try requests run before a collected run, at most three (`maxBetween`) in a row, so they cannot starve it. They never interrupt one.
- A measure request starts only when no request for landing waits, because it needs the whole machine.

## The candidate

Each request's own commits are replayed on the batch head in order of arrival. The replay uses `git merge-tree` and writes the commits
directly, without a worktree, so `submit` does exactly what the runner does later. Author, date and message stay. A commit that already
sits on the right parent keeps its hash, a commit whose change is already there is dropped, and the same input gives the same hashes.
Merge commits are refused: the batch branch stays linear. The refusal gives the command for a joined tree: a rebase, then a comparison
with the merged form, which must print nothing.

What a request gives on top of a commit depends on nothing but the commits and the CI's own script, so each such step is written to
`replayed/`. The next `submit` and the runner compute only the steps that are new in the queue. Before that, with 22 open requests, a
replay took a minute, and every hand-in of somebody else made a waiting `submit` do all of it again. What a page's script refused is not
written down, as the script may only have been too slow. A command that takes long says every 30 seconds (`tellSeconds`) what it does.

The tests are the union of what `Select-Tests` selects for the candidate and the wanted tests of its requests.

Before anything is built, `Select-Tests --check` runs on the candidate. `submit` has run it before, in a few seconds: the commit's own script
works in a folder with nothing but its files, and git gives it the commit's list of files, so no checkout is needed (`tests.apart`). A gap can still
open later, when the request that lists a file is taken out. It also refuses scripts that are not Python (#315). A file or an engine test that is in no feature selects no test, so
without this it would land green and untested. The request after which the gap stayed open is refused (*failed*, no test ran) and the rest
goes on without it. A gap that a later request of the same candidate closes is nobody's fault. One the batch head already has blames nobody
either and becomes a note like an older failure.

## After red

Only failed tests are run again. For each failed test:

1. **Unchanged rerun** on the candidate. It passes: *intermittent*.
2. **The batch head alone.** It fails there too: *not from any request*.
3. **Which request.** The candidate is a row of prefixes: head, head + r1, head + r1 + r2, ... The test passes on the first and fails on
   the last, so there is one request where it turns. The feature graph names the suspect (failed test, feature, files, request) and the
   prefixes just before and with that request are tried first. A wrong guess only narrows the search, which then halves the rest;
   requests that are equally likely are halved too. The
   result is always a pair: *passes without this request, fails with it*, everything else equal.

A failure that only two requests make together is found the same way and goes to the later one; the result names what it was tested on.
A test that does not exist yet on a prefix counts as "does not fail there".

A request that is rejected or cancelled during the search ends it before its next step: that request goes out and the rest starts again as a new
candidate. Intermittent and older failures found until then stay in the notes.

**A repair that waits already** (2026-12-23). A request can say which tests it repairs (`submit --repairs suite:unreal-ship`). Before each
step of the search, also the first, the runner looks at the waiting requests. When every failure that is still open has such a request, the
search ends, and the next candidate has these requests and those they are stacked on. The tests that passed are kept (next section). Reason:
in a run with 32 requests one missing `#include` was red and its repair waited, but the runner began with the unchanged rerun.

- One failure without a repair is enough for the search to go on, for all of them.
- A repair is tried once: when the test is red again, the repair is part of the candidate and the search runs as described above.
- The runner believes only what a request says. It does not guess from the changed files.
- The tests that a request says it repairs are wanted, as with `--tests`. The result names them under *Failed earlier in this run*.

The cause and everything stacked on it are taken out, and the rest is tested as a new candidate. What runs then says the next section.

## A pass on an earlier candidate

Inside a batch a test does not run again only because the candidate is a new one (`retest: affected`, 2026-12-22). Until then every run
repeated the whole selection (`retest: all`, 2026-12-19). The reason for the change: a batch now has a line of its own, and its whole
selection runs once more before it goes to `main`, so a full repeat after every small repair only costs time.

The runner reads what earlier runs left in `runs/` (`Tools/liberatools/local_ci/kept.py`). It does not matter whether the earlier run was
red, was stopped, or is the present one before a request was taken out. A test is kept when all of this holds:

- its newest result on a whole candidate is a pass. A failure counts as one, also an intermittent one, and so does a test that did not run;
- Select-Tests does not select it for the difference between the two commits: the one on which it really ran, and the new candidate. The
  whole trees are compared, so a removed request and a moved batch head are part of the difference. After a chain of repairs the comparison
  is still with the commit on which the test ran;
- it is on that earlier commit under the same name (#541). A pass of *every test of a kind*, or of a group of Unreal tests, says nothing about a
  test that came later or was renamed: that one runs;
- the engine paths, the engine programs, the `LIBERAFX_*` variables and the CI's folders are the same (`settings.json` in the step), and
  the result is younger than a day.

In any doubt everything runs: the earlier commit is unknown, a file that no rule knows, or a difference that touches the build files, the CI
or the test tools. Of a stopped run only the suites that had ended count, and those of an engine only when its build belongs to the commit.
Of a runner that was killed nothing counts. A held run counts for what it ran.

A test that a request names with `--tests` is wanted even when no file selects it, but its earlier pass counts like any other.

Select-Tests comes from the candidate, not from the runner. Until batch 15 it leaves `native-fixture-ctest` out when single ctests that
read no fixtures are named beside it (run 20261222-203455 was held for that), so the runner asks for this suite in a call of its own then.

The result lists each kept name with the run and the commit on which it passed, and the headline of the landing counts them. `every test
of a kind` is one name; the result says which of them ran again. The full run at the end of a batch does not go through this queue and
keeps nothing.

**Intermittent and older failures are never hidden.** They blame nobody. The note names the batch head and every run it was compared with,
each with its commit and log, so accepting it is a decision on evidence. The candidate becomes green *with notes*, and then lands only after
`review --accept-notes`, given after the notes were there. An older failure in front of other tests (the fixtures, a build) holds the requests
instead: those tests cannot run. A note from the first pass stays when a later pass of the same run is clean.

## Landing

Only the runner moves the batch branch, and only when all of this holds:

- the candidate is green and every request in it is marked reviewed. A candidate lands whole: a part of it was never tested by itself;
- the batch branch still points at the commit the candidate was built on. If it moved, the requests go back to the queue;
- the branch name matches `batch/*`.

The move is a fast-forward. If a worktree has the branch checked out, the runner runs `git merge --ff-only` there, which brings files and
index along and refuses when local changes are in the way; the runner then waits and says so in `status`. Otherwise it is
`git update-ref` with the expected old value. The runner never pushes and never forces.

Testing does not wait for reviews. The next candidate is built on the newest green one and lands after it. If a request is rejected or
cancelled after green, its candidate and the later ones are taken apart and the other requests are tested again.

A request that was taken back counts no more from that moment, also while the runner has not closed it yet. Its commits can be handed in
again at once (with other tests, for example), and a corrected version does not conflict with it.

## Work stacked on a request

An agent may build on its own handed-in commit and hand that in too. The CI sees which commits belong to an earlier request and replays
only the new ones. After landing, the commits may have new hashes. The result then gives the line to run:

`git rebase --onto <landed commit> <handed-in commit>`

A stacked hand-in made before that rebase also works: the CI knows the old commits as landed.

## Generated pages

`docs/design/feature-graph.md` is written from `Tools/test-features.json` and the registration of the native tests (`Core/tests/cmake`), and nearly every request changes both. `docs/site/node-reference.md` and
its Japanese page are written, by one run of one script, from the node definitions and their texts. Two requests never conflict for such a page: when
a commit conflicts in generated pages only, the CI replays it without them, and at the end of each request that touches a page or its sources it runs
the page's script and puts the result into the request's last commit. So the page also comes right when its author forgot it, and what was tested is
what lands. A conflict in any other file, `test-features.json` included, is refused as before. A script that fails refuses the request with its text.

- The list is `GENERATED` in `Tools/liberatools/local_ci/git.py`: the pages, their script, and **all** that the script reads, scripts that it loads
  too. The script is the candidate's own. It runs in a throw-away folder in the CI's root that holds only those files, never in a checkout, so a
  script that starts to read more fails there, or writes a poorer page, until the list says so; the scenario `real generators` of
  `Tools/Test-LocalCi.py` compares its pages with those of the checkout. `submit` does the same, hence it runs the script of waiting requests too.
- Only pages that a script writes as a whole are in the list: what somebody writes into them by hand is lost. The node lists that
  `Tools/Write-NodeAvailability.py` puts into hand-written pages are not in it.
- The suite `docs-links` still checks `feature-graph.md` in the candidate's checkout (`--check`).

## When something stops in the middle

- One runner: it holds `runner.lock` open, and the system frees it when the process ends, however it ends.
- The runner waits for `queue.lock` as long as it takes and logs it once a minute; a command gives up after `lockMinutes` (2). On 2026-12-23 the
  runner had that limit too, and the result of a try was lost.
- A run counts only when its candidate file was written, at the very end. On start, requests in `testing` or `running` without one go back
  to `waiting` and everything is run again.
- If the branch had moved but the state was not written yet, the branch contains the candidate, and the runner marks it landed.
- A test process the old runner left behind is stopped, if the recorded process id and start time both match. Build servers that other
  agents share (`mspdbsrv`, `VBCSCompiler`, the Unity licensing client) are left alone.
- With no runner, nothing is tested. `status` and `submit` then say in red that nobody works on the waiting requests. `wait` says it
  after a minute (a restart takes some seconds and is no news) and ends with its own code (3) after `noRunnerMinutes`. The request stays queued.
- **The runner's own scripts change** when a change to the CI lands in the checkout it was started from. It has the old ones in memory. It
  compares them between two runs, gives the lock back and starts a new runner with the new ones. If that one ends at once, the old runner
  goes on and writes why to `runner.log`, until the scripts change again. `run --once` finishes its queue first.
- `start` hands nothing of its caller's on to the runner, so `start | tail` ends with `start`.
- `stop` ends after the current run. `stop --now` ends the current step; its requests go back to waiting.
- **Several requests are red for reasons that are already clear**: `reject --id <id> --note <why>` for each, `stop --now`, `start`. The search ends
  at once, the rejected ones and what is stacked on them go out, and the rest is tested as a new candidate.

## A failure shows while the run goes on

`Select-Tests` writes one line to `work/progress.jsonl` when a suite ends: name, result, time, failed tests. The runner reads it every second and writes
"FAILED [unreal] after 676s: unreal:Libera.Runtime.X" to `runner.log`; `status` shows the ended suites of the current step below the runner's line. After a
red suite the logs written so far are copied to the run's folder at once, and all of them again at the end, because the next run overwrites `work`.

The runner sets `LIBERAFX_KEEP_ENGINES`: when one engine fails, the others go on, also those that still wait for their lock, so one run finds as many faults
as possible. Without it (a run by hand) a failure still cancels the ones that wait. A red suite before the engines still ends the run.

## One warm build per engine, and no stale build

There is one worktree and one build folder or project per engine, always the same paths, so builds are incremental. git gives every file it
changes a new time, also when going back to an older commit, so the build tools see it.

Another program can have a file open at the wrong moment: a build server that a stopped run left, a virus scanner. git then calls a file changed that it only
could not open. So when the worktree is not clean after the checkout, the runner writes `worktree-not-clean-<n>.txt` into the run's folder (the
status, the diff, each file's size and time, and who has it open) and checks out once more. Only the second failure holds the run. A folder that cannot be deleted
is tried again for 30 seconds; the error then names the processes that Windows can tell. The runner never stops
such a process: it stops only what it started itself, the tree under its own child process, each by id and start time. So that this holds for build nodes too,
its builds use their own (`MSBUILDDISABLENODEREUSE`): a node that builds share may work for an agent when the run is stopped.

After each run the CI checks that the binaries belong to the commit. `stamps/<engine>.json` keeps a key over the compiled sources of the
commit and the hashes of the binaries. The check fails when the sources changed and no binary was written during the run, when a binary changed
outside a run, when the Godot build folder or the Unreal plugin link belongs to another checkout, or when Unity's staged library differs from the
one just built. The run then does not count: the build outputs are deleted, it is built from nothing and tested once more. If the
check fails again, the requests are held. A build that an earlier, interrupted run made from the same sources is accepted.

CMake refuses a native build folder whose `CMakeCache.txt` names other sources than the checkout's `Core`. Before a build, `Select-Tests` deletes
such a folder in its work folder when it was made for this checkout (`Core` was moved) or when the work folder is the checkout's default one. In
a work folder that somebody passed in, a build of another checkout may still be in use: the run stops and says so.

This looks from the outside. Building the source key into each binary would be stronger, but changes product code.

## Fixtures are kept

Making the compiler fixtures needs a native build, a .NET build and more than 70 runs of the writers. The fixtures of the last 12 different
inputs are kept in `work/fixture-cache`, so a request that changes nothing they are made from copies them, in seconds, without a build.
`Tools/liberatools/fixture_cache.py` does this for every run of `Select-Tests`, also an agent's. Runs that land use it too.

A stale fixture must be impossible, so the key works the other way round: everything is an input, unless it is on a short list.

- **In the key:** every tracked file of the commit, every local change, every ignored file that is not a build output, MSBuild's files in the
  folders above, the versions of .NET, CMake, the C++ compiler and Python, the variables the programs read, and the exact commands with their folders.
- **Left out (`NOT_READ`):** `Plugins`, `Tools`, `.agents`, `.github`, `docs/design`, and Core's tests and benchmarks. A file in there is an input
  again when a project file outside names it, or when it is listed in `READ_ANYWAY`.
- **Unknown means "make it":** no git, a tool without a version, a project path that cannot be resolved, or a new line in a C# file or in
  `regen-fixtures.py` that names one of these folders gives no key. The run then makes the fixtures and says why. `Test-FixtureCache.py` fails in the last case, so it is noticed.
- **Two runs write the same bytes (Windows).** So a difference between two fixture folders is a real change. `regen-fixtures.py` names each writer in
  `LIBERAFX_FIXTURE_IDS`, and the test program then replaces the function of Windows behind `Guid.NewGuid` by a list made from that name
  (`Tests/SteadyIds.cs`): one place instead of the hundreds that take an id. Three short writers run twice each time and must agree;
  `Test-FixtureCache.py --prove` compares all files. On other systems the ids are new in every run.
- Nothing is kept when a writer failed or when an input changed during the run. A kept file whose hash is wrong makes the entry worthless.

`Tools/Test-FixtureCache.py` (suite `fixture-review`, selected also by every C# file it looks through) changes a converter file, a Core file, a fixture source and others, one at a time, and checks that the
result is new each time. `--prove <folder>` makes the real fixtures with and without all the files that are left out and compares them; run it
after changing one of the lists. `LIBERAFX_FIXTURE_CACHE=off` always makes the fixtures; the final run before `main` uses it.

When they are made, up to 8 writers run at a time (`LIBERAFX_FIXTURE_JOBS`). Suites that only load `liberafx_native` build that library and not the native
tests. The .NET test program is built for an engine suite only when a chosen test has a `driver`.

A try run whose fixtures could not be built or made says `NOT TESTED` in its first line.

**A step of the fixtures that ends with an error runs once more**, because one such failure means that nothing is tested. `regen-fixtures.py` does it, for
every caller:

- Only that step runs again, once, with an empty data folder, after everything that it wrote is deleted. A timeout, a step that builds and one that
  writes beside its own input get no second attempt (`Step.writes`).
- A pass at the second attempt is never hidden: the script prints a line `PASSED ONLY AT THE SECOND ATTEMPT`. The CI makes an *intermittent* note of
  it, which needs `review --accept-notes` like that of a test, and the first line of a try run names the step. Such fixtures are not kept, so no later run
  takes them without that word.
- The output of both attempts is in the run's folder, under `fixtures`.

## Green results are kept (#597)

The same content is not tested twice. A suite marked `"kept": "checkout"` in `Tools/test-impact.json` is not run again when a run with the same key was green:
after a merge that changed nothing, in another worktree, or after a red suite that had nothing to do with it. The run says which commit it was green on, and
when. The builds that only this suite needs are not made then. `Tools/liberatools/kept_results.py` decides; the results are in `.kept-results` of the test workspace.

- **In the key:** every file of the checkout without an exception, the commands, the variables, the tools, the system with its graphics driver and fonts, and by content the
  fixtures, the engine and its project. Paths are written relative to the checkout.
- **Unknown means "run it".** A red, skipped or `parallel-only` result is never kept, a result is not kept when an input changed within the run, and a red one deletes the green ones of that suite.
  Nothing older than 7 days is taken.
- `--all-fresh` takes nothing over and makes the fixtures: the run for a release. `LIBERAFX_KEPT_RESULTS=off` neither takes nor keeps. Captures and pictures of a suite that was taken over are not written.
- `Tools/Keep-Result.py` does the same for one command of another script.
- The local CI does not use this: it has its own rule for tests that passed (above), and it checks that an engine was built from the commit.

**Measuring which files a suite reads does not pay (decided 2027-01-02, built once and deleted).** Every commit for which `Select-Tests` chooses .NET suites changes the
test program or the native library, which all of them read: of 91 chosen suite minutes in 20 commits, and of 841 in 100, none could have been taken over.

## Memory

An engine that runs out of memory takes everything else on the machine down with it, and which test it hits is chance. Five things keep that
out of the results (`Tools/liberatools/memory_watch.py`):

- **Before an engine run**, the runners of all three engines wait until the machine has room for the usual peak of the engine (at most a quarter of
  the memory on a small machine) above what must stay free: 6 GB of RAM and 14 GB of commit, less on a small machine. One line says how much is
  free and which five programs hold the most, all processes of one name together. After 20 minutes
  (`LIBERAFX_MEMORY_WAIT_SECONDS`, 0 = do not look) the run starts all the same, and says to look at the memory first if it fails. The check only looks; it never ends a process.
  The summary and `runner.log` tell the time of this wait apart from the time of the tests (`MemoryWait`).
- **Before a build of the Unreal plugin** (27 GB at its peak), the lock waits in the same way (`Tools/liberatools/engine_lock.py`): 38 GB of commit must be
  free on a machine with 102. It holds no compile slot meanwhile, and says every minute what is missing and how long it has waited. After 5 minutes the build of the
  CI goes before every compile that an agent has not started yet; the CI's own other compiles go on. After the 20 minutes it starts all the same. A build inside a
  script that already holds a compile slot does not wait, as it would keep that slot. Another limit in GB of commit: the file `unreal-build.room` in the lock folder.
- **While an Unreal editor runs**, it is stopped when less than that is free. Its runner then waits for enough memory and starts it once more, in the same
  run; the log says so, and `stopped-ue.log` stays. When that is stopped too, the CI does not count the run: the requests wait and
  run again, and nobody is searched for. The other suites of that run keep their result. One case is different: an editor that itself held more than twice its usual peak
  would do so in every run, so the requests are held until somebody has looked.
- **The build of the shipped Unreal plugin**, which runs beside the editor, starts 8 compilers at most. Unreal's build tool would start one for each core,
  and 16 took 28 GB of commit within a second on 2026-12-23; the CI's editor was stopped for it with 3.5 GB of its own.
- **Builds of the CI** leave no idle build nodes behind (`MSBUILDDISABLENODEREUSE=1`, set for every program the runner starts). On 2026-12-23 about 100 idle nodes of other
  builds held 30 GB, and the CI's editor was stopped for it.

The usual peaks, measured in runs of the CI and of agents in December 2026: a whole Unreal run holds 9 to 15 GB (the last four 14.5 to 15.0); an editor with one test 6.4 to 8.1 GB, with
eight tests 10.3 GB. So a run that names its tests counts 8 GB and half a GB for each, at most 15. One Unity editor holds 3 GB and its shader
compilers 2, so 5 for each editor that runs at once. Godot holds 2.8 GB, so 3.

## Locks

A try or measure request that is cancelled while its job waits for a lock gives the wait up within seconds (`LIBERAFX_LOCK_GIVE_UP`,
`Tools/liberatools/engine_lock.py`). A job that already has its lock runs to its end.

The runner holds no engine lock. `Select-Tests` and the engine runners take the same locks as always, so the CI and agents that still run
engines themselves exclude each other. Compiling, in the CI and elsewhere, takes a slot of the lock `compile` (2 of them), so a run never waits
for a slot of its engine because somebody compiles. The CI counts one compile slot more than everybody else and is the next in the queue of
the Unreal builds, so that it does not wait behind the compiles of many agents. All others are served in the order in which they came. A lock that was not free in time is not a test failure: the requests go back to waiting.

## Disk

About 20 GB for the warm builds (Unreal project and cache 7 GB, work folder with fixtures and captures 11 GB, the rest Godot and
Unity). Logs and captures are kept for the last 20 runs (`keepRuns`); result texts stay. Compare with about the same again for every agent that keeps its
own engine copies today.

## Choices

| Question | Chosen | Other way |
|---|---|---|
| Land a candidate when only some of its requests are reviewed? | No, as a whole | Land the reviewed first part, which was not tested by itself |
| A green candidate with an intermittent or older failure? | Waits for `review --accept-notes` | Land and only report |
| Repeat everything on every new candidate? | No, only what changed since the test passed (`retest: affected`, 2026-12-22) | `retest: all` in `config.json` |
| When does `wait` end? | At green | `--until landed` |
| Who keeps the runner alive? | `start` by the coordinator; a hidden process of its own | A Windows task at logon |

## Tests

`Tools/Test-LocalCi.py` (suite `local-ci`) runs the logic against throw-away repositories with a stand-in for `Select-Tests`
(`Tools/liberatools/local_ci/stub_select_tests.py`), without engines, in about a minute. `--mutations` breaks the logic at one place at
a time and checks that the matching scenario notices; run it after changing the CI.

Measured with one real Godot smoke (2026-12-19, busy machine): the first run 13 min without lock waits, because it builds everything and
regenerates the fixtures; the second, with warm builds, 2 min 46 s, of which the fixtures take 2 min 11 s. Since
2026-12-22 the fixtures are made again only when one of their inputs changed.
