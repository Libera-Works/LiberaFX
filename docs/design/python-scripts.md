# Scripts in Python (#315)

Every test, tool and build script is one Python 3.12 script for Windows, Linux and macOS (standard library only). About 50 files in
PowerShell and bash were moved in stages. The rules are in the skill `liberafx-local-test-suites`, "Scripts are Python".

## Layout

```
Tools/liberatools/        the shared logic, one package, no command line of its own
  paths.py                the test workspace, or the temp folder where there is none
  processes.py            start time, tree and stopping of processes (never by id alone)   (a branch per system)
  files.py                copy and delete big trees, read-only, long paths (a branch per system)
  crash_dialogs.py        no Windows crash dialog; the name of a crash     (a branch per system)
  engine_lock.py          slots of engines and compiles, the measure lock, stale locks
  lock_queue.py           tickets: who waits longest for a lock is served first
  engine_run.py           what the runners share: which tests, a process with a time limit, results  (stage 2)
  unity_project.py        the Unity project: editor version, packages, staging the package           (stage 2)
  test_captures.py, test_skips.py, ue_automation_log.py, unity_compile.py, unity_template.py
  unreal_ship_build.py    building the Unreal plugin as it is shipped, incrementally or from nothing
  test_selection.py       the impact map, the feature graph, which suites and tests a change needs   (stage 3)
  suite_run.py            running the selected suites, side by side at the end, test-timing.json      (stage 3)
  test_names.py           "godot:<smoke>,suite:<id>": reading names, naming the failed tests          (stage 3)
  program_switches.py     the .NET switches a change to Tests/Program.cs touches                      (stage 3)
  local_ci/               the local CI: queue, candidates, builds, causes, landing, runner            (stage 4)
Tools/<Verb-Name>.py      thin commands; they keep the name of the script they replace
Tools/Test-<Name>.py      the checks, also under their old names
.agents/skills/liberafx-local-test-suites/scripts/<name>.py   the suite runners and staging commands  (stage 2)
  packaging.py, package_checks.py   what a release is made of, and its checks                         (stage 5a)
  doc_links.py, benchmarks.py       the links in the documents; what the timing scripts share           (stage 5b)
```

A command finds the package because Python puts the script's own folder (`Tools/`) on its path. Scripts outside `Tools/` (the skills' ones,
stage 2) insert that folder first.

## Who uses the shared modules, before stage 1

| Module | Importers |
|---|---|
| `EngineLock.psm1` | `Select-Tests`, `Invoke-WithEngineLock`, the three engine runners, `UnityLibraryTemplate`, `Build-UnrealBinaryPlugin`, `Package-UnrealBinaryReleases`, `Measure-VmBaseline`, `Measure-ParticleCommit`, `Run-UnityFountainComparison` |
| `CrashDialogs.psm1` | `Select-Tests`, the three engine runners |
| `TestCaptures.psm1` | `Select-Tests`, the three engine runners |
| `TestSkips.psm1` | the three engine runners, `UeAutomationLog`, `TestSpecs` |
| `UeAutomationLog.psm1` | `run-ue-tests`, `TestSpecs`, `LocalCi/CiRun` |
| `UnityLibraryTemplate.psm1` | `stage-unity`, `run-unity-verifications` |

The importers belong to the stages 2 to 5.

## The order, with one logic at every step

**The modules go first, all in stage 1, and the PowerShell scripts that remain call the Python ones** through `Tools/LiberaToolsBridge.py`.

- Porting the importers together with the modules would be stages 1 to 5 in one change: `Select-Tests` alone imports three of them.
- Leaving a module until its last importer goes would mean two versions from stage 2 on.
- A module is only called at the edges of a run (take a lock, open a capture folder, read a log), so a call of about 0.1 s each is cheap.

What a PowerShell script cannot get from a child process is solved like this:

- **A lock belongs to a process.** The lock file names a process, and the lock is free when that process is gone. The bridge takes the lock
  *for the calling script* (`--owner-pid $PID`) and ends; the script holds it until it ends or gives it back, as before. The bridge
  prints the holder's process id, which the script puts into `LIBERAFX_ENGINE_LOCK_OWNER_<ENGINE>`, so that its children run under the lock.
  While it waits, the bridge watches the script and ends without a lock when the script is gone.
- **The error mode belongs to a process.** `SetErrorMode` works on the caller only; for the calling script the bridge sets the same value
  with `NtSetInformationProcess(ProcessDefaultHardErrorMode)`, which is what `SetErrorMode` does inside. Only `Select-Tests.ps1` needed that; it
  went with stage 3.
- **Objects** (a read Unreal log, skips, capture rows) come back as JSON.

Then stage 2 ports the runners, which import the package directly and stop using the bridge; stage 3 `Select-Tests`; and so on. Each
stage deletes the bridge commands nobody calls any more.

`Invoke-WithEngineLock.py` takes an argument list after `--` instead of a PowerShell text, so that nothing goes through a shell. Several
steps under one lock are separated by `--then`; a step runs only when the one before ended with 0. Since stage 4 a timing in the local CI
(`measure --run`) is an argument list too.

## Stage 2: the suite runners

`regen-fixtures`, `run-dotnet-suites`, `run-godot-smokes`, `run-ue-tests`, `run-unity-verifications`, `stage-unity` and `stage-ue-plugin` keep
their names and places; options are `--lower-case` (`-TestBin` is `--test-bin`). The files others read keep their form: `results.json` (Godot,
Unity), `dotnet-results/summary.txt` and `times.txt`, the Unreal logs, and the lines the suites' patterns look for.

- Every process of a runner starts in `engine_run.start`. `Tools/Test-EngineRunners.py` puts a small program in its place and checks the arguments,
  variables, results, exit codes, time limits and staged files without an engine.
- More arguments for the Unreal editor stand after `--`. Unreal puts the quotes around values with spaces back itself, so a plain argument list is enough.
- Trees are copied in Python on every system: `files.copy_tree` for a whole new copy, `files.sync_tree` where only what changed may be touched
  (a staged package or plugin, so that imports and builds stay incremental).
- Changed on purpose: `run-dotnet-suites` ends with 1 when a suite failed (it ended with 0 and only said so); `run-ue-tests` deletes the log of an
  earlier run first, so an editor that never started cannot pass by it.
- `LiberaShaderWarmup.cs` still names the old runner in a comment: its text is part of the Unity template's hash, so correct it with its next real change.

## Stage 3: Select-Tests

`Tools/Select-Tests.py` has the options of the old script as `--lower-case`. `test-impact.json` and `test-features.json`, the data of
`--selection-json`, `test-timing.json`, the work folders, the log files and the build locks (`build-<hash>`) are unchanged, so old and new checkouts
and the local CI work side by side.

- `Tools/Select-Tests.ps1` stayed as a few lines that handed over, for the PowerShell CI, and went with stage 5b.
- `Tools/Test-TestSelection.py` runs made-up suites through the real command: steps that fail in every way, setup, required suites, engine runs,
  suites side by side and their cancelling. Nothing checked that part before.
- Changed on purpose: a path that no rule maps now really runs every test. The old script selected every suite and then skipped the .NET, native and
  engine ones, because the feature graph had no test for the path.
- A program's output is read as UTF-8, or as the machine's code page where it is not valid UTF-8; the logs are UTF-8.

## Stage 4: the local CI

`Tools/LocalCi.py` has the commands of the old script with `--lower-case` options; `Tools/liberatools/local_ci/` has one module for each old
file (`tests` was `CiRun`). The folder of the queue and its files are unchanged, so the Python runner goes on with the queue of the PowerShell one,
with its green candidates and warm builds. The two exclude each other through `runner.lock` and `queue.lock`.

- **Changing over:** `stop` the old runner, land this stage, `start` the new one. A timing that still waits with a command as PowerShell text
  is held; hand it in again. A commit without `Tools/Select-Tests.py` (from before stage 3) is not tested; rebase it.
- New: the runner starts itself again when its own scripts changed, `start` keeps nothing of its caller open, and what was taken back can be
  handed in again at once ([local-ci.md](local-ci.md)).
- The CI's project gets its plugin link from `Install-LiberaRuntimeForUnreal.ps1`, which was PowerShell until stage 7.

## Stage 5a: release and packaging

`Export-EngineSdk`, `Stage-CopyReadyEngineFolder`, `Copy-DotnetRuntimeNotices`, `Build-UnrealBinaryPlugin`, `Package-UnrealBinaryReleases`,
`Tests/Verify-EngineSdkPackaging` and `Tests/Verify-UnrealPluginPackaging` keep their names, with `--lower-case` options. The logic is in
`packaging.py` (what is made) and `package_checks.py` (what is verified); `Tools/Test-Packaging.py` checks both with a small made-up repository.

- The outputs of the old and new scripts were compared as whole folders, for the four engines, the copy-ready folders, the staged Unreal plugin and its
  zip: the same files with the same bytes, except `VERSION.json` and `sdk-manifest.json`. These have line feeds on every system now, and the
  manifest's paths have forward slashes (a manifest made on Windows had backslashes). The plugin's install manifest differs in the hash of `VERSION.json` only.
- New: the manifest check refuses backslashes and files that the manifest does not name; `__pycache__` is never exported.
- `Tests/UnrealInstallerTests.ps1` is gone. Nothing ran it, and it failed, because its list of the C ABI files came from a CMake file that no longer
  names them all. What only it checked (each Core file compiled once, all shaders installed, an old generated wrapper removed) is in `Verify-UnrealPluginPackaging.py`.
- `Tools/Check-Release.py` is new: it packs, checks and compares a release, which was done by hand before (`Tools/Test-CheckRelease.py`).
- `packaging.install_unreal_plugin` is the one place where the packaging calls the installer.

## Stage 5b: verification, timings, screenshots, review, fixtures

Deleted, because nothing used them any more:

- `Tests/Invoke-Issue71Acceptance.ps1`: the one-time acceptance run of #71. It used names that are gone (the Unity package, the plugin and its tests before
  the rename, one editor version), so it could not pass. The engine suites cover what it checked.
- `Plugins/Godot/Tests/RunFluid2DBatch.ps1`: ran eight smokes that `run-godot-smokes.py` runs from `smokes.json`.
- `Tools/Select-Tests.ps1` (see stage 3) and `Tools/LiberaToolsBridge.py`: their last callers are Python.

The others keep their names, with two exceptions: `review-preflight` is one script instead of two, and `Tools/Invoke-LocalVerification.ps1` became
`Tests/Verify-Packages.py`. Only its packaging part was in use (suite `packaging-verify`); its .NET, native and engine parts did what `Select-Tests` does.

`Measure-VmBaseline`, `Measure-ParticleCommit`, `Run-UnityFountainComparison` and `RunGpuCanonical` take their engines along when they are killed. The three
timing scripts end with 75 when an engine outside every lock kept them from measuring, and with 76 when one ran beside the measurement.

- `CreateRibbonSmokeFixture`: the same packages as before, except for the order of the keys in one JSON object.
- `RunGpuCanonical` takes the Godot lock for the comparison and makes its folder new itself; it refuses a folder that it did not make.
- `New-LiveGameSessionRoot` works on Linux and macOS too (mode 0700). On Windows the rights are the same as before.
- `Measure-VmBaseline` and `Measure-ParticleCommit` run the same programs with the same arguments and write the same tables. `Measure-ParticleCommit`
  fails when the commit has no fixture that was asked for, and leaves a folder alone that is not its worktree.
- `Capture-PrivateDocumentation` runs on Windows only, because the editor names its endpoint on a named pipe.
- `Tools/Test-DocumentationTools.py`, `Tools/Test-Benchmarks.py`, `Tools/Test-LiveGameTools.py` and two cases in `Tools/Test-EngineRunners.py` check them with
  stand-ins; before, nothing did.
- Afterwards, in a commit of its own: the fixture writer `--issue71-e2e-fixtures`, which only `Invoke-Issue71Acceptance` called, and the old script names in
  comments of the engines' tests.

## Stage 6: no new script for one system

`python Tools/Select-Tests.py --check` refuses every tracked `.ps1`, `.psm1`, `.psd1`, `.sh`, `.bash`, `.zsh`, `.bat`, `.cmd` and `.vbs` file, without
exceptions. GitHub runs that command in `build.yml`, and the local CI on every candidate, where the request that brings such a file is refused before anything is built.

- The steps in `build.yml` stay `shell: pwsh`: GitHub has it on all three systems, they set variables and call programs, and none calls a `.ps1` any more.
- Left on purpose: `local_ci/build.py` still takes the installer's `.ps1` in a commit that has no `.py`; it can go when no commit
  from before #315 is tested any more. The old lock module is no longer tested (2026-12-26): no checkout is left that takes a lock with it. `AppUpdateService` writes a small `.cmd`
  when it updates the editor on Windows; that is the product's, not a file of the repository.
- `docs/` shows commands in PowerShell notation where users type them; that is notation, not a script.

## Changed names and options

For commands written down elsewhere. The names that users meet were in the notes of 2026.12.579. Every option is `--lower-case-with-dashes` now:
`-ProjectPath` is `--project-path`. A list is one word, `1,8,32`. Only what is not just that is named here.

| Before | Now |
|---|---|
| `Tools/Invoke-LocalVerification.ps1 -SkipDotNetTests -SkipRuntimeTests` | `python Tests/Verify-Packages.py` |
| `Tools/Invoke-LocalVerification.ps1 -IncludeEngines ...` | `python Tools/Select-Tests.py --run --include-engines ...` |
| `Tools/Measure-VmBaseline.ps1 -OutDir` | `python Tools/Measure-VmBaseline.py --output-directory` |
| `Tools/Invoke-WithEngineLock.ps1 ... -Command "<text>"` | `python Tools/Invoke-WithEngineLock.py ... -- <program> <arguments>` |
| `review-preflight.ps1`, `.sh` | `python review-preflight.py` |

## Stage 7: the Unreal installer

`Plugins/Unreal/Install-LiberaRuntimeForUnreal.py` is run with `python` on every system; there is no starter for one system
(user, 2026-12-20): macOS and Linux usually have Python, and on Windows an installation from the sources is for developers, who can install it.
The plugin folders of a release, prebuilt or source, are copied and need neither Python nor the installer.

- It stands alone (it ships in the SDK without `Tools/`), needs Python 3.11 or later and no packages, and says so on an older one.
- The installed files are the same bytes as before. The install manifest keeps its form and this system's separators, so an installation of the old
  script can be updated by the new one and the other way round; both were tried. Reading accepts either separator.
- Changed: the copies are not read-only when the sources are; the list of Core files that the module includes is gone, because the wrappers say it.
- The local CI takes the `.ps1` of a commit from before this stage, if that has no `.py`.

## The lock and older checkouts

Old checkouts and a running local CI use `EngineLock.psm1` for some time. The folder, the file names, the fields of the record (`pid`,
`processStart`, `purpose`, `user`, `machine`, `started`, `exclusive`), the environment variables and the order of the steps are therefore
unchanged; `heldSince`, when the job got its slot (`started` is when it asked), and `copy`, the checkout whose scripts it uses, were added later. `Tools/Test-EngineLockSlots.py` runs every case three times: all holders Python, and the holders alternately from the old
PowerShell module (read from git history) and Python, starting with either. The mixed runs can go when no old checkout is in use.

Two things are stricter than in the old module: a lock file counts as this process's own only when the start time fits too (a reused process
id), and a stale file is read once more directly before it is deleted, because another waiter may have replaced it in between.

Since 2026-12-23 a waiting job draws a numbered ticket (`Tools/liberatools/lock_queue.py`) and those with a ticket are served in order. Until
then whoever looked first after a release got the slot, and one job waited for an hour while later ones passed it. Older checkouts neither
draw tickets nor see them (they are not `*.lock` files), so beside them:

- Each waiting job, old or new, has the same chance for a freed slot as before. The first in the queue looks as often as all of the queue
  together would have (every 5 seconds divided by the number of tickets, at least 0.25 seconds), so the queue as a whole loses nothing to the old ones and
  takes nothing from them.
- What the queue wins goes to its oldest job. Among the old ones it stays a matter of luck, and a job with a ticket can still be passed by
  an old one. That ends when no old checkout waits any more. `Invoke-WithEngineLock.py --status` lists the commands that wait in no queue.

An Unreal build needs two locks, `compile` and `unreal-build`. It takes both in one step and holds neither while it waits for the other. While
`unreal-build` is not free, it sets the time of its compile ticket to 1970. Others then pass the ticket, as they pass one of a process that has stopped looking;
copies with tickets from before this rule do the same.

## Linux and macOS

The branches for process start times, processor time, process trees, the Unity Hub folder, signals, and the names of libraries, programs and the Unreal
editor are written but have run on Windows only.
