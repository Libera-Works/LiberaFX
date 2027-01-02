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
- Do not ship `dxcompiler.dll` (DXC): the user decided on 2026-12-24 (#327) that the editor gets it from its publisher after a click, because the publisher's package also holds `LICENSE-MS.txt` without saying what it covers. `Tools/Check-DesktopPackage.py` refuses a package that has it. The test project takes it as a NuGet package for its own tests only. Address, sizes and hashes are in `Converter/Gpu/ShaderCheckCompiler.cs`; for a new version change them together with that test package, and try the real download once by hand.
- The released editor and converter are compiled ahead of time (#333): each with its .NET runtime into one composite ReadyToRun image (`LiberaFx.r2r.dll`, `LiberaFxConverter.r2r.dll`), which about halves the time of a conversion and of the editor's start. `build.yml` sets it; local builds and `dotnet run` stay as they are. The assemblies of one program belong together: never replace a single `.dll` in a package. The compiler is the NuGet package `microsoft.netcore.app.crossgen2.<host>`, in the version the SDK names, as the runtime pack is. Debug symbols of third-party libraries are left out (`Tools/Packaging/PublishedFiles.targets`); our own `.pdb` files stay, because crash reports name lines by them. `Tools/Check-DesktopPackage.py <Editor> <Converter>` checks all of this in every packaging job, and `Tools/Check-Release.py check` for the desktop archives of a release. Each packaging job also starts its editor once on its own system (`Tools/Test-PackagedEditor.py`, #338) and fails when no window with a graph appears; run it on an unpacked package before you release one that CI did not start.
- Keep ordinary CI separate from distribution. The current workflow retains artifacts on manual runs; it does not create GitHub Releases, publish to registries, deploy Pages, or push SDKs elsewhere. Do not add or trigger publication without separate approval.

## Lessons from past releases

- **Push CI must be green before dispatching a release, and after every push.** Check `gh run list --branch main`. CI was once red for about 30 commits unnoticed; another time six failures stacked because the job that the packages wait for stops at its first failure and the jobs after it are skipped, which hid a Godot link error and a Debug build failure. Reproduce a failing gate step locally from `build.yml` (switches such as `--fireworks-fixtures` take an argument, so a local script that omits it never runs them).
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
2. Run `build.yml` with `workflow_dispatch` on the intended ref. Record the resulting run ID, source SHA, run number and creation time. Derive the version from its JST creation date and run number, and wait for every required job to succeed. Only such a run has the job `memory-check` (the fixture tests under AddressSanitizer, 30 to 45 minutes; user, 2027-01-02): start one some days before a release too, as no push hears those faults. The Mac jobs and all packages stay in every push. A push-triggered run does not retain release artifacts.
3. Download that exact run's artifacts to a fresh directory outside the repository (`gh run download <run>`). When the Unreal zips of step 4 are made, `python Tools/Check-Release.py pack` puts the release's files into one folder and `check` verifies them; `--help` says how, and every problem is listed. It covers what this step names, except running the programs. By hand, verify filenames, editor and converter entry points, license and third-party notices (`THIRD-PARTY-NOTICES.txt` plus the two `*-runtime-THIRD-PARTY-NOTICES.txt` beside `LICENSE` in every desktop archive, `liberafx/THIRD-PARTY-NOTICES.txt` in the Godot folder; see `docs/sdk-distribution.md`), matching version and full source SHA, Unix executable bits inside the desktop archives, SDK manifests and every source hash, install folders, hidden ownership files and native binaries actually included. Run the packaged Windows converter in `batch` mode on the packaged samples and start the packaged editor once: every sample must convert, except those that need a shared name registered in a project (this is how #331 was found). Compare copy-ready files with their source/native counterparts where applicable. Do not confuse an outer Actions artifact ZIP with the inner desktop archive.
4. Before packaging, run the local tests on **every supported engine version** once, not only the everyday ones: Unreal 5.8 and 5.9, Unity 6.3 and 7.0, Godot 4.8 (the only supported Godot since #285): `Select-Tests --all --run --include-engines --all-engine-versions` (see *Engine versions* in `liberafx-local-test-suites`, #246). Everyday runs cover only Unreal 5.9, Unity 6.3 and Godot 4.8. Every suite must pass on every version. Then package the verified engine and Core SDK artifacts without dropping hidden files. When publishing prebuilt Unreal Engine binary plugins (which GitHub Hosted Runners cannot build), run `Tools/Package-UnrealBinaryReleases.py --build-version <version> --output-directory <final-dir> --work-directory <scratch on a non-system drive>` on the release machine at the exact same source commit (`HEAD` matching the run's full source SHA) to generate per-version `LiberaForUnreal-<version>-UE<major>.<minor>-win64.zip` archives (one per entry of `SDK/compatibility.json` `unreal.supportedVersions`, currently UE 5.8 and UE 5.9; the script stops if one of those engines is missing) alongside the CI `LiberaForUnreal-<version>.zip` source archive (do not commit Unreal binaries to Git). `Check-Release.py pack` writes `SHA256SUMS.txt` for the final release assets and `check` verifies the checksums; it also refuses a path or user name of the release machine in any file. Do not publish incomplete or mismatched assets. The Unreal packages copy the plugin's `Content` as committed, so every committed `.uasset` must be saved by the oldest supported Unreal (`Tools/Test-UnrealAssetVersions.py`, #248); otherwise the older version's package ships assets that engine cannot load.
   Then package and start finished Unreal games with the new prebuilt plugin: `python Tools/Check-UnrealPackagedGame.py --plugin <prebuilt plugin> --converter <LiberaFxConverter> --work <short folder>`, and once more with `--code`. It makes a project with Blueprints only (#522) and one with a C++ module, packages them as Development and Shipping (the C++ one as Shipping only), and fails when an effect does not move, when Development and Shipping differ much, when a file that the plugin reads is not in the package, or when the limits of the project's `.lfxprofile` do not reach the game (#537). A Shipping game writes no log, so look at the pictures in `--work` as well. Use the same `--work` each time: Windows asks once for each new path whether the Development game may use the network (Unreal's trace port); refuse, the check needs none. The suite `unreal-ship` only compiles these targets. `python Tools/Check-UnrealPackagedSlots.py --work <another short folder>` packages a very small Shipping game of the checkout and fails when the slots of an imported `project.lfxsettings` are not in memory before its first level (#589); it opens no window and no port.
   Build a finished game of Unity and of Godot from the release's own folders too: `Tools/Test-UnityFinishedGame.py` (Mono, and IL2CPP with code stripping High; `urpalone` is a URP game with effects and nothing else of ours, so it shows whether what registers itself by loading is in the game, #606; `shaders` is no game but a project with URP and HDRP in which every part of every shader must compile; `shaders-hdrp` plays the effects there with HDRP: nothing seen, one sentence) and `Tools/Test-GodotFinishedGame.py` (release export; needs the export templates of that Godot). Both take `--plugin <folder of the release>` and `--converter <converter of the release>`, start the game, take a picture of each effect and compare it with the editor's. Look at the sheet of pictures that they name. With `--runtime-only` each script takes the editor, development and test parts out of the project's plugin before the game is built (`leaveOut` in `Tools/plugin-parts/<engine>.json`): run it once for each engine too, it shows what the runtime took from the editor (`docs/design/foundation-2.md` 2.6). The Unity script gives each game its own `TMP`: Unity 6.3 crashes at quit on Direct3D 12 when a shader in its pipeline cache (`%TEMP%/<company>/<product>/dx12_pso_cache_lib.bin`) is used with other render states only, also without LIBERA FX (docs/site/troubleshooting.md). When you start such a game by hand and it ends with `0xC0000005` in D3D12Core, delete that file first.
   Connect the real editor and Unreal once (#574): no automatic test has both. Start the editor as an isolated instance (`LIBERAFX_MCP_DEBUG=1`, `LIBERAFX_DEBUG_ISOLATED_INSTANCE=1`, a new `LIBERAFX_DATA_ROOT`) and tell the user before, because its windows appear on the desktop; Unreal runs with `-RenderOffscreen`. While an effect plays: (a) Unreal finds the editor and connects; (b) a changed parameter shows in Unreal's picture; (c) **Unreal stands still for 3 seconds and the connection is still there 10 seconds later** (2026-12-28: the socket was closed 5 s after each stall, and no test saw it); (d) the editor closes: five attempts, then the end; (e) it opens again and the button connects.
5. Create a **draft prerelease**, not a stable release, with a new `v<version>` tag targeting the run's full source SHA. Upload the final assets and checksum file, and each `Tools/Convert-*.py` that this release's notes tell users to run, then independently verify the draft's prerelease flag, target, asset names, sizes and server-side digests before publishing (`python Tools/Check-Release.py draft`; it only reads). After publication resolve the tag to the same SHA. If a release or tag already exists, stop and inspect it instead of overwriting it.
6. Publish the release-specific bilingual Pages notes below. Commit and push only this task's files; the documentation commit may follow the release source commit. Confirm the Documentation workflow and the actual English and Japanese published pages: the root names the new version and its release-notes page exists. Report any unfinished step explicitly.

Scripts of step 5 for the next release: none. Projects saved with a preview version are not carried over (user, 2026-12-22), so no new conversion script is written (2026.12.579 had `Convert-ProceduralGraphs.py` and `Convert-Constraints.py`; they stay on that release page only).

Notes the next release must carry (#562, one Particle card, and #581; remove this list once released):
- **CPU Particle and GPU Particle are one card, Particle** (#562), with *Runs on* for the CPU or the GPU. Older files change when they are opened.
- **A particle has one random value for its renderers** (#562): Render Particle *Seed* and *Random* in a material are the same number on the CPU and on the GPU. A CPU particle that used them gets other values than before, so its colours or sizes are spread differently.
- **Ages, step length, random numbers, noises and the Particle ID work in every Render Graph** (#562), on the CPU and on the GPU. Before, *Effect Age*, *Instance Age (Real)* and *Delta Time* in the Render Graph of a CPU particle stopped the draw, *Instance Normalized Age* did not compile, and a sprite that faces the camera refused random numbers. In Unreal, *Time* in the Render Graph of a GPU particle was the time of the world; it is now the time of its effect or Spawnable instance, as everywhere else.
- **Ribbons** (#562): *Width* and *Tint* of a Direct Ribbon Renderer take wires for GPU particles too, and *Exposure compensation* works on CPU ribbons without a material.
- **Emit from Shape** (#562): CPU and GPU particles of one effect can both start inside of the same shape (a cone, a mesh); the export refused it.
- **Read Particle By ID and Current Phase** (#562) work in the Spawn and Update of GPU particles too.
- **A ribbon without a material draws with a plain Procedural Material** (#647), for CPU effects and Direct Draw in every engine. It looks as before; with an Exposure Compensation above 0 its color was applied twice, and now once. In Unreal a material bound to `builtin:ribbon` is no longer used: give the ribbon an Engine Material. A Fluid 2D no longer shows its picture on the Ribbon card itself: connect a Procedural Material that reads it, at `1 - V` on a ribbon that runs to the right.
- **A mirrored model shows its outside in Unreal** (#625): Direct Draw, CPU and GPU particles. Before, a model with a negative scale was drawn inside out.
- **Moving opaque and masked model particles leave no trail with temporal anti-aliasing in Unreal and Unity** (#573). Motion blur sees their movement too. In Godot they no longer get a false movement with TAA after a particle died, and small GPU effects are drawn with TAA.
- **A wrong number never stops an effect** (#581). A division by 0, the root of a number below 0, a result that is too large, a Lifetime below 0 or 5.5 births stopped a CPU effect with an error. Now it goes on with 0 or the nearest value, the same on CPU and GPU, and the editor's status bar and the game's log name the node once. An effect that used to end by such an error goes on.
- **A soft library that is bound but missing from the build no longer stops the effect** (#581, Unreal and Unity). It plays without those points, and one warning names the library. A slot without a library still waits.
- **A GPU particle whose stored value is not finite gets 0 there** (#581), as a CPU particle does. Before, the particle ended.
- **InverseLerp between two numbers that lie further apart than the largest float gives 0 on the CPU** (#395, #581), as on the GPU.
- **Collisions with the scene depth work under orthographic cameras** (#627), for CPU and GPU particles in Unreal, Unity and Godot. Before, particles met the ground of another place in the picture. In a custom engine, negate `p00` and `p11` of `LiberaSceneDepthImage` for such a camera; nothing else of the C ABI has changed.
- A project with a line that cannot be read opens again: the line is a closed card, as it was meant (broken since batch 17).
- **An Enum Select reads the output that its wire comes from** (#648). An Enum Select whose case or default is wired from an output other than the first one of a node, such as Y of Break Vector 3, now gives that output. Before, it gave the first output (X). Export such effects again.
- **The file of a project's own node is read strictly** (#648): a word in it that LIBERA FX does not know, or a value that cannot be, is an error that names the file and the nearest word. Before, it was ignored without a message. Such a file can now also say what the node is for the rest of the program: `births`, `passes` and `space`. The hints of the editor and the end of an effect then count with it.
- **Tethers** (#174): a Constraint Solver or Constrain Points has *Tether links* and *Tether Length*, the largest distance that two points may have. A rope or a cloth no longer sags longer and longer under its weight; points may still come nearer.
- **Custom Topology reads the Age, the Life and the Normalized Age of a point** (#98), for CPU and GPU particles, so a line can get thinner where its particles are old.
- **Random nodes in a Custom Topology of CPU particles give each point its own value** (#416). Before, every point got the same one.
- **The World Field node has a Position** (#520): it reads the Field at another place than that of the particle. Not connected, it is the particle as before.
- **A World Field with Forget 0 keeps the particles that stay inside** (#654). Before, it forgot all of them in every frame.
- **New steps of a Procedural Model** (#192): the shape *Rounded Box*, *Part* (the steps after it change only the chosen triangles) and *Keep Part* (the others go).
- **A Sweep along several curves takes its radius, twist, start and end from the attributes of each curve** (#657), so the branches of one model differ.
- **Letters of a Text** (#540): pairs such as AV stand closer, letters of joined scripts such as Arabic join and run from right to left, and *Vertical* writes lines that go down. A new text has *Pairs* on. A saved text keeps its places.
- **The curve editor says that a Curve reads 0 to 1** (#531), and can bring the wire into that range.
- **An effect plays without a Procedural Texture that the renderer cannot make** (#645): Unreal below Shader Model 5, Godot's Compatibility and Unity without compute shaders. Its material reads transparent black, and the log names the card once. Before, the whole effect was refused.
- **A renderer card of a project is drawn in Unreal too** (#302), not only in Unity and Godot.
- **The third Field and more that are dropped on a Composite Field join it in one step** (#346).
- **A reroute dot pulls a wire for its input to the left, and a Graph Group takes its wires with it** (#358).
- **Two templates make a figure of dots or of lines from one text** (#530): *File > New from template > Figure from a formula*.
- **A game reads an effect when its asset is loaded, on a thread of its own** (#589), in every engine, so the first start waits for less.
- **Unity makes fewer objects while effects come and go** (#388): a start and a stop of an effect that played before make 3 instead of 22.
- **Godot builds no model of a CPU particle that nobody sees** (#605), and runs the Render Graph of a draw that two cameras see twice, not three times (#303).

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

Released <actual-publication-date>. [Download this version](https://github.com/Libera-Works/LiberaFX/releases/tag/v<version>) · [All release notes](../release-notes.md)

## What changed

- <Author-facing changes and links to the relevant guides>

## Upgrade together

- <Backups, matching editor/converter/SDK versions, migration and engine-specific installation>

## Verified for this release

- <Exact CI, asset-inspection and actual engine observations, with unverified boundaries>

Source: [<short-sha>](https://github.com/Libera-Works/LiberaFX/commit/<full-sha>) · [Packaging run](<run-url>)
```

## Finish every release with versioned Pages notes

- Creating a release or prerelease also requires its dedicated English and Japanese Pages notes. Use the published tag, version, date, source revision and verified changes; do not infer released behavior from newer `main` sources. Follow the repository's existing release-body format.
- Create `docs/site/releases/<version>.md` and `docs/site/ja/releases/<version>.md`, with `release_version: "<version>"` frontmatter. Include the exact release download link, changes, matching editor/SDK and migration requirements, and actual verification boundaries. Link back to the release index. Use the `liberafx-documentation` skill for this part.
- The documentation top page's download link (EN/JA, first line under the title) names the first entry of `docs/site/releases/versions.json`: `Tools/Stage-ReleaseNotes.py` writes `_data/latest_release.json` and checks the rendered link. GitHub's `releases/latest` skips pre-releases, so the link names the tag.
- Add the version once, newest first, to `docs/site/releases/versions.json` and both `release-notes.md` indexes. Keep past version pages; do not revive a generic “this update” page or overwrite old notes for a new release. Label corrections to a previous version explicitly.
- Run `python Tools/Test-DocumentationLinks.py` and `Tools/Stage-ReleaseNotes.py <fresh-stage>`. Commit/push the documentation and verify the Documentation workflow's rendering, language links and Pages deployment. A published GitHub Release alone does not finish the delivery; report its version-specific Pages URL too, or explicitly report publication as pending if blocked.
- Respect the session's existing release and Pages authorization; do not ask again when it already covers these actions. Without publication authorization, prepare the notes and state the remaining deployment step.
