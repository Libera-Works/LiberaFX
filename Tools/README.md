# Tools

Scripts for working on this repository, in Python. Run them from its root; each says at its top what it does.

- `Select-Tests.py`: which tests your changes need. `Replay-TestSelection.py` plays its rules against the red runs of the past.
- `Write-*.py`: write generated files. With `--check` they only tell whether a file is out of date.
- `Export-EngineSdk.py`: the files a release holds for each engine.
- `Test-*.py`: tests of the tools.
- [Packaging](Packaging): how the editor is put together for a release.
- [Benchmarks](Benchmarks): speed comparisons.
