# Scripts in Python (#315)

Every test, tool and build script becomes one Python 3.12 script for Windows, Linux and macOS (standard library only). About 50 files in
PowerShell and bash are moved in stages. The rules are in the skill `liberafx-local-test-suites`, "Scripts are Python".

## Layout

```
Tools/liberatools/        the shared logic, one package, no command line of its own
  paths.py                the test workspace, or the temp folder where there is none
  processes.py            start time, tree and stopping of processes      (a branch per system)
  files.py                copy and delete big trees, read-only, long paths (a branch per system)
  crash_dialogs.py        no Windows crash dialog; the name of a crash     (a branch per system)
  engine_lock.py          slots, the measure lock, stale locks
  test_captures.py, test_skips.py, ue_automation_log.py, unity_template.py
Tools/<Verb-Name>.py      thin commands; they keep the name of the script they replace
Tools/Test-<Name>.py      the checks, also under their old names
Tools/LiberaToolsBridge.py  for the scripts that are still PowerShell; deleted with the last of them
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
  with `NtSetInformationProcess(ProcessDefaultHardErrorMode)`, which is what `SetErrorMode` does inside. Undocumented, so a test checks it, and
  it goes away with stage 3.
- **Objects** (a read Unreal log, skips, capture rows) come back as JSON.

Then stage 2 ports the runners, which import the package directly and stop using the bridge; stage 3 `Select-Tests`; and so on. Each
stage deletes the bridge commands nobody calls any more.

`Invoke-WithEngineLock.py` takes an argument list after `--` instead of a PowerShell text, so that nothing goes through a shell. Several
steps under one lock are separated by `--then`; a step runs only when the one before ended with 0. A timing in the local CI is still written as
PowerShell text (`measure -Run`); the CI starts `pwsh -Command` itself until stage 4.

## The lock and older checkouts

Old checkouts and a running local CI use `EngineLock.psm1` for some time. The folder, the file names, the fields of the record (`pid`,
`processStart`, `purpose`, `user`, `machine`, `started`, `exclusive`), the environment variables and the order of the steps are therefore
unchanged. `Tools/Test-EngineLockSlots.py` runs every case three times: all holders Python, and the holders alternately from the old
PowerShell module (read from git history) and Python, starting with either. The mixed runs can go when no old checkout is in use.

Two things are stricter than in the old module: a lock file counts as this process's own only when the start time fits too (a reused process
id), and a stale file is read once more directly before it is deleted, because another waiter may have replaced it in between.

## Linux and macOS

The branches for process start times, process trees, the Unity Hub folder and signals are written but have run on Windows only.
