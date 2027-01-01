---
name: liberafx-agent-integration
description: Run LIBERA FX work through parallel worker agents in git worktrees and integrate their branches into main — brief workers, avoid shared-file and shared-engine-project collisions, resolve the recurring append-only merge conflicts, and run the post-merge checks that catch what a single worker could not see.
---

# LIBERA FX worker agents and integration

Use with `liberafx-issue-delivery` (what "done" means for an issue) and `liberafx-local-test-suites` (how to run each check).

## 1. Briefing a worker

A worker knows only its prompt. Every brief states:

- **Goal and scope.** List the files and docs to read first: the design doc in `docs/design/` and the relevant `.agents/skills/*`. Say what is out of scope and which other agent owns neighbouring files.
- **Which engines it may launch.** Name them, because launching needs permission (see memory and `liberafx-issue-delivery` step 3). The default is none: compile only.
- **Shared engine projects.**
  - The Unreal test project's plugin is a junction to the main checkout's `Plugins/Unreal/LiberaRuntimeForUnreal`. A worker that must run UE copies its changed files into the main checkout, backs up the originals first, and restores them byte for byte afterwards. It must never re-point the junction.
  - The staged Unity project is shared too. A worker re-stages it from the main checkout when it finishes.
  - Only one worker at a time may build or run a given engine project. Serialize them.
- **Repo rules.** Docs EN+JA, MCP descriptions, the operator skill (`Skills/liberafx-operator/`), `Tools/test-features.json` and the feature graph (`docs-sync` skill). Files over ~1000 lines get split. Commit on the worktree branch with the Co-Authored-By line. **Do not push or merge.**
- **Report format.** The cause or design, the changed files, the tests run with pass/fail, what was *not* run, and the follow-ups.

## 2. Reading a report

- A worker's claim that a failure is "pre-existing" or "unrelated" is a hypothesis. Rerun the suite on main before you believe it. In practice it is often a test the worker's own feature made stale: a default graph changed and a test still expects the old node.
- A fix in one engine can break another. Example: turning a buffer from an SRV into a UAV fixed Unreal's SRV budget but pushed Unity past 8 UAVs. Run every engine that shares the changed contract, not just the one in the report.

## 3. Integrating

1. In the worktree: `git rebase main`. On main: `git merge --ff-only <branch>`. Never create a merge commit.
2. `git worktree remove --force <path>`, then `git branch -D <branch>`. "Permission denied" on deleting the directory is harmless.
3. **Recurring conflicts are append-only lists. Keep both sides, in a stable order:**
   - the node-id map in `Editor/Models/Graph/GraphNodeDefinition.cs`
   - the texts of the samples in `Editor/Assets/Samples/Samples.json` (a sample itself is a file of its own; a conflict inside a `.lfxproj` is settled by hand, then `--save-samples` writes the file as the editor does)
   - the sample list in the `AssetMcpTools.cs` description string (it is often inserted twice: check both)
   - `docs/site/engine-differences.md` and `docs/site/ja/engine-differences.md`
   - the test targets in `Core/tests/cmake/<feature>.cmake` (one file per feature since #238, so conflicts are rarer)
   - the sections of design docs that both branches extended
4. **Regenerate rather than merge generated files:**
   - the feature graph: `python Tools/Write-FeatureGraph.py`
   - shaders: `dotnet run --project Converter/Cli/LiberaFx.Converter.csproj -c Release -- shaders`, then `-- shaders --verify`
   - limits: `LbLimits.generated.h`, through its generator
   
   Commit the regeneration separately.

## 4. After the merge, before the push

Run once, on main, after the last merge of a batch:

- `shaders --verify` and the feature-graph check
- native `ctest`
- the Godot glue build (compile only)
- the .NET suites that cover the touched areas (`Tools/test-features.json`)
- fixture regeneration, when the compiler, package or schema changed. Keep the old fixture folder next to the new one until the engines pass.
- the UE and Unity automation for the changed contracts. Godot smokes only with permission.

Then push, tick the issue boxes, and close the issue with a Japanese completion comment that lists the evidence and the leftovers.
