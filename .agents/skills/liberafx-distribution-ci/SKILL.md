---
name: liberafx-distribution-ci
description: Build, verify or publish LIBERA FX releases and prereleases, maintain GitHub Actions and SDK artifacts, and complete versioned GitHub Pages release notes.
---

# LIBERA FX distribution CI

- Start with `.github/workflows/build.yml`, `Tools/Export-EngineSdk.py`, and `docs/sdk-distribution.md`. For a hosted failure, identify the exact run, commit, job, OS, and failing step. Distinguish compile, test, packaging, and upload failures; inspect the produced file or the failed command before blaming the build.
- Preserve `year.month.build`: derive year/month from workflow run creation in JST and build from run number, so reruns retain the version. Keep artifact names, editor About, macOS bundle metadata, and build/SDK manifests in sync without changing engine descriptors, ABI, SDK compatibility, or serialized format versions.
- Verify the consumer layout: archive contents, actual editor/converter entry points and executable bits on Unix, license, source commit, and SDK source hashes. Native outputs live separately from the source export. Stage outside the repository in a fresh directory; use `-AllowDirty` only for local development and never present it as a clean source release.
- Interpret coverage per product. Linux Clang Core compilation and CTest do not certify a console SDK. Unreal source installer checks do not run UnrealBuildTool or the engine; Unity and Godot native builds do not run the engines. An unsigned Apple Silicon `.app` is not signed or notarized. Check the current matrix before claiming support.
- Follow the user's validation authorization. Prefer checks at the failed boundary: use the CI compiler/configuration when fixing portability, and inspect an extracted artifact when fixing packaging. Scheduled or queued jobs are not successful runs.
- Third-party notices are generated, not written by hand: after any NuGet package change run `python Tools/Write-ThirdPartyNotices.py` and commit `THIRD-PARTY-NOTICES.txt` (and the Godot one). A refused license (unknown, GPL/LGPL/AGPL) stops the script; do not add it to `allowed` in `Tools/ThirdParty/manifest.json` without the user's decision.
- The released editor and converter are compiled ahead of time (#333): each with its .NET runtime into one composite ReadyToRun image (`LiberaFx.r2r.dll`, `LiberaFxConverter.r2r.dll`), which about halves the time of a conversion and of the editor's start. `build.yml` sets it; local builds and `dotnet run` stay as they are. The assemblies of one program belong together: never replace a single `.dll` in a package. The compiler is the NuGet package `microsoft.netcore.app.crossgen2.<host>`, in the version the SDK names, as the runtime pack is. Debug symbols of third-party libraries are left out (`Tools/Packaging/PublishedFiles.targets`); our own `.pdb` files stay, because crash reports name lines by them. `Tools/Check-DesktopPackage.py <Editor> <Converter>` checks all of this in every packaging job, and `Tools/Check-Release.py check` for the desktop archives of a release. Each packaging job also starts its editor once on its own system (`Tools/Test-PackagedEditor.py`, #338) and fails when no window with a graph appears; run it on an unpacked package before you release one that CI did not start.
- Keep ordinary CI separate from distribution. The current workflow retains artifacts on manual runs; it does not create GitHub Releases, publish to registries, deploy Pages, or push SDKs elsewhere. Do not add or trigger publication without separate approval.

## Lessons from past releases

- **Push CI must be green before dispatching a release, and after every push.** Check `gh run list --branch main`. CI was once red for about 30 commits unnoticed; another time six failures stacked because the release gate stops at its first failure and the jobs after it are skipped, which hid a Godot link error and a Debug build failure. Reproduce a failing gate step locally from `build.yml` (switches such as `--fireworks-fixtures` take an argument, so a local script that omits it never runs them).
- **Linux-only crashes** with no local Linux: push a temporary branch with an ASan workflow (`on: push` to that branch only), read the report, delete the branch.
- **Unreal binary plugins**: run `Tools/Package-UnrealBinaryReleases.py` with a short `--work-directory` (for example `subst Q: <workspace>\rel<version>\w` and `--work-directory Q:/`): the default temp path goes past Windows' 260-character limit. It takes a compile slot (`compile`, not one of an engine) and needs about 5 minutes for both versions. The game target catches editor-only APIs that the editor build accepts, and Shipping catches test code used outside its guard. The suite `unreal-ship` builds all three targets every day and `unreal-ship-clean` runs this script's build before a release (#315; `liberafx-local-test-suites`).
- **Package from a clean worktree** at the release SHA when the main checkout has work in progress (the script packages its own repository root).
- **Engine SDK zips hold the artifact folder's contents**, with no extra top-level folder, as earlier releases do. Upload to a draft, compare every asset's size and server digest with `SHA256SUMS.txt`, then publish (`Tools/Check-Release.py` packs the zips and compares the draft).
- **Pages has two versions** (#288; details in `liberafx-documentation`). The root is built from the newest published release tag and `/dev/` from `main`. Publishing a release starts the Documentation workflow; because the `github-pages` environment deploys only from `main`, that run just dispatches the workflow on `main`. After publishing, check that the root shows `v<version>` and that `/dev/` still carries its banner. If the root build fails because the tag no longer fits `main`'s scripts, nothing deploys: fix `main` with a compatibility path for that tag, and remove it at the next release.
- **Pages copies the shared images in `docs/images/` by name**: `SHARED_IMAGES` in `Tools/Stage-DocumentationVersion.py`, `Stage-Documentation.py`, and the `paths` filters in `.github/workflows/pages.yml`. Renaming or adding such an image needs those updated. Images under `docs/site/images/<folder>/` are copied by folder.
- Japanese pages linked with English anchors need `<a id="..."></a>`; the Documentation workflow checks rendered anchors.
- Fixture generators refuse an existing folder: give them a new one.

## Prerelease delivery checklist

1. Confirm authorization to publish, the source commit, the previous release and the worktree. Never include unrelated changes. Read the actual commit range and current CI matrix; do not copy feature or platform claims from an earlier release.
2. Run `build.yml` with `workflow_dispatch` on the intended ref. Record the resulting run ID, source SHA, run number and creation time. Derive the version from its JST creation date and run number, and wait for every required job to succeed. A push-triggered run does not retain release artifacts.
3. Download that exact run's artifacts to a fresh directory outside the repository (`gh run download <run>`). When the Unreal zips of step 4 are made, `python Tools/Check-Release.py pack` puts the release's files into one folder and `check` verifies them; `--help` says how, and every problem is listed. It covers what this step names, except running the programs. By hand, verify filenames, editor and converter entry points, license and third-party notices (`THIRD-PARTY-NOTICES.txt` plus the two `*-runtime-THIRD-PARTY-NOTICES.txt` beside `LICENSE` in every desktop archive, `liberafx/THIRD-PARTY-NOTICES.txt` in the Godot folder; see `docs/sdk-distribution.md`), matching version and full source SHA, Unix executable bits inside the desktop archives, SDK manifests and every source hash, install folders, hidden ownership files and native binaries actually included. Run the packaged Windows converter in `batch` mode on the packaged samples and start the packaged editor once: every sample must convert, except those that need a shared name registered in a project (this is how #331 was found). Compare copy-ready files with their source/native counterparts where applicable. Do not confuse an outer Actions artifact ZIP with the inner desktop archive.
4. Before packaging, run the local tests on **every supported engine version** once, not only the everyday ones: Unreal 5.8 and 5.9, Unity 6.3 and 7.0, Godot 4.8 (the only supported Godot since #285): `Select-Tests --all --run --include-engines --all-engine-versions` (see *Engine versions* in `liberafx-local-test-suites`, #246). Everyday runs cover only Unreal 5.9, Unity 6.3 and Godot 4.8. Every suite must pass on every version. Then package the verified engine and Core SDK artifacts without dropping hidden files. When publishing prebuilt Unreal Engine binary plugins (which GitHub Hosted Runners cannot build), run `Tools/Package-UnrealBinaryReleases.py --build-version <version> --output-directory <final-dir> --work-directory <scratch on a non-system drive>` on the release machine at the exact same source commit (`HEAD` matching the run's full source SHA) to generate per-version `LiberaForUnreal-<version>-UE<major>.<minor>-win64.zip` archives (one per entry of `SDK/compatibility.json` `unreal.supportedVersions`, currently UE 5.8 and UE 5.9; the script stops if one of those engines is missing) alongside the CI `LiberaForUnreal-<version>.zip` source archive (do not commit Unreal binaries to Git). `Check-Release.py pack` writes `SHA256SUMS.txt` for the final release assets and `check` verifies the checksums; it also refuses a path or user name of the release machine in any file. Do not publish incomplete or mismatched assets. The Unreal packages copy the plugin's `Content` as committed, so every committed `.uasset` must be saved by the oldest supported Unreal (`Tools/Test-UnrealAssetVersions.py`, #248); otherwise the older version's package ships assets that engine cannot load.
5. Create a **draft prerelease**, not a stable release, with a new `v<version>` tag targeting the run's full source SHA. Upload the final assets and checksum file, and each `Tools/Convert-*.py` that this release's notes tell users to run, then independently verify the draft's prerelease flag, target, asset names, sizes and server-side digests before publishing (`python Tools/Check-Release.py draft`; it only reads). After publication resolve the tag to the same SHA. If a release or tag already exists, stop and inspect it instead of overwriting it.
6. Publish the release-specific bilingual Pages notes below. Commit and push only this task's files; the documentation commit may follow the release source commit. Confirm the Documentation workflow and the actual English and Japanese published pages: the root names the new version and its release-notes page exists. Report any unfinished step explicitly.

Scripts of step 5 for the next release: none. Projects saved with a preview version are not carried over (user, 2026-12-22), so no new conversion script is written (2026.12.579 had `Convert-ProceduralGraphs.py` and `Convert-Constraints.py`; they stay on that release page only).

Notes the next release must carry (#357, one Noise card; remove this list once released):
- **The old noise nodes are gone:** Value Noise, Gradient Noise, Cellular, Cell Edges, Fractal, Ridged and Curl. Noise and Curl Noise take their place. A Texture or Material that has one of them does not compile; the message names the node. Such graphs must be made again: there is no converter.
- A noise now always tiles, so a small Scale repeats. For a coarse noise use Scale 16 behind a Transform UV of 0.1 to 0.2.
- The bundled samples with a noise look a little different.

Notes the next release must carry (#348, tiles and shapes; remove this list once released):
- New image nodes: Tiles (hexagons, bricks, triangles, rhombuses, hexagons on a sphere), Shape (polygon, star) and Polar UV. Their outputs give the line, the distance to the edge, a random value for each tile, its center and a UV inside it. The cellular kinds of Noise have the last three too. Polar UV also measures along the surface of a ball.
- New sample HitShield: a wave runs over a shield of hexagons from the place of a hit. The spikes of HitMarkBasic and HitMarkCritical are one sprite now instead of five or seven.
- Install the new plugin before you play an effect that uses them: an older plugin refuses it.

Notes the next release must carry (#114, #356, pixel programs in the row form; remove this list once released):
- Export every effect with a Procedural Texture or Material again: the plugins refuse the pixel programs of older converters.
- The pictures are the same as before, with two exceptions, because every value of a picture is now limited to ±65,504. Power with a negative exponent stops there near 0 (before: up to about 10^20). A Particle Param that reads a particle's whole number above 65,504 gives 65,504.
- A Normal Map that reads another Normal Map is now right. Before, the inner one was flat.

Notes the next release must carry (#366, the repository by feature; remove this list once released):
- The folders are `Editor/ Converter/ Core/ Plugins/{Unreal,Unity,Godot}/ SDK/ Tools/ Tests/ Samples/ docs/`. Run the editor from source with `dotnet run --project Editor/LiberaFx.csproj -c Release` (was `--project LiberaFx.csproj`).
- In the SDK and source zips the runtime is `Core/Source` and `Core/include` (was `Runtime/...`).
- The C interface is split by feature: `liberafx/LiberaFX.h` still includes everything; the parts are `liberafx/<Feature>.h` and `liberafx/renderer/<Renderer>.h`, and the C++ headers the engine plugins use are in `liberafx/engine/<Feature>/` (they may change between versions). Code that included `LbInterop*.h` includes `liberafx/LiberaFX.h` or the entry it needs.
- Unreal users who linked the plugin from a source checkout run `python Plugins/Unreal/Install-LiberaRuntimeForUnreal.py --project-path <project>.uproject --link` again (was `Runtime/Integrations/Unreal/...`); the old link points at a folder that is gone. The plugin folders inside Unity and Godot projects are unchanged; the files inside them moved to feature folders. In Unity only the files whose `.meta` is in the repository keep their GUID; the component's and the asset's scripts are not among them, so effects have to be placed again (as #290 A2 below asks anyway).
- Unreal, one-sided materials on a Procedural Model (#380): the outside is drawn now, as in Unity and Godot. Before, a material with Two Sided (Procedural Material: Double Sided) off showed the inside of the shape. Materials that show both sides look as before.
- Points a game sends under a shared name (#367): the attributes Normal, Velocity, Rotation (a quaternion) and Radius are now converted from the engine's axes and units, like the position; any other name arrives as sent. If a game already sends one of these names with other content, or converts it by itself, give it another name before exporting again. An effect that reads one of them needs this release's runtime.
- Two material parameters are new (#375): `libera.params/WorldOffset` and `libera.params/WorldDirection`, for Sprite and Model Renderers with an Engine Material. They arrive in the engine's axes, the offset in its units. Every project with material parameters runs `LiberaFxConverter parameters` once more: the Unity sub graph lists LIBERA FX's own names, so `--verify` reports it as old. An effect that uses them needs this version of the plugin.
- Unreal, Engine Meshes and Skeletal Meshes in Point Sets (#192): their triangles are turned when they arrive, so that a Procedural Model that starts from one shows its outside with a one-sided material, as in Unity and Godot. The order of a triangle's corners also decides which random place on the mesh a particle gets: in Unreal, emitters on such a mesh start at other places than before, spread the same way.

Fixes the next release must carry (Finish and Stop, #290 and #369; remove this list once released):
- **A GPU ribbon is as wide as its Size says** (#378, results change): Size 1 is 1 m across, as for sprites and CPU ribbons. It was drawn twice as wide in Unreal, Unity and Godot, with and without a material, so existing GPU ribbons become half as wide. To keep the look of an effect, double the **Width multiplier** of its GPU Ribbon Renderer (or of the Direct Ribbon Renderer that draws GPU particles); the bundled `GpuFireworks` and `GpuGlowTrails` have it doubled.
- **Stop always ends the effect in the call.** While a group that was over still had particles, Stop answered Busy and the effect played on. Unreal: `Stop()` gave a runtime error and nothing stopped, and `Play(true)` kept the old play. Unity: `Stop()` logged a failure (the effect did disappear), and `Play(true)` then started nothing. Godot: only the end by `duration` reported an error. All three: Stop by game tag counted such an effect as stopped while it played on.
- **`Finish(seconds)` keeps its time.** When the time ran out while a group was over but its particles still lived, the effect stayed in an error (Busy) for good. It now ends: such a group leaves without its Destroy (natural), then On Destroy of the effect fires.
- **Stop with a Signal name also stops an effect that has not started or has failed.** It returned an error and stopped nothing. Stop now runs no graph any more: Signals and spawns that were still waiting are dropped.
- C++ hosts only: `GeneratorPool::dropAll` is new. No function of the C interface changed.
- **A World Primitive Field has its own strength in an effect with Spawnable Groups** (#382, results change). It was published once more for each running group instance: twice as strong with one, three times with two, for other effects and the engine's physics too, and a Burst blew again when a group started. An effect that was tuned with the extra strength needs a higher Strength. An Effect node beside such a Field now ends when its effect is over. The fix is in Core, so it needs no new export; no bundled effect changes.
- **A tagged Point Set is found by other effects without any other link to the World Field** (#383). An effect whose only link was the tag of a Point Set Output published nothing.
- **An Effect node ends exactly when the same effect ends alone** (#369 R4; results change, export again to get the GPU part). Its Destroy (natural) can fire at another time than before: earlier when only groups were left that start nothing more (they now hear Owner Destroy), later when its GPU particles still showed. A fluid or other GPU work without a known end inside an Effect node now plays on; before, it was gone after the first step. While the node ends, its values go on instead of freezing, and it takes no more Signals.
- **On Destroy works inside a Spawnable Group, and an effect that uses it can be placed with an Effect node.** It fires once for each instance that ends by itself, just before the group's Destroy (natural).
- **A Signal that enters a Spawnable Group or Effect node goes on inside it.** From the game or the effect's graph it did not reach the groups inside, a group it spawned there belonged to the effect (and outlived its real owner), and a Signal input of a CPU particle inside stopped the effect with an error (NotReady).
- **The value of a game's Signal reaches running groups in the same call.** A live group input wired to the value of an Input Signal had the value of an earlier step while the group's graph ran the Signal; now it has the one that was fired, also through groups inside groups.
- **Game I/O nodes and Current Camera work inside Spawnable Groups and Graph Groups, and so in effects that an Effect node plays** (they were refused). Inputs reach every running instance. An Output Signal gives one event per instance with the value of that instance, also when the rest of the effect sends under the same name. An Output Property gives the value of the youngest running instance; the rest of the effect cannot write it as well.
- **An effect whose groups hand a value on at their Destroy (`Fireworks`) can be placed with an Effect node.** It was refused with an internal error (a missing key `o_…`).
- **An effect with a Topology or Attribute graph, a Constraint Solver or Owner Discontinuity can be placed with an Effect node** (#377; they were refused). Names belong to each effect, so two effects may both have a Point Set `Glow`. Such an effect cannot be made unique.
- **An effect with a Field graph can be placed with an Effect node** (#377; it was refused). It plays as when the game plays it alone: it has Field names of its own, its Fields stand where it was placed at its start, and their time counts from there. An effect with a Field inside a particle system can now be placed more than once. This holds for GPU particles and fluids that a Field reads too. Older builds refuse a package with such an effect. **Own engines:** call `libera_spawnable_host_set_field_source_scope` once after registering a GPU Field source, and take `libera_spawnable_host_field_origin` off the Draw Matrix of a Particle Field's gather pass; without them such a source counts for the outer effect.
- **For Fields a placed effect is an effect of its own** (#377; results change, export again). With **Exclude this effect** on, a Field of the outer effect now collects the tagged particles of effects placed in it; before they counted as its own and were left out. To leave them out, use another tag or **Match**. Tags on the World Field layer of a placed effect now count; they were lost without a message.
- **A placed effect looks the same as when it is played alone at that place** (#396; results change, export again). Particles whose birth position does not read the Matrix (a formula, a shape, a Constraint Shape) stayed at the origin of the effect around the Effect node; now they are where the node is, moved to its place at the start. Effects whose birth position did not read the Matrix move, so a value that was added by hand to make up for it has to go. World Positions of Output Properties and Signals still are places in the world. An effect that reads External Points or Shared Points has no place of its own: its points stay where the game has them. Code that reads the CPU particles of a placed effect (`CpuParticleAt`, `ReadCpuParticleAt` with a container) gets positions from the effect's own place; its Draw Matrix puts them where they are drawn.
- **A placed effect with Fields looks different, because its wind now works** (#396). Its particles were far from its own Fields when the node stood away from the origin, so a wind, a vortex or a blast did not reach them (`FieldExplosion` for example spread about half as far).
- **A tag on a Point Set no longer moves the effect** (#414, fault, also in earlier releases; export again). In an effect without Owner Matrix, a tag on a Point Set moved everything whose matrix is not wired from the world origin to the owner. Now it stays at the world origin, with and without a tag. An effect that should go with its owner needs Owner Matrix wired into its Emitter Matrix or Draw Matrix, as before.
- **Ribbons of a particle topology in a Spawnable Group are where their particles are** (#415, fault, also in earlier releases; export again). In an effect that uses Owner Matrix, a Direct Draw in a group whose Draw Matrix is not wired drew them off by the place where the owner was at the start.
- **Lingering wind works everywhere in a level** (#406, fault, also in earlier releases). When winds with the same tags lingered more than about 60 m apart, some of them did not blow, and with two apart in a diagonal neither did: an explosion in the level lost its wind because of another one far away. Every effect now feels the lingering wind around itself. The fix is in Core, so it needs no new export.
- **A Field that is too large for its Linger says so.** It never left wind behind, without a word. Now the card and the Problems list name the size and what to do, and the engine's log says it once when Growth or the scale of the owner makes the Field too large while it plays. A Field that reaches at most 15 m to every side always lingers; the limit itself is as before.
- **`DirectSharedChains` draws its chains at their lamps** (#396, fault of the sample, also in earlier releases). Its Direct Draw had Owner Matrix on its Draw Matrix, although shared points are in the world already: the chains went away from the lamps with the effect's owner. Projects made from the sample: take that wire out and export again.
- **The Problems list names a CPU Particle whose Emitter Matrix no stage reads** (#396). Such particles stay at the effect's origin and do not move, turn or scale with the owner. Nothing plays differently. The samples `CpuDroneShowBreak`, `GpuRibbonDust` and `GpuStandardModules` had it and now go with their owner; alone at the origin they look as before.
- **Nested groups where only the inner one reads the owner no longer stop the build** (fault, also in earlier releases). An Owner Matrix, or a placement left unconnected in an effect that reads the owner, only in the inner of two nested groups gave "Sequence contains more than one matching element". The same goes for an Effect node inside a placed effect.
- **A burst that takes its count from Point Set Count works inside a Spawnable Group** (fault, also in earlier releases). The burst at the start of a group's instance saw a count of 0 and made no particles. This changes effects without an Effect node too: a group that was empty at its start now has its burst. The fix is in Core, so it needs no new export.
- **A Signal from inside a group no longer stops the whole effect** (fault, also in earlier releases). When a Spawnable Group was over but waited for a group inside it, a Signal from that inner group (Owner Destroy, for example) made the effect stand still for good. So did a Delay, an Owner Destroy or an inner group's Signal that goes into the particles of the same group. The owner now acts on such a Signal, and its Destroy waits for what it starts.
- **An effect that has only Signals and values ends after its first step when End automatically when idle is on** (result changes). Played alone it stayed until the game stopped it; in an Effect node it already ended. An effect that only computes values for a game needs the switch off, or a Life Time of its own. The Problems list now says when an effect with the switch on may end before the game's Signal comes, only has values, or waits for a group that never ends.
- **An effect whose root starts particles after a Delay now ends by itself** (#393, results change, export again): On Start, a Delay and one burst, CPU or GPU, end with the last particle when End automatically when idle is on. Before, the effect never ended. A loop, a Rate or a game's Signal still keeps it. Of the samples only `CpuPointSetMorph` changes: it ends at 6.02 s, as `GpuPointSetMorph` does.
- **An effect can have a Life Time of its own** (new): one Life Time node directly at the effect root. When it is over the effect ends as with Finish without a time, whichever way End automatically when idle stands, alone and in an Effect node alike. Packages of effects without it are unchanged; older builds refuse a package that has it.
- **An effect no longer stops for good at the limit of running instances** (#376; fault, also in earlier releases). One Spawn more than a Spawnable Group may run at once, or than its memory holds, and the whole effect stood still. The Spawn is now left out and counted (`groupInstanceRejects`, `groupMemoryRejects`), and everything else plays on. The same happened when more than about 64 instances ended in one frame, when more than 128 Signals waited at a Delay, or when more than 128 starts were due at once: these now all happen. So did one long frame (a hitch, a skip in time) in which more than 128 different times were due: Signals behind a Delay, delayed starts, ends of groups without particles. A frame now stops at up to 1024 of them (fewer with many running instances, at least 128 as before); what is due after that comes at its end.
- **A Spawnable Group may run 4096 instances at once, not 32** (#376; results change for an effect that reached the old limit: what was left out now runs). Memory is taken as instances start, so a small effect needs less than before, and thousands of instances no longer cost more each than a few. A platform profile can set a lower limit.
- For code that calls the C interface: `LIBERA_QUEUE_REJECTED` from an advance now means that nothing was done yet and events wait to be read (once: after the game has read, the next one goes on); sending a Signal or Finish no longer returns it because the event queue is full. `libera_spawnable_host_create` takes 0 as "the default" for the instances and the memory of a group. New: `libera_spawnable_host_instance_limit_report`, `libera_spawnable_host_copy_group_name`.
- **An effect can play on a range of an animation or cutscene** (#370, new): in Godot an AnimationPlayer keys `active` of LiberaFxEffect; in Unity a Libera Effect Track plays it in a Timeline (needs `com.unity.timeline`); in Unreal the notifies Libera Effect and Libera Effect (Timed) play it on an animation or a Montage; and in Sequencer a Libera Effect track does. At the end the effect finishes, and a function of the project hears why the range ended. Guide: "Effects in animations and cutscenes".
- **A package carries the names of its Spawnable Groups and Effect nodes**, for messages (7 to 29 bytes in the past assets that have groups). Every package with a group changes once; older builds refuse it.
- **One warning names the Spawnable Group at its limit, the limit and the setting behind it** (#376), in Unreal, Unity, Godot and the editor's live preview. Godot's player has the two settings too: `max_active_per_template` and `memory_budget_bytes_per_template`. Their default is 0 in all three engines: the runtime's own limit.
- Unity: the two limits have new saved names. A value entered in an older scene or prefab is not carried over and must be entered again. Prepared hosts in Unity and Godot now use these limits (they always had the defaults).
- **A formula in a node pack is a node of every graph without a node definition file** (#411, new): `"cpu": "graph"` is enough. Files that somebody wrote stay in use. The sample `NodePack.Studio` has no definition file any more; its node Pulse has a new id, so effects made with an older copy of the sample need that copy's `Pulse.json` and pack file.

Interfaces that are gone in the next release (#371, #372; remove this list once released):
- C++ hosts: `InstanceSession` (`liberafx/engine/Host/LbInstanceSession.h`) with its session effects. Drive a `SpawnableHost` on the owner thread, or use `host::LiveGameSession` (`liberafx/engine/Live/LbLiveGame.h`), which now also declares `SessionId`, `InstanceId`, `RequestId` and `ReplacementPolicy`.
- The CPU topology journal, snapshot and coordinators: `liberafx/Topology.h` with `libera_spawnable_host_create_with_cpu_topology`, `libera_spawnable_host_pool_create_with_cpu_topology` and `libera_spawnable_host_cpu_topology_*`; in C++ `cpuTopologySnapshot`, `*CpuTopologyJournal`, `*CpuTopologyCoordinator`, `cpuTopologyStreams` and the lifecycle journal of `CpuParticleWorld`; in Unity `CpuTopologySnapshot`, `CpuTopologyJournalOptions` and the journal calls of `NativeSpawnableHostBase`. No engine drew from them. Read live particles with `Particles.h` (`libera_spawnable_host_scoped_cpu_particle_read`), and draw ribbons from an effect's Topology graph with `renderer/Ribbon.h`.
- `LiberaSpawnableHostOptions` is 64 bytes: its five `cpuTopology*` fields are gone, and `structSize` must be `sizeof` of the struct. `libera_spawnable_host_pool_create_ex` no longer takes the `journal` argument. Rebuild every program that links `liberafx_native`.
- C++: the builders and queries of `liberafx/engine/Topology/LbTopology.h` (`findNode`, `buildSequential`, `buildExplicit`, `rebindSurvivors`, `buildSpatial`, `neighbors`, `groupMembers`, `euclidean`, `distances`, `influence`, `blend`, `aggregateNeighbors`, `propagateNeighbors`). Use the layers of an effect's Topology graph (Chain, Spatial, Shortest Path, Propagation). `validate`, `validateNodes`, `compare`, `buildPaths`, `buildRibbon` and `updateSequential` stay.

Changes to the C interface for games in the next release (#290 A1; remove this list once released):
- `libera_effect_world_advance` takes a fourth argument, the world's own delta in seconds (C++ `EffectWorld::advance` too). Lingering World Fields age by it. Pass your frame delta.
- `LiberaEffectFrame.reserved` is now `flags` and must be 0 for an ordinary frame. `LIBERA_FRAME_ALL_STEPS` runs all the time given, `LIBERA_FRAME_HOLD` runs none and keeps the effect's Fields in the world. New: `libera_spawnable_host_advance_by`.
- `LiberaInstanceOptions` is 48 bytes, with seed, time scale, budget priority, start hidden and start frozen. The first size (24) still works.
- New: `libera_spawnable_host_get_game_property`, `libera_spawnable_host_clear_game_property`, and the bits stopped, ending and finished of `libera_spawnable_host_game_state`. A World Position set before the first advance is right whatever the order with the origin.
- Stop, Stop with a Signal and Finish on an effect that is already over return `LIBERA_OK` (they returned an error).
- **At a time scale other than 0 and 1, effect time no longer depends on the frame rate.** Each frame was rounded by itself; results can differ from before by a rounding.

Global Game I/O and the position of Output Signals in the next release (#290 G2; remove this list once released):
- New header `GlobalGameIo.h`: one store per running game (`libera_global_io_*`, `libera_effect_world_set_global_io`, `libera_spawnable_host_set_global_io`). In the engines: `ULiberaGlobals`, `LiberaFxGlobals` (Unity, Godot), with the files of the `globals` command; the game needs the list `project.lfxsettings` (`docs/site/game-io.md`, "Use globals in the game").
- `LiberaGameIoEvent` is 192 bytes: `position[3]` says where an Output Signal was sent, and `properties` leads to the Output Properties of that moment (`libera_spawnable_host_game_io_event_property`, for a global Signal `libera_global_io_signal_property`). Rebuild every program that receives Game I/O events. Unreal `FLiberaGameIoEvent.Position`, Unity `LiberaFxGameIoEvent.Position`, Godot `position`, all in the engine's world coordinates.
- **Export again** effects with an Output Signal in a Spawnable Group whose Instance Matrix is wired: only then the event has the place of the instance (before: the place of the effect).
- An effect whose own event queue filled in the middle of a Signal stayed Busy for good; it now goes on when the queue is read.

New names for controlling an effect in the next release (#290 A2; remove this list once released). The full table, before and after for each engine, is `docs/design/game-api.md` §3; the release's page carries it:
- **`Play()` on an effect that is playing does nothing now. It used to start it again; `Restart()` does that.**
- **Projects made with a preview version are not carried over. Effects placed with it have to be placed again, and scripts and Blueprints that control them have to use the new names.** No old name works any more.
- One object per engine with everything on it: Unreal `ULiberaEffectComponent` (`ULiberaSpawnableComponent` is not in Blueprint any more), Unity `LiberaFxEffect` with `LiberaFxEffectAsset` (were `LiberaFxSpawnableComponent`, `LiberaFxSpawnableAsset`), Godot the node `LiberaFxEffect` (was `LiberaEffectPlayer` and a script of that name).
- One state, the same six in all engines: Idle, Loading, Playing, Ending, Finished, Failed. *Is playing* is true while paused.
- `ForceTerminate` is `Stop`, and Stop can name a Signal for one effect.
- A Signal that the effect sends in answer to `SendSignal`, `Finish` or an End request arrives with the next completed advance, not inside the call: up to one frame later in Unreal and Unity, as in Godot before.
- An effect whose Point Set library is not bound yet waits (Loading) and starts once it is bound; `LastError` and one warning name the library.
- `FireGameSignal…` is `SendSignal…` and `SetGame…Property` is `SetProperty…` (Godot `send_signal`, `set_property`). New: reading and clearing a property by name.
- The Game I/O event is two: a Signal from the effect (`OnSignal`, `SignalReceived`, `signal_received`) and a changed Output Property (`OnPropertyChanged`, `PropertyChanged`, `property_changed`). Their event object has `Name` (was `PortName`); in Unity its type is `LiberaFxGameIoEvent`, and in Godot it is an object of that name, not a Dictionary: a handler with a typed parameter changes the type, and Dictionary methods such as `event.get("name", …)` with a default or `event.has("name")` go.
- Unreal `PlayRate` and Unity `playRate` are the time scale (`TimeScale`, `timeScale`). Unreal `EvaluateAtTime` and the getters by node id are gone. Godot's `duration` is gone: use Life Time in the effect, or `finish(seconds)`.
- Godot: the node is a Node3D, so hiding it or a parent hides the effect.
- **The view name `Menu` has no meaning of its own any more, and Menu Camera is gone** (#125; Unreal and Unity `MenuCamera`, Godot `menu_camera_path`). An effect that names `Menu` still works: give the camera with `SetCameraView("Menu", camera)` (Godot `set_camera_view`) or tag it (Unreal **Libera Render Views**, Unity `LiberaFxRenderViews`, Godot group `libera_view_Menu`). What was set in the old field is not read. The editor offers the view names that the project already uses.

The effect's textures as assets, in the next release (#357; remove this list once released):
- EN: **Importing an effect now also makes its Procedural Textures as assets beside it.** Unity imports every `.lfxp` again after the update, so existing projects get these files then. Unreal and Godot make them at the effect's next import. What you edit, move or delete stays as you left it. A project setting keeps the textures inside the effect. ([The effect's textures as assets](../engine-integration.md#texture-assets))
- JA: **エフェクトをインポートすると、Procedural Texture も隣にアセットとして作られるようになりました。** Unity は更新のあとですべての `.lfxp` をインポートし直すので、今あるプロジェクトにもそのときファイルができます。Unreal と Godot では、エフェクトを次にインポートしたときに作られます。編集、移動、削除したものは、そのままになります。プロジェクトの設定で、テクスチャーをエフェクトの中に残すこともできます。（[エフェクトのテクスチャーをアセットにする](../engine-integration.md#texture-assets)）

### GitHub prerelease body template

Replace every placeholder with evidence for **this** release; omit inapplicable bullets and never present the template itself as verification. Keep both languages aligned. Link each claimed engine observation to its actual environment and distinguish a build, package inspection and real rendering. Do not carry past observations forward as if they were rerun.

```markdown
## LIBERA FX <version> Preview

<One or two sentences describing this release and the requirement to update the editor, converter and matching SDKs together.>

### Highlights

- **<User-facing feature>:** <what authors can do and any important limits>.
- **<Additional change>:** <what changed since the preceding release>.

### Installation and compatibility

- <Identify the editor downloads and the actual copy-ready SDKs, platforms, source-only packages and required engine rebuilds.>
- <Explain backup, migration and matching-version requirements; mention unsigned macOS and format compatibility where applicable.>

### Validation

[Packaging run <run-id>](<run-url>) passed <specific successful jobs> for source revision `<full-sha>`.
<State exactly what was inspected in the downloaded assets. List engine, OS, graphics backend and host version only for observations actually performed; explicitly name unverified rendering and platform boundaries.>

### Documentation

- [Release notes](<version-specific-English-Pages-URL>) / [リリースノート](<version-specific-Japanese-Pages-URL>)
- <Relevant user guides, if useful>

### 日本語の概要

<English summaryと同じ更新内容、導入・互換性、実際に確認した範囲と未確認事項を日本語で記載。>

Source: `<full-sha>` · [Packaging run](<run-url>)
```

Renamed commands and options that the notes must mention are collected in `docs/design/python-scripts.md`, "Changed names and options" (#315). Name those that users meet, then remove them there.

### Versioned Pages template

Create separate English and Japanese pages, translating the same verified facts and retaining the appropriate language and links. Adapt the following structure for each language; placeholders are not factual claims.

```markdown
---
title: <version> Preview release notes
release_version: "<version>"
---

# <version> Preview

Released <actual-publication-date>. [Download this version](https://github.com/Libra-Works/LibraFX/releases/tag/v<version>) · [All release notes](../release-notes.md)

## What changed

- <Author-facing changes and links to the relevant guides>

## Upgrade together

- <Backups, matching editor/converter/SDK versions, migration and engine-specific installation>

## Verified for this release

- <Exact CI, asset-inspection and actual engine observations, with unverified boundaries>

Source: [<short-sha>](https://github.com/Libra-Works/LibraFX/commit/<full-sha>) · [Packaging run](<run-url>)
```

## Finish every release with versioned Pages notes

- Creating a release or prerelease also requires its dedicated English and Japanese Pages notes. Use the published tag, version, date, source revision and verified changes; do not infer released behavior from newer `main` sources. Follow the repository's existing release-body format.
- Create `docs/site/releases/<version>.md` and `docs/site/ja/releases/<version>.md`, with `release_version: "<version>"` frontmatter. Include the exact release download link, changes, matching editor/SDK and migration requirements, and actual verification boundaries. Link back to the release index. Use the `liberafx-documentation` skill for this part.
- The documentation top page's download link (EN/JA, first line under the title) names the first entry of `docs/site/releases/versions.json`: `Tools/Stage-ReleaseNotes.py` writes `_data/latest_release.json` and checks the rendered link. GitHub's `releases/latest` skips pre-releases, so the link names the tag.
- Add the version once, newest first, to `docs/site/releases/versions.json` and both `release-notes.md` indexes. Keep past version pages; do not revive a generic “this update” page or overwrite old notes for a new release. Label corrections to a previous version explicitly.
- Run `python Tools/Test-DocumentationLinks.py` and `Tools/Stage-ReleaseNotes.py <fresh-stage>`. Commit/push the documentation and verify the Documentation workflow's rendering, language links and Pages deployment. A published GitHub Release alone does not finish the delivery; report its version-specific Pages URL too, or explicitly report publication as pending if blocked.
- Respect the session's existing release and Pages authorization; do not ask again when it already covers these actions. Without publication authorization, prepare the notes and state the remaining deployment step.
