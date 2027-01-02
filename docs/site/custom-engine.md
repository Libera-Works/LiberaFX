---
title: Integrate into your own engine
---

[Documentation home](index.md) · [How an effect runs](how-effects-run.md) · [SDK and runtime reference](engine-integration.md) · [Engine differences](engine-differences.md)

# Integrate into your own engine

> **Audience:** engine programmers who want LIBERA FX effects in an engine that has no ready-made plugin. This page assumes you know your engine's renderer, asset pipeline and job system.

LIBERA FX is a standalone authoring tool that belongs to no engine. The plugins for Unreal Engine, Unity and Godot are **reference implementations** of the runtime plugin. All three sit on the same portable runtime, **Core**: a C++17 library with no engine, JSON or third-party dependencies.

Core does almost everything. It simulates effects, evaluates graphs, validates render descriptions and GPU payloads, and plans every GPU pass of a frame as one plain list. Your plugin follows one rule: **ask Core, then turn the list into your engine's commands**. Read [How an effect runs](how-effects-run.md) first for how a frame moves through the runtime.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## What Core does and what you write {#core-and-adapter}

Core owns every engine-neutral rule and calculation. Your adapter connects Core to your engine's files, inputs, RHI and renderer.

```text
+-------------------+      inputs (time, transforms, cameras, meshes, depth)
|    Your engine    | ------------------------------------------------------+
+-------------------+                                                       v
         ^                                                           +------------+
         |  draw calls, materials,                                   |    Core    |
         |  sorter & culler                                          +------------+
         |                                                             |        |
+-------------------+   LiberaGpuWorkList (buffers, dispatches)        |        |
| Your GPU executor | <------------------------------------------------+        |
+-------------------+                                                           |
         ^                                 draw descriptions, order keys,       |
         +--------------------------- CPU particles, events & Game I/O ---------+
```

| Core (portable, shared) | Your adapter (per engine) |
| --- | --- |
| Loading `.lfxp` packages (`loadSpawnablePackage`, `Package.h`) | Reading package bytes and resolving engine assets |
| Playback state, Signals, lifecycle, Spawnable Groups, Game I/O (`Player.h`, `GameIo.h`) | Calling the stage or `advance` each frame; forwarding game values and Signals |
| CPU Particles, Fields, Topology, Point Sets, Render Graph evaluation | Supplying engine data Core cannot see: owner matrix, cameras, scene depth, meshes, skins, splines |
| Binary render descriptions, draw order keys, per-view rules, unseen-draw skipping (`Renderer.h`, `LbRenderViews.h`, `LbDrawVisibility.h`) | Copying results into vertex/instance buffers and textures, submitting draws with your materials, and feeding your sorter and culler |
| Planning all GPU work of a frame as one `LiberaGpuWorkList` (`GpuWork.h`) | One GPU executor that creates buffers, binds resources and records dispatches on your RHI |
| Portable shader modules (Vela, `.lsl`; Shader SDK) | Reusing an HLSL/GLSL output or writing a shader backend for your language |
| Live preview, Live Game and asset override protocols (`Live.h`, `LivePreview.h`) | TLS WebSocket callbacks and development-build hooks (optional) |

Rule of thumb: when you are about to write *logic* in your adapter (a formula, a rule about which particle is drawn, an evaluation or dispatch order), look for it in Core first. [What stays in the adapter](#known-gaps) lists the engine work left to you.

## The three stages {#stages}

Build your integration in three stages. You get working particles on screen at the end of Stage 1, without writing any GPU executor. Stage 2 adds one executor that unlocks every GPU feature one by one. Stage 3 adds authoring tools and can be left out completely.

| Stage | What you see at the end | What you write | Headers needed |
| --- | --- | --- | --- |
| **Stage 1: first particles** | Loaded `.lfxp` effects playing and drawing CPU sprites in your engine. No GPU work list is needed. | Build Core, register the engine, play effects each frame, draw CPU sprites, pass CPU engine data. | `Base.h`, `Package.h`, `Playback.h`, `Player.h`, `GameIo.h`, `GlobalGameIo.h`, `StateSignals.h`, `Particles.h`, `Renderer.h`, `Math.h` (or `LiberaFX.h`) |
| **Stage 2: GPU** | GPU sorting, GPU particles, Fields, Constraints, metaballs, ribbons, fluids and procedural pictures, added feature by feature. | Shader output or backend, one executor for `LiberaGpuWorkList`, and GPU payload/feature wiring as you enable each feature. | Add `Gpu.h`, `GpuWork.h`, `Fields.h`, `PointSets.h`, `Constraints.h`, `Collision.h`, `Statistics.h` |
| **Stage 3: tools** | Live preview in the editor, Live Game in development builds, and live asset overrides. Can be left out. | TLS WebSocket callbacks for live preview, Live Game playback callbacks, and override lookups before host creation. | Add `Live.h`, `LivePreview.h` (links `liberafx_live_preview` in development builds only) |

In the three plugins the file of the executor has between about 240 and 950 lines. An engine may adopt Stage 2 features one after another, keeping the same executor throughout.

## Stage 1: first particles {#stage-1}

At the end of this stage your engine loads an exported `.lfxp` package, advances it on your game's threads, and draws CPU particles with your own materials and sorter.

### Choose the API {#choose-api}

Core has two public surfaces:

- **C++** (`Core/include/liberafx/engine/`, arranged by feature): `Host/LbSpawnableHost.h`, `Package/LbSpawnablePackage.h`, `Renderer/LbRenderGraph.h`, `Particles/LbCpuParticles.h`, `Renderer/LbRenderViews.h` and related helpers. The Unreal Engine and Godot reference implementations use it. Choose it when your engine is C++ and compiles Core in; these headers may change between versions.
- **C ABI** (`liberafx/LiberaFX.h`, which includes every entry below, or include individual headers), exported by `liberafx_native`. The Unity reference implementation uses only this. Choose it for a managed or scripting host, or when you want a stable binary boundary. Every call returns a `LiberaResult`; handles are opaque 64-bit values; check `libera_abi_version` at startup. Each header under `liberafx/` compiles alone as C99.

<details markdown="1">
<summary>All C ABI headers under <code>liberafx/</code></summary>

| Entry | What it gives a C ABI adapter |
| --- | --- |
| `Base.h` | Export and calling macros, handles, result codes (`LIBERA_OK` …), values (`LiberaValue`) and `libera_abi_version` |
| `Package.h` | Reading packages, bundles and libraries (`libera_package_read_info` …), asset overrides (`libera_asset_override_*`) and platform profiles (`.lfxprofile`, `libera_runtime_profile_*`) |
| `Playback.h` | Spawnable host and pool, effect worlds, time, quality, fixed steps, finishing, events, templates, budgets; prepared playback cache (`libera_prepared_cache_*`, including compatible acquires); effect world options with your job system (`libera_effect_world_create_ex`, stats); all host options (`LiberaSpawnableHostOptions`, `libera_spawnable_host_create_ex`); applying platform profiles |
| `Player.h` | Playback of a running game: start, stop, restart, finish, pause and errors, the frame of all effects, and event order ([below](#playback)) |
| `GameIo.h` | Game I/O properties and Signals, frame inputs (`libera_frame_inputs_*`) and game tags |
| `GlobalGameIo.h` | Values and Signals shared by all effects ([below](#global-game-io)) |
| `StateSignals.h` | Lifecycle and state notifications (`LIBERA_STATE_GONE`, `_HIDDEN`, `_SHOWN`, `_PAUSED`, `_RESUMED`) without graph nodes ([below](#state-signals)) |
| `Particles.h` | CPU particle counts, reads, timings and events |
| `PointSets.h` | Point Set inputs (meshes, skins, morphs, curves, points, textures), shared Point Sets and GPU Point Sets |
| `Fields.h` | World Fields, external shapes and field queries, GPU, fluid and particle field sources, Fluid 2D / 3D settings, lighting and drawing, Fluid Field grid and fluid grid pool (the GPU step itself is in `GpuWork.h`) |
| `Constraints.h` | Constraint data of a GPU program |
| `Collision.h` | Scene depth that CPU particles collide with |
| `Renderer.h` | Drawing: includes every file under `liberafx/renderer/` (one file per renderer kind) |
| `renderer/RenderGraph.h` | Render Graph evaluation and particle draw order (sorting) |
| `renderer/Draw.h` | Shared draw data: draw descriptions, LOD and Feature Levels, visibility, Render View rules (names, camera lists, stereo centre, same view), draw bounds, post-process entries |
| `renderer/Sprite.h` | Sprites, sprite animation sampling (`libera_particle_sprite_animation_*`, including material flipbook channels) and CPU sprites on your GPU sprite path (`libera_render_description_draw_cpu_sprite_gpu`, `libera_cpu_sprite_gpu_pack`, Auto bounds helpers) |
| `renderer/Procedural.h` | Procedural models and pixels and their constant identity (`libera_render_description_procedural*`, `libera_procedural_adapter_*`), geometry plans, particle material values |
| `renderer/Metaball.h` | Metaball meshes |
| `renderer/VertexAnimation.h` | Vertex-animated model files and frames |
| `renderer/Ribbon.h` | Ribbons (`libera_ribbon_*`; `libera_ribbon_adapter_*` builds geometry from a draw description and host; `libera_ribbon_adapter_build_view` rebuilds strips for up to 15 extra cameras when `viewDependent` is non-zero; `libera_ribbon_adapter_set_build_mesh` and `libera_ribbon_adapter_build_pending` skip unseen strips and build on demand; `libera_ribbon_adapter_set_surface_normals` and `libera_ribbon_adapter_surface_normals` supply per-vertex normals; `libera_ribbon_adapter_camera`, `libera_ribbon_adapter_decide_strip` and `libera_ribbon_adapter_write_strip` write vertices, indices and bounds into your buffers) and ribbons along topology (`libera_ribbon_topology_*`, `LiberaTopologyComputeExecutor`) |
| `renderer/Decal.h` | Decal boxes from Render Graph rows of CPU or GPU particles (`libera_decal_boxes`): place one engine decal in each; `libera_decal_sort_order` says which one is on top |
| `renderer/Project.h` | Project-defined renderers: one frame of a `LIBERA_DRAW_PROJECT` draw as arrays in your axes and units (`libera_renderer_frame_*`), and registration by name (`libera_renderers_register`, `libera_renderers_find`) |
| `Gpu.h` | GPU payloads, batches, GPU particle layout (`libera_gpu_particle_storage_bytes`) and pure GPU operations |
| `GpuWork.h` | All GPU work of a frame as one list: resources, dispatches, constants, repeats and read-backs for your executor (Render Graphs, sorting, sprite and model instances, material parameters, metaballs, fixed-step particle blending, draw bounds and reach, Point Set sources, constraints, Field sources, GPU and CPU-compute ribbon topologies, Fluid 2D / 3D steps and light grids, fake lights, Procedural Texture bands) |
| `Vm.h` | Programs, instances and generators below the spawnable host, plus tool helpers (`libera_vm_operation_info`, `libera_vm_evaluate`, `libera_builtin_node_evaluate`) |
| `Math.h` | Coordinate bases (`libera_coordinate_convert`), F-Curve sampling (`libera_curve_sample`, `libera_curve_expand_weighted`), shared random rules (`libera_random_*`) and determinism check (`libera_math_determinism_check`): call it once in a build test. Core's CPU results are bit-identical across platforms only without fast-math and without fused multiply-add; a mismatch means your compiler flags differ from `Core/CMakeLists.txt` |
| `CustomNodes.h` | Runtime custom node registration (`libera_custom_nodes_register`). ABI v2: values are `float`; each port has a `LiberaVmType` (Float to Float4, Int32, row-major Matrix3x3/3x4/4x4), up to 16 inputs and 8 outputs located by `inputSlots` / `outputSlots`; optional `functionBatch` takes SoA columns. `time` is the seconds of the effect or Spawnable instance (also in a particle stage; pass particle age as an input from **Particle Age**). `lanes` + `parallelFor` + `parallelForUser`, or `workerThreads`, give a standalone host your game's threads for large CPU particle updates ([Threads](#threads)) |
| `Statistics.h` | Counters, limits, cost timings and profiling markers |
| `Live.h` | Live Game, live preview protocol (frames, sequence cursor, callback dispatch, preview clock, invitations, live restart check: `libera_preview_*`) and execution debug hooks |
| `LivePreview.h` | Complete live preview client: discover, verify, connect and receive (`libera_live_preview_*`). Separate library `liberafx_live_preview`, not in `LiberaFX.h` or `liberafx_native`; link in editor and development builds only |

</details>

### Build Core {#build-core}

There are three ways to build Core. None requires you to set a preprocessor definition.

| Way | Choose it when | You link |
| --- | --- | --- |
| [The DLL](#build-dll) | Your host is a managed or scripting language, or you want to replace Core without rebuilding your engine | `liberafx_native` |
| [Static, with CMake](#build-static) | Your engine is built with CMake | `liberafx_static` |
| [The sources in your project](#build-sources) | Your engine uses its own build system, such as a Visual Studio solution | Nothing: Core compiles into your module |

#### The DLL {#build-dll}

```sh
cmake -S Core -B build
cmake --build build --config Release --target liberafx_native
```

Add `Core/include` to your include paths. On Windows, link `build/Release/liberafx_native.lib` and place `liberafx_native.dll` beside your executable. The DLL exposes the C ABI only.

#### The DLL in C# {#csharp}

You do not need to write `DllImport` declarations yourself. Copy `Plugins/Unity/Runtime/Interop/LiberaNative.generated.cs` into your project: it contains every function, struct and enum of the C ABI, is generated from the headers, and has no Unity dependency. It requires C# 9 and `AllowUnsafeBlocks`. Take the file and the native library from the same release.

```csharp
fixed (byte* bytes = package)
    LiberaNative.libera_spawnable_host_create(bytes, (ulong)package.Length, 0, 0, 128, 10000, out var host);
```

Names match the C headers, with `Native` replacing `Libera` on types, so the header comments document every call. Calls neither copy nor allocate. `Samples/OwnEngine.CSharp` is a console program that plays an effect with it. Define `LIBERA_NATIVE_INTERNAL` when the library is linked statically into your executable.

#### Static, with CMake {#build-static}

```cmake
set(LIBERAFX_BUILD_INTEROP OFF)   # leaves out the DLL
add_subdirectory(<path>/Core liberafx)
target_link_libraries(my_engine PRIVATE liberafx_static)
```

Your project needs both C and CXX languages enabled. `liberafx_static` contains all of Core: the C++ classes and the C ABI.

#### The sources in your project {#build-sources}

Add every `.cpp` file under `Core/Source` except `Gpu/LbInteropGpuReference.cpp` (which requires a CMake-generated file and holds only one tool function, `libera_gpu_pure_operation`). Then set:

| | Visual Studio | GCC, Clang |
| --- | --- | --- |
| Include path | `Core/include` | `Core/include` |
| Language | `/std:c++17` or later, `/EHsc`, `/utf-8` | `-std=c++17` or later |
| Floating point | `/fp:precise`, the default | `-ffp-contract=off -fno-fast-math` |
| Link | `advapi32.lib` | threads |

With fast floating point, effects differ across machines. In Visual Studio, `/fp:fast` stops the build with an error.

When your own **shared** module contains Core and must export its C functions, define `LIBERA_INTEROP_API` as your module's export macro (as the Unreal Engine reference implementation does). `LIBERA_INTEROP_BUILD` is only for building `liberafx_native`.

#### Check the build {#check-build}

```c
#include <liberafx/LiberaFX.h>
#include <stdio.h>
int main(void) { printf("%u\n", (unsigned)libera_abi_version()); return 0; }
```

If this links and prints a number, your build works. On a new compiler or platform, run Core's own tests next; they need no engine:

```sh
cmake -S Core -B build -DLIBERAFX_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release
```

Other CMake options: `LIBERAFX_PROJECT_NODE_SOURCES` (your project's C++ nodes), `LIBERAFX_BUILD_BENCHMARKS`, `LIBERAFX_MATH_FORCE_SCALAR` (disables SIMD for unusual targets) and `LIBERAFX_CXX_STANDARD` (`17`, or `20` to compile Core as C++20).

### Register the engine in the editor {#engine-definition}

The editor discovers target engines from JSON files. The reference definitions are `Assets/Engines/unreal.json`, `unity.json` and `godot.json`; place yours in `%LOCALAPPDATA%\LiberaFx\Engines\` (or `<LIBERAFX_DATA_ROOT>\LiberaFx\Engines\`):

```json
{ "id": "MyEngine", "displayName": "My Engine", "fileSuffix": "myengine",
  "bindingFormat": "myengine.path.v1", "binding": "path", "pathPrefix": "content/",
  "coordinates": { "axes": [1, 3, -2], "unitsPerMetre": 100 },
  "renderers": [
    { "id": "deferred", "name": "Deferred", "engineName": "deferred", "featureLevel": 3, "features": {
      "cpuSprites": { "is": "yes", "from": "run" },
      "decals": { "is": "yes", "from": "code" } } },
    { "id": "forward", "name": "Forward", "engineName": "forward", "featureLevel": 3, "features": {
      "cpuSprites": { "is": "yes", "from": "run" },
      "decals": { "is": "no", "from": "code", "then": "leftOut" } } } ],
  "preview": { "capability": "myenginePackagePreview", "framing": "package", "signalControl": "myengine_preview_signals" } }
```

- `id`: the engine name your adapter reports when connecting to [Live preview](#live-preview).
- `fileSuffix`: names exported packages, e.g. `Fire.myengine.lfxp`. Your importer should refuse packages built for another engine, as the three reference implementations do. Read package metadata with `libera_package_read_info` (`Package.h`: target engine, package version, template and Game I/O port counts, flags such as `LIBERA_PACKAGE_AUTO_DESTROY_WHEN_IDLE` and `LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE`) or `loadSpawnablePackage`'s `targetEngine` in C++; do not parse the header yourself. Call `libera_package_read_needs` (`readPackageNeeds` in C++) at import to see what the package needs from a renderer (such as a depth texture or decals) and warn if the project lacks it.
- `binding`: `path` (assets referenced by path string with `pathPrefix`) or `engine` (your engine resolves an opaque identity).
- `coordinates` (required): your engine's coordinate space. `axes` maps effect X (right), Y (up) and Z (forward) to your engine's axes (`1`, `2`, `3` for X, Y, Z; negative to flip; each once). `unitsPerMetre` is your units per metre (`1e-9` to `1e9`). The example above is Z-up, left-handed, in centimetres (effect up is `+Z`, effect forward is `−Y`). The editor rejects invalid bases, derives handedness (`libera_target_engines`) and converts Engine Meshes your adapter sends (so `asset_mesh` replies may omit `axes` and `unitsPerMetre`; if a reply provides differing values, the editor uses them for that mesh and logs a warning). Pass the same values to Core at runtime with `setCoordinateBasis` ([Units](engine-differences.md#units)).
- `renderers` (required, at least one): your engine's renderers and what each supports ([below](#renderers)).
- `preview` (optional): enables [live preview](#live-preview). `capability` is the hello capability requesting package preview; `framing` is `package` (Program frame is the package) or `packageWithBindings` (`LFXU`, resource bindings JSON, then package); `signalControl` names the Editor Send control message; `projectResources: false` marks engines without project-scoped resource resolution; `parameterDeltaCapability` restricts parameter deltas to clients announcing it. Without `preview`, the editor sends no packages.

Export packages from the editor or converter ([Batch conversion](batch-conversion.md)). Effects reference engine materials, meshes and textures as opaque **identity strings** that your adapter resolves (see `docs/design/engine-resources.md` and `docs/asset-references.md`).

#### Renderers {#renderers}

List the renderers a game can use with your engine (typically Deferred and Forward; Forward+ counts as Forward). If your engine has only one, list just that. The editor refuses a file with any unknown feature or field and names it.

<details markdown="1">
<summary>Renderer fields and feature keys</summary>

- `id`: saved in projects and effects; keep it stable. `name` appears beside the engine name; `engineName` is your engine's internal name.
- `featureLevel` (required): `3` (full), `2` (reduced) or `1` (minimal). This is LIBERA FX's own scale for grouping renderers (projects can override it), not Direct3D's feature level, and does not declare individual capabilities.
- `usual: true` (optional): checked by default in new projects. `note` (optional): one sentence shown in settings.
- `features`: declares support per feature. Any omitted feature is `unknown`, so a minimal file makes no false claims. Valid keys: `cpuSprites`, `cpuModels`, `cpuRibbons`, `cpuMetaballs`, `gpuParticles`, `gpuSurfaceMaterials`, `fluids`, `stillTextures`, `movingTextures`, `proceduralMaterials`, `openOpacity`, `depthFade`, `decals`, `decalFluidTextures`, `sceneDepth`, `postProcess`, `renderTargets`, `renderTargetModels`, `distortion` ([meanings](engine-differences.md#renderers)).
- `is`: `yes`, `limited`, `no` or `unknown`. `from`: `run` (verified in engine) or `code` (from code inspection); `check` may name a test for `run`.
- `then` (required when `is` is `no`): `leftOut` (the rest of the effect plays) or `effectDoesNotStart`.
- `why`: one sentence for authors explaining the limit, reason or required setting.

</details>

### Play an effect {#play-effect}

Load a `.lfxp` package, create a host and advance it each frame.

**Start from the minimal adapter.** `Core/examples/MinimalAdapter/MinimalAdapter.c` plays an exported package with no engine using only the C ABI: it reads each scope's draw descriptions, procedural resources and GPU payload (`libera_render_describe`, `libera_render_description_procedural*`, `libera_gpu_payload_read`), runs the frame loop, opens and closes scopes from lifecycle events, and logs particle counts where an engine fills buffers. Build it with the native tests (`liberafx_minimal_adapter <package.lfxp> [frames] [fps]`) and replace each logged step with your engine's code.

```cpp
#include <liberafx/engine/Package/LbSpawnablePackage.h>
#include <liberafx/engine/Host/LbSpawnableHost.h>

liberafx::SpawnablePackage package;
if (liberafx::loadSpawnablePackage(bytes, size, package) != liberafx::Result::Ok) { /* report */ }
std::unique_ptr<liberafx::SpawnableHost> host;
liberafx::SpawnableHostOptions options; // per-template active limit, memory budget, event and instruction budgets
liberafx::SpawnableHost::create(std::move(package), options, host);
host->advance(0.0, 0.0);                 // the first frame starts the root at time 0
```

Through the C ABI, the same calls are `libera_spawnable_host_create(bytes, size, maxActivePerTemplate, memoryBudgetBytes, eventCapacity, instructionBudget, &host)` and `libera_spawnable_host_advance(host, time, delta)`.

The memory budget applies per Spawnable template (4 MiB by default). Instance slots typically take 1 to 3 KiB each and double as needed (1, 2, 4, 8, …), so active memory can reach up to twice the live instance count while still capped by the budget and `maxActivePerTemplate`. Event queues start small and grow on demand; `eventCapacity` sets the unread event threshold at which `advance` asks you to drain. Spawns past either limit are skipped and counted without stopping the effect (`libera_spawnable_host_counters`, `libera_spawnable_host_instance_limit_report`, `libera_spawnable_host_copy_group_name`).

#### Many effects: let Core keep the plays {#playback}

When a game plays many effects across components, use the **stage** and **player** in `liberafx/Player.h`. Core manages Start, Stop, Restart, Finish, Pause and errors, advances all effects together, and delivers events in a consistent order. All three reference implementations work this way.

| | How many | What it is |
| --- | --- | --- |
| Stage (`LiberaStageHandle`) | One per running game | The frame of all effects and the event queue |
| Player (`LiberaPlayerHandle`) | One per component | Playback state: idle, loading, playing, ending, finished or failed |

**Start.** `libera_player_play` reports whether a new play needs a host. If so, create the host, set its seed, quality and Input Properties, and hand it to `libera_player_begin` (the player owns the host from then on; do not release it). Call `libera_player_fail` if loading fails. Call `libera_player_stop` before restarting.

**The frame.** Call these in order every frame, including when nothing is playing or the game is paused:

| | Call | What you do |
| ---: | --- | --- |
| 1 | `libera_stage_add` | Once per component with its delta seconds and time scale. Core skips idle and paused components |
| 2 | `libera_stage_begin_frame` | Write inputs for each returned player: owner transform, cameras, poses |
| 3 | `libera_stage_advance` | Nothing. May run on another thread |
| 4 | `libera_stage_scopes` | Create and remove render state for Spawnable instances, then draw |
| 5 | `libera_stage_next_event`, until empty | Invoke game handlers. Handlers may start, stop or release effects |
| 6 | `libera_stage_end_frame` | Nothing. Call even if a handler threw an exception |

A player emits instances, Signals, properties, errors and completion events only after `libera_player_set_heard`. For Gone, Hidden, Shown, Paused and Resumed events, attach a [state signal store](#state-signals) to the stage. `Core/examples/MinimalAdapter/PlaybackAdapter.c` (`liberafx_playback_adapter <package.lfxp>`) shows a complete two-component example. You may still advance hosts directly; if you do, your adapter manages these states itself.

#### The frame loop {#frame-loop}

Keep the same per-frame order used by the reference implementations:

1. **Publish inputs** before advancing:
   - Owner matrix, cameras and discontinuities via **`FrameInputs`** (`liberafx/engine/Host/LbFrameInputs.h`; C ABI `libera_frame_inputs_*`). Call `beginFrame`, pass each camera listed by `cameraViews` and the owner transform with its attachment identity, then `publish`. When `needsLight` says so, also pass the main light of the scene with `setLight` (direction to the light in your axes, linear color); without a light the effect reads black. Core detects camera cuts (engine cut flag or jump past `cameraCutDistance`), teleports, re-attachments and game discontinuities, writes `__LFX_CAMERA*` and `__LFX_DISCONTINUITY*`, and writes Owner Matrix only when the package reads it. Effects are authored in metres, X right, Y up, Z forward; set your signed axes and units once with `setCoordinateBasis` ([Coordinates and units](engine-integration.md#coordinates-and-units)).
   - Skeletal poses, morph weights, splines and game points ([Engine data](#engine-data)).
   - Quality tier and time scale (`setHostQuality`, `setTimeScale`).
   - Active renderer, once before the first advance and whenever it changes: `setRenderer(id)` (`libera_spawnable_host_set_renderer`) with the `id` from your engine definition. Core maps it to a Feature Level and disables features that are off there. If the effect does not recognise the `id`, nothing is disabled; log `rendererWarning()` (`libera_spawnable_host_copy_renderer_warning`) once per effect. Send the same `id` as `renderer` in live preview's hello.
   - Play seed, once before the first advance (`setSeed`, C ABI `libera_spawnable_host_set_seed`). Ask `libera_package_seed_source`: `LIBERA_SEED_FIXED` (set none), `LIBERA_SEED_SHARED` (next `libera_random_play_seed(gameSeed, counter++)` starting from `libera_random_initial_game_seed()`), or `LIBERA_SEED_TRULY_RANDOM` (`libera_random_truly_random_seed`). A seed explicitly set on a placed effect wins ([Game seed](time-and-determinism.md#game-seed)). Pass `instanceSeed()` (`libera_spawnable_host_instance_seed`) to root GPU programs as `EmitterSeed`, and each Spawn event's `seed` to spawned GPU programs, passing each through `systemSeed(nodeId, seed)` (`libera_spawnable_host_system_seed`) first. When `takesShared` is set, hand over the number that this play took from the shared source with `setSharedSeed` (`libera_spawnable_host_set_shared_seed`), also when a placed seed or the effect's own number counts for the rest; one play takes one number, whatever asks for it. When `takesTrulyRandom` is set, draw one `libera_random_truly_random_seed` and call `setTrulyRandomSeed` (`libera_spawnable_host_set_truly_random_seed`) after `setSeed` ([GPU random numbers](gpu-particles.md#random)).
2. **Advance** with monotonic, unscaled time and unscaled frame delta: `advance(time, delta)`. If it returns `QueueRejected`, `eventCapacity` or more events are unread and nothing advanced; drain events and retry at the same time, up to 16 times. `host::advanceRetrying(host, time, delta, drain)` does this, and `host::advanceFrame(host, inputs, time, delta, drain)` (C ABI `libera_frame_inputs_advance`) runs steps 1–3 in one call (in the C ABI, `drain` runs outside the library lock). GPU particle births come from `host::scopeEmissionWindow` (`libera_spawnable_host_emission_window`).
3. **Drain outputs**: `popEvent` (lifecycle, spawns, ends), `popGameIoEvent` (Output Signals and properties), CPU particle events and statistics.
4. **Render**: read each scope's particles, execute GPU work in Stage 2, draw renderers and read post-process entries if your engine has a post stack.
5. **End**: soft end with `finish(seconds)` (`libera_spawnable_host_finish`), hard end with `stop()` ([Finish and Stop](signals-and-lifecycle.md#finish)). Release or return the host to a pool when the root reports finished. Read `finishState()` (`libera_spawnable_host_finish_state`) every frame for **Finish State** nodes: pass `FinishTime` (time + 1 while finishing, else 0) and `FinishProgress` to GPU particle programs and `libera_render_graph_set_finish_state`. When `requested` (first C value is 2) is set, stop setting the take-events bit on root GPU event spawns.

Ordinary host calls are owner-thread only and never concurrent; see [Threads](#threads) to share simulation across cores.

#### Control one effect from the game {#game-api}

Game code inspects ports, sets properties, fires Signals and controls stepping through `GameIo.h` and `Playback.h`.

<details markdown="1">
<summary>Options, properties, numeric IDs and manual stepping</summary>

- **Creation options.** Fill `LiberaInstanceOptions` (`size = sizeof`, game tags, and `flags` for seed, time scale, budget priority, start hidden, start frozen) and call `libera_spawnable_host_pool_acquire_with_options`.
- **Properties.** `libera_spawnable_host_set_game_property` works before the first advance so bursts at time 0 see it. `libera_spawnable_host_get_game_property` reads an Input Property (current value) or Output Property (last completed step). `libera_spawnable_host_clear_game_property` restores the start value.
- **Start values.** `libera_package_read_game_io_port` reads port names, kinds, widths and initial values before playback for inspectors. Call `libera_effect_read_at_load` when your engine loads the asset, with your threads: one of them reads all that the first start needs, and your game never waits for it. Or hold the plan of the package with your asset yourself (`libera_effect_plan_hold`). Either way no start and no such question reads the package again. If your importer has checked the package (`libera_package_may_be_imported`) and you have kept its bytes since, hold it with `libera_effect_plan_hold_imported`: it leaves out the check of each embedded library against its key, which is most of the reading of a large package. Everything else, such as a live preview or a file the game loads itself, belongs in `libera_effect_plan_hold`. For ports with `LIBERA_GAME_IO_PORT_SETTABLE`, call `libera_spawnable_host_set_start_game_property` before the first advance to override the initial value for one placed effect. Runtime game values override both.
- **Names as numbers.** For per-frame calls, resolve a name once with `libera_name_id` and call the `_by_id` variant (set/get/clear property, send Signal, stop with Signal, and per-instance variants). IDs need no host, match across all effects, and must not be saved to disk (`0` means no name):
  ```c
  uint64_t speed = libera_name_id("Speed", 5);                                        /* once */
  libera_spawnable_host_set_game_property_by_id(host, speed, &value, 1);              /* every frame */
  ```
- **Shared names as numbers.** Resolve World Field tags and Point Set Shared Points, slots and meshes once with `libera_shared_name` and use the `_by_id` functions: `libera_effect_world_set_external_shape_by_id`, `libera_effect_world_query_fields_by_id`, `libera_effect_world_set_shared_points_by_id`, `libera_spawnable_host_set_gpu_field_source_by_id`, `libera_spawnable_host_set_fluid_field_source_by_id` and those in `PointSets.h`. On a hash collision (very rare), the second name gets `0`, connects to nothing, and `libera_spawnable_host_point_set_message` names both so you can rename one.
- **First advance & state.** A Signal before the first advance returns `LIBERA_NOT_READY`. `libera_spawnable_host_game_state` returns bits for hidden, frozen, and stopped/ending/finished. Stop and Finish on an ended effect return `LIBERA_OK`.
- **Advance by hand.** To thin out distant effects, pass `LIBERA_FRAME_HOLD` to `libera_effect_world_advance` on skipped frames (its Fields stay in the world) and `LIBERA_FRAME_ALL_STEPS` with the accumulated `delta` every Nth frame. Without a world, use `libera_spawnable_host_advance_by(host, seconds)` (at most 10 seconds per call, `LIBERA_ADVANCE_BY_MAXIMUM_SECONDS`; call multiple times to pre-roll further).
- **World delta.** The last argument of `libera_effect_world_advance` is the world's elapsed time (normally frame delta), which ages lingering World Fields regardless of individual catch-up steps. On frames with no effects, call `libera_effect_world_pass_time(world, delta, &left)` until `left` reaches `0`.
- **Fixed step.** With a fixed step, the same total time produces identical particles regardless of how frames are split, provided inputs change at the same times. Without one, a single long advance runs as one long step.

</details>

#### Values and Signals for all effects {#global-game-io}

`GlobalGameIo.h` provides the store for [Global Game I/O](game-io.md#global-game-io). Create one store per running game and a separate one per preview.

```c
LiberaGlobalIoHandle globals;
libera_global_io_create(&globals);
libera_global_io_load_list(globals, list, listByteCount, message, sizeof message); /* names and initial values: LiberaFxConverter globals-list */
libera_effect_world_set_global_io(world, globals);                    /* one store may serve several worlds */
```

<details markdown="1">
<summary>Global Game I/O delivery, threading and mismatch checks</summary>

- **Scope.** Effects advanced by a world with the store (or a standalone host via `libera_spawnable_host_set_global_io`) hear it; others use package values.
- **Set and fire.** `libera_global_io_set_property`, `_get_property`, `_clear_property` and `_fire_signal` take the 16-byte ID. The converter's [`globals` command](batch-conversion.md#globals) generates the IDs and typed C wrappers.
- **Timing.** An advance snapshots values first, then Signals in call order; changes during an advance apply to the next one. `LIBERA_FRAME_HOLD` takes neither. Call `libera_effect_world_skip_global_signals` on frames with no advancing effects and `libera_spawnable_host_skip_global_signals` when resuming a paused standalone host. An idle world retains the newest 1024 Signals and counts older ones in `droppedSignals` (`libera_global_io_statistics`).
- **Threads.** Set, fire and receive from any thread at any time without waiting for an advance.
- **Receive.** Drain `libera_global_io_next_signal` until `has` is `0` after each advance. Events arrive in frame effect order, then per-effect send order. `LiberaGlobalSignal` carries the ID, host (`0` if released), effect time, value and `position[3]`.
- **Ending effects.** When a game call ends an effect that will not advance again, call `libera_spawnable_host_hand_over_global_signals` to flush its outgoing Signals.
- **Optional use & checks.** `libera_spawnable_host_uses_global_io` tells whether a store is needed; `libera_global_io_describe` inspects an ID. `libera_global_io_statistics` and `libera_spawnable_host_global_io_mismatches` report type mismatches (mismatched effects keep package values until re-exported).
- **Signal position.** Every `LiberaGameIoEvent` and `LiberaGlobalSignal` carries `position[3]` in absolute effect coordinates ([where the Signal was sent](game-io.md#signal-position)); convert it like a World Position.

</details>

#### Which effect it was, and that it is gone {#state-signals}

Every `LiberaGameIoEvent` and `LiberaGlobalSignal` carries `effectId` (unique per Play for the life of the process, also readable via `libera_spawnable_host_effect_id`) and `instanceNumber` (the Spawnable Group instance across the effect, or `0` for the effect itself or after a delay outside the group). `StateSignals.h` notifies your game when plays or instances end, hide or pause, with no graph nodes required.

```c
LiberaStateSignalsHandle states;
libera_state_signals_create(&states);
libera_state_signals_set_heard(states, 1); /* while somebody listens: otherwise nothing is made */
libera_spawnable_host_set_state_signals(host, states);

/* once per frame, after the advances, also while the game is paused */
libera_state_signals_collect(states);
/* 1. libera_state_signals_next_state until there is none */
/* 2. the Signals of your effects, their own and the global ones */
/* 3. libera_state_signals_next_gone until there is none */
```

<details markdown="1">
<summary>State signal types and rules</summary>

| Type | When |
| --- | --- |
| `LIBERA_STATE_GONE` | The Play or one instance ended. Emitted once; nothing with that ID follows it. |
| `LIBERA_STATE_HIDDEN`, `_SHOWN` | The whole effect stopped or resumed drawing, due to the game or the budget. |
| `LIBERA_STATE_PAUSED`, `_RESUMED` | The effect's own time stopped or resumed. |

- **Ignore unknown values.** Future versions may add types and reasons.
- **Reasons.** Gone carries a reason (ended naturally, stopped, owner object gone, failed, or switched off for instances). Call `libera_spawnable_host_end_play` before releasing a still-running host to set the reason; otherwise it reports owner object gone.
- **Instances.** Only instances that previously sent a Signal emit Gone. When the whole effect ends, one Gone with `instanceNumber == 0` covers everything in it.
- **Engine state & lookup.** Report hidden owners or game-paused hosts with `libera_spawnable_host_set_owner_state`. Map an ID back to a live host with `libera_state_signals_find` (`0` once gone).

</details>

#### Output Properties with a Signal {#signal-properties}

Read [Output Properties attached to an Output Signal](game-io.md#signal-properties) directly from the event by name:

```c
double values[16];
uint32_t width;
libera_spawnable_host_game_io_event_property(host, &event, "Strength", values, &width);
libera_global_io_signal_property(globals, &signal, "Strength", values, &width); /* a global Output Signal */
```

<details markdown="1">
<summary>Lifetime, errors and headless server warnings</summary>

- Unlike `libera_spawnable_host_get_game_property` (last step of the advance), the event returns the value from the exact step and instance that sent the Signal.
- Values remain valid until the first advance after popping the event (for a global Signal, the first advance of its world), including after a stop; after that, calls return `LIBERA_NOT_READY`.
- `LIBERA_NODE_NOT_FOUND` means no such Output Property exists; `LIBERA_QUEUE_REJECTED` means too many unread Signals with properties accumulated ([limits](limits-and-costs.md)).
- `libera_spawnable_host_copy_output_signal_names` lists every Output Signal name of a host (one per line, including Spawnable Groups) to validate game queries.
- `libera_spawnable_host_copy_no_graphics_warning` returns a warning for headless servers when CPU logic depends on GPU read-backs (empty otherwise).
- Effects without both Output Properties and Output Signals copy nothing; others copy once per step and sender that fires a Signal.

</details>

#### What a package needs {#dependencies}

`libera_package_read_info` fills `dependencyCount`, and `libera_package_read_dependency(bytes, size, index, &entry)` reads each `LiberaPackageDependency` (set `structSize` first) so your importer or loader can check missing assets before play.

<details markdown="1">
<summary>Dependency kinds and strengths</summary>

| `kind` | Meaning | `id` | `name` |
| --- | --- | --- | --- |
| `LIBERA_PACKAGE_DEPENDENCY_EMBEDDED_EFFECT` | An effect played inside this one. Its content is already in the package; the entry records which effect it was. | Its asset ID | Its name |
| `LIBERA_PACKAGE_DEPENDENCY_RESOURCE` | An engine asset or resource used by the package. | The resource ID | Its name |
| `LIBERA_PACKAGE_DEPENDENCY_READ` | A tag read by the effect (`category`: particles, fields, fluids or game). Soft: stays empty with no publisher. | Zero | The tag |
| `LIBERA_PACKAGE_DEPENDENCY_PUBLISH` | A tag published by the effect. | Zero | The tag |

`strength` is `LIBERA_DEPENDENCY_HARD` (required to play), `SOFT` (plays without it) or `COPY` (copied at authoring time). Effects reading each other observe the previous frame, so advance order never changes results. A malformed table invalidates the package (`LIBERA_INVALID_BINARY`).

</details>

### Draw CPU particles {#draw-cpu}

Core hands you checked descriptions, particle rows and rules rather than draw calls:

- **Render description**: each scope's render configuration is a **binary block** (not JSON). Do not parse it; pass it to **`libera_render_describe`** (`Renderer.h`; C++ `describeRender` in `LbDrawDescription.h`). Core returns one checked description per renderer with Target and Sort Group Global Order, order rank, checked bounds, blend mode, metaball settings, loaded Render Graph (with output offsets for the renderer kind), material slots, textures and inputs, and merged Model materials. Malformed or out-of-range data returns an error with a message, never a silent fallback. Pass the active Feature Level (`libera_spawnable_host_feature_level` after `setRenderer`, or `featureLevelOf(package, id)` before creating a host) so disabled draws and resources are omitted; describe again when the level has changed. `0` describes everything.
- **Particles and two IDs**: read live particles with `libera_spawnable_host_scoped_cpu_particle_read` (`cpuParticleRead` in C++). A draw's `nodeId` identifies the renderer card; `systemNodeId` identifies the CPU Particle or Direct Draw whose particles it shows. Pass `systemNodeId` to particle count and read calls; when several renderers share one system, read the particles once and evaluate each renderer's Render Graph.
- **Render Graph**: create one evaluator per renderer (`LbRenderGraph.h`, `libera_render_graph_*`), set the view and context, and evaluate per particle to get facing, size, colour and up to 32 custom channels.
- **Several cameras** (split screen, mirrors): simulate once, then inspect `viewDependent` (`LiberaDrawInfo`, `LiberaGpuRendererInfo`, `LiberaGpuTopologyInfo`; `LIBERA_VIEW_DEPENDENT_*`). When `0`, evaluate once and share across cameras; otherwise call `libera_render_graph_set_view` and `libera_particle_sort` per camera, call `libera_ribbon_adapter_build_view` for extra ribbon cameras, and evaluate decals for one camera (`liberafx_minimal_adapter --two-cameras <package.lfxp>`).

Draw each renderer kind with your engine's pipeline:

| Renderer | What you build | Notes |
| --- | --- | --- |
| Sprite | One unit quad, instanced | Channels 0–3 are colour, followed by flipbook data (`cur/next/blend`); textures come through the material, never the renderer. |
| Model | Instances of the engine mesh | Pass Render Graph colour and custom channels as per-instance custom data. |
| Ribbon | Triangle strips | `libera_ribbon_generate` builds strips from points; `ribbon_adapter::HistoryScope` keeps per-instance history ([Ribbon geometry](engine-integration.md#ribbon-geometry-in-a-custom-host)). |
| Metaball | A surface mesh | `libera_metaball_build`. `shapes` is null when the Render Graph has no output `shape`: all are balls. Else it has 14 floats for each ball, from that output of its row on. Use `libera_metaball_memory_must_build` to skip unchanged balls, `libera_metaball_memory_build` and `libera_metaball_memory_read` for indexed shared-vertex meshes built on `libera_metaball_memory_set_threads`, and `libera_metaball_memory_same` to share a mesh across renderers. |
| Fluid, post process, render targets | Textures and full-screen passes | Optional; start without them. |

- **Order and culling**: pass Core's draw order keys and per-view rules (`LbRenderViews.h`, `LbDrawVisibility.h`, [Draw order](draw-order.md)) to your engine's sorter and culler, and skip unseen draws with the visibility API.
- **Instance anchor**: the root sorts, measures LOD and centres bounds at the owner; each Spawnable instance uses its group's Instance Matrix anchor ([Groups](groups.md)). Query it each frame with `libera_spawnable_host_instance_position(host, container, instanceId, out[3])` (host coordinates, origin added) or `libera_spawnable_host_instance_matrix(host, container, instanceId, out[16])` (effect space; identity when unconnected).

#### A renderer of your own project {#project-renderers}

A project can add a renderer card with a JSON file, and your engine draws it with your own code. Core gives that code all living particles once a frame as arrays, already in your axes and units.

1. **The card**: a node file with `renderer` (`<owner>.renderers.<area>/<name>`, where the owner is the one in the project's settings), its `typeId`, and the outputs of its Render Graph. Each output has a `space`: `Position`, `Direction`, `Vector` or `Length` is converted to your axes and units, anything else stays as the graph gives it. The output `position` is required.
2. **The code**: register a callback under the same name and `typeId` with `libera_renderers_register`, once when the game starts.
3. **Each playing effect**: a draw with the kind `LIBERA_DRAW_PROJECT` is one of these. Find its code with `libera_renderers_find`, call it with `BEGIN`, then once a frame with `DRAW` after `libera_renderer_frame_update`, and with `END` when the effect ends.

When nobody registered the name, leave that draw out, warn once and count `LIBERA_STATISTICS_RENDERER_MISSING`: the rest of the effect plays.

`Core/examples/MinimalAdapter/ProjectRenderer.c` is the whole of it in C, and a test runs it (`liberafx_project_renderer <package.lfxp>`).

**Limits**: for the cards of a CPU Particle and a Direct Draw. A card for GPU particles is an error when the effect is converted. The Unreal, Unity and Godot plugins do not draw such a card yet; they leave it out.

### Engine data {#engine-data}

Supply scene data Core cannot see when the package asks for it:

- **Engine meshes (Point Sets)**: `pointSetMeshIdentities` lists the meshes that are needed and not there yet. Leave out what the game does not have: the Point Set stays empty, the effect plays, and `nextPointSetMessage` names both once. Ask `takePointSetAssetsTurn` before each step; when it says so, ask for the identities again and give what has come. Textures (`pointSetTextureIdentities`, `setPointSetTexture`) work the same way. Supply vertices (18 floats: position, normal, tangent, UV0, UV1, colour) and 32-bit indices with `setPointSetMesh`, plus optional `setPointSetMeshSections` (first triangle and material slot name), `setPointSetMeshSkin` (4 bones and weights per vertex, bone names) and `setPointSetMeshMorphs`. Update skinned meshes each frame with `setPointSetMeshPose` and `setPointSetMeshMorphWeights`.
- **Splines and game points**: `setPointSetCurve` and `setPointSetPoints` by slot.
- **Scene depth for CPU collision**: when `libera_spawnable_host_uses_scene_depth` is non-zero, pass a small linear depth image to `libera_effect_world_set_scene_depth` (`Collision.h`).
- **Materials, textures and meshes for drawing**: resolve opaque identity strings from the render description.

See the `*PointSets*` files in the three reference implementations for what to bake at import and what to send each frame.

### Threads {#threads}

LIBERA FX starts no simulation threads of its own; hand over your engine's threads in one of two ways (`Playback.h`). Without either, everything runs on the calling thread. Results are bit-identical for any thread count and execution order.

- **A parallel-for callback**: set `LiberaEffectWorldOptions.lanes` (maximum concurrent threads, caller included) and `parallelFor(user, count, task, context)` to invoke `task(context, i)` once for every `i` in `0 .. count - 1` and return when all finish (as Unreal's `ParallelFor` and Godot's WorkerThreadPool do).
- **Advance on a task**: to overlap simulation with game work, call `libera_effect_world_claim_owner_thread(world)` (C++ `EffectWorld::claimOwnerThread()`) on the worker task, run `libera_effect_world_advance` there, wait for the task, and reclaim the owner thread on the game thread before draining events or reading render data. Meanwhile, game-thread calls on that world return `LIBERA_BUSY`. Advance frames containing a non-worker-safe host (`libera_spawnable_host_worker_safe`) on the game thread.
- **Dedicated worker threads**: call `libera_worker_threads_create(workers, &threads)`, start `workers` threads running `libera_worker_threads_main(threads, index)` (blocking), and pass the handle in `LiberaEffectWorldOptions.workerThreads`, `libera_effect_world_create` or `LiberaSpawnableHostOptions.workerThreads`. On shutdown, call `libera_worker_threads_stop`, join the threads, and call `libera_worker_threads_release` (as the Unity reference implementation does).
- **Prepared-host pools**: pass a `LiberaThreads` (`structSize`, `lanes` + `parallelFor` + `parallelForUser`, or `workerThreads`) to `libera_prepared_cache_set_threads` or `libera_spawnable_host_pool_create_ex`. Its optional `runInBackground(user, task, context)` runs `task(context, 0)` once later on another thread and returns `1` (or `0` if declined) so pool growth and trimmed host destruction do not stall a frame; it may be called under the library lock, so only enqueue the job. Leave `runInBackground` unset when using `workerThreads` (idle workers run these jobs).

The effect world schedules small effects one task each, longest first (by package cost weight until measured, then by measured time; both appear in `LiberaEffectStatistics` as `scheduleWeight` and `scheduleCostNs`). One large effect runs alone using the threads as particle lanes. The two never nest.

## Stage 2: GPU {#stage-2}

Stage 2 adds shaders and **one executor** for `LiberaGpuWorkList`. Once the executor runs, every GPU feature—sorting, GPU particles, Fields, Constraints, metaballs, ribbons, fluids, fake lights and procedural pictures—uses the same path. Add features one at a time.

### Shaders and materials {#shaders}

Every runtime shader is a portable module (`Core/Shared/Shaders/<Module>/<Module>.shader.json` + `.lsl`). The converter's `shaders` command compiles them through **backends** (`LiberaFx.Shaders.Backends`: Unreal USF, Unity HLSL/compute, Godot GLSL). Either:

- **Reuse an existing output**: the HLSL and GLSL outputs are plain shader code with a binding manifest (`LiberaShaders.manifest.json`; the Godot GLSL output is a C++ header declaring one constant per kernel plus a `.cpp` holding the source text, listed under `sources` in the manifest), or
- **Write a shader backend**: implement `IShaderBackend` (`LiberaFx.Shaders.Abstractions`), give it an ID such as `mycompany.myengine`, and load it with `LiberaFxConverter shaders --plugins <dir>` ([LIBERA FX Vela](shader-language.md) and `docs/design/shader-sdk.md`).

Your materials then include the generated helpers ([Engine materials](engine-integration.md#engine-materials)).

### Run the list of GPU work {#gpu-work}

Core plans every GPU pass of a frame in `liberafx/GpuWork.h`. Your executor knows no effect feature: it only creates buffers, binds resources and records dispatches from a `LiberaGpuWorkList`.

Create one maker handle once with `libera_gpu_work_create` (release it on shutdown with `libera_gpu_work_release`). It retains its working memory so steady frames allocate nothing; use one handle from one thread at a time. Each frame, zero `LiberaGpuWorkInputs`, set `structSize`, fill whichever feature arrays your engine uses, and call `libera_gpu_work_make`:

```c
/* once at startup */
LiberaGpuWorkHandle work;
libera_gpu_work_create(&work);

/* every frame */
LiberaGpuWorkInputs inputs;
memset(&inputs, 0, sizeof inputs);
inputs.structSize = sizeof inputs;
/* fill the arrays for the features you run, e.g. inputs.graphs, inputs.sorts, inputs.steps ... */

LiberaGpuWorkList list;
if (libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK)
    executeGpuWorkList(&list);
```

The returned `LiberaGpuWorkList` stays valid until the next call on the same handle; after an error, the list is empty. A list with `dispatchCount == 0` may still contain a clear or a read-back.

What the list contains:

- **Resources (`list.resources[0 .. resourceCount - 1]`, `LiberaGpuWorkResource`)**:
  - **External or executor-made**: `external` is the index of a buffer or texture your engine owns, or `LIBERA_GPU_WORK_UNBOUND` when the executor creates the structured buffer (`stride` bytes per element, `count` elements).
  - **Kept between frames**: previous contents of an executor-made buffer do not matter unless `clear` is `1`, so keep and reuse buffers across frames keyed by `(owner, module, slot, number)` (unique within a list; a kept buffer may be larger than `count`).
  - **First data**: when `dataSize > 0`, upload `dataSize` bytes from `list.data + dataOffset` before the first dispatch, for every list that sets `dataSize`.
  - **Clear**: when `clear == 1`, zero the buffer once before the first dispatch. This applies to external resources too (`stride * count` bytes).
  - **Kind texture**: `kind == 0` is a structured buffer. `kind == 1` is a texture, always external, mip 0, with `stride` and `count` equal to `0`; the shader module defines whether it is sampled or written.
- **Bindings (`list.bindings[0 .. bindingCount - 1]`)**: a flat array of indices into `list.resources`. Each dispatch starts at `dispatch.bindings` and gives one index per resource slot of `dispatch.module` (in the order of the module's `*.shader.json` / manifest), or `LIBERA_GPU_WORK_UNBOUND` when the kernel does not use that slot.
- **Dispatches (`list.dispatches[0 .. dispatchCount - 1]`, `LiberaGpuWorkDispatch`)**:
  - Run in list order; each may read what earlier dispatches wrote.
  - **Stage and step**: dispatches sharing the same `(stage, step)` never read what another of them writes, so you only need barriers when `(stage, step)` changes and may overlap work within the same step.
  - **Constants**: `list.data + dispatch.constants` (`dispatch.constantsSize` bytes), laid out as in the shader module (vectors and arrays aligned to 16 bytes).
  - **Groups and indirect**: `groups[3]` gives the `(x, y, z)` thread-group counts. When `indirect != LIBERA_GPU_WORK_UNBOUND`, dispatch indirectly using the three `uint32_t` group counts at byte offset `indirectOffset` in `list.resources[indirect]` (`groups` is the full fallback count). If your executor does not support indirect dispatch, refuse the list with a message and record nothing.
- **Repeats (`list.repeats[0 .. repeatCount - 1]`, `LiberaGpuWorkRepeat`)**: runs `count` dispatches starting at `first` for `rounds` iterations, finishing all `count` dispatches of round `r` before round `r + 1`. In round `r`, add `r * constantsStride` bytes to each dispatch's `constants` offset (`constantsStride` is a multiple of 16, or `0` to reuse the same constants). Always place a barrier between rounds (`step` orders only within a round). Repeats are in ascending order, never overlap and never include indirect dispatches.
- **Read-backs (`list.readbacks[0 .. readbackCount - 1]`, `LiberaGpuWorkReadback`)**: copies `bytes` from the start of `list.resources[resource]` (`0` = the whole buffer) back to the CPU, which may arrive frames later. Each read-back sees everything written by the first `after` dispatches and nothing after them. Entries are in ascending order and never strictly inside a repeat (at a repeat's end, the read-back runs after all rounds). `tag` and the resource's `owner` identify the caller.
- **Refuse anything unknown**: validate the list before recording commands. If the list contains anything your executor does not support—an unknown resource `kind`, an unknown `module` or `kernel`, a `repeat`, a `readback`, an `indirect` dispatch, or `clear` on an external resource—**refuse the whole list with a message and record nothing**. Never leave an item out silently.

Executor loop in pseudocode:

```c
if (!validate(list)) return ERROR; /* refuse anything unsupported */
for (uint32_t i = 0; i < list.resourceCount; ++i) {
    LiberaGpuWorkResource r = list.resources[i];
    res[i] = (r.external != LIBERA_GPU_WORK_UNBOUND)
        ? externalResource(r.external, r.kind)
        : acquireBuffer(r.owner, r.module, r.slot, r.number, r.stride, r.count);
    if (r.clear)        clearToZero(res[i], r.stride * r.count);
    if (r.dataSize > 0) upload(res[i], list.data + r.dataOffset, r.dataSize);
}
barrier();
uint32_t d = 0, rep = 0, rb = 0;
while (d < list.dispatchCount) {
    while (rb < list.readbackCount && list.readbacks[rb].after == d)
        { LiberaGpuWorkReadback b = list.readbacks[rb++]; barrierAndReadback(res[b.resource], b); }
    uint32_t count = 1, rounds = 1, stride = 0;
    if (rep < list.repeatCount && list.repeats[rep].first == d) {
        LiberaGpuWorkRepeat p = list.repeats[rep++];
        count = p.count; rounds = p.rounds; stride = p.constantsStride;
    }
    for (uint32_t r = 0; r < rounds; ++r) {
        if (r > 0) barrier();
        for (uint32_t k = 0; k < count; ++k) {
            LiberaGpuWorkDispatch disp = list.dispatches[d + k];
            if (stageOrStepChanged(disp)) barrier();
            bind(disp.module, disp.kernel, list.bindings + disp.bindings, res);
            uploadConstants(list.data + disp.constants + r * stride, disp.constantsSize);
            if (disp.indirect != LIBERA_GPU_WORK_UNBOUND)
                dispatchIndirect(res[disp.indirect], disp.indirectOffset);
            else
                dispatch(disp.groups[0], disp.groups[1], disp.groups[2]);
        }
    }
    d += count;
}
while (rb < list.readbackCount)
    { LiberaGpuWorkReadback b = list.readbacks[rb++]; barrierAndReadback(res[b.resource], b); }
```

<details markdown="1">
<summary>All input arrays in <code>LiberaGpuWorkInputs</code></summary>

Core orders passes inside one list automatically: fluids run first (so Point Sets in the same call can read spray records), followed by particle-step work (Point Sets, installs, events clears, steps, pooled work, topologies, topology frames, topology renders, constraints, reduces, gathers), then render preparation (blends, Render Graphs, sorts, instances, material parameters, metaballs, topology surfaces, draw boxes, reach), then fake lights, and last the light grids of Fluid 3D and Procedural Textures. Use `LIBERA_GPU_WORK_ROWS_OF | graphIndex` where an input takes Render Graph rows produced earlier in the same list.

| Input field | Record type | What it runs |
| --- | --- | --- |
| `fluid3Ds`, `fluid2Ds` | `LiberaGpuWorkFluid3D`, `LiberaGpuWorkFluid2D` | Fluid start, substeps, spray, World Field / CPU / GPU grids, volume or 2D textures, stop. Check `libera_gpu_work_fluid2d_needs_step` before stepping a stationary Flow Map, and step by the delta of `libera_fluid2d_pace` or `libera_fluid3d_pace`, which keeps all fluids of a picture below one limit of work |
| `fluid3DLights` | `LiberaGpuWorkFluid3DLight` | Light grid of a lit Fluid 3D; submit when the plan `version` differs from the grid's or the smoke moved |
| `pointSets`, `installs`, `eventsClears` | `LiberaGpuWorkPointSet`, `LiberaGpuWorkInstall`, `LiberaGpuWorkEventsClear` | GPU Point Set regions from particles/topologies, copying regions into readers' World Fields, clearing recorded events |
| `steps`, `pooled` | `LiberaGpuWorkStep`, `LiberaGpuWorkPooled` | GPU particle Spawn and Update (split into `SPAWN` and `UPDATE` when Constraints sit between them), or everything the systems of the pools put off (steps, copies of the step before, mixes) in the order it happened; Core decides which of them step together |
| `topologies`, `topologyRenders`, `topologySurfaces` | `LiberaGpuWorkTopology`, `LiberaGpuWorkTopologyRender`, `LiberaGpuWorkTopologySurface` | Ribbon topology build (`libera_gpu_work_topology_sizes` gives buffer element counts), in-place ribbon Render Graph, camera-facing triangle strips |
| `topologyFrames` | `LiberaGpuWorkTopologyFrame` | Ribbon compute for CPU particles on hosts created with `LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY` |
| `constraints` | `LiberaGpuWorkConstraint` | Constraint solver passes (`BEGIN`, `LINKS`, `SOLVE`) in the order given |
| `reduces`, `gathers` | `LiberaGpuWorkFieldReduce`, `LiberaGpuWorkFieldGather` | Coarse World Field cells and Particle Field grids from GPU particles |
| `blends` | `LiberaGpuWorkBlend` | Fixed-step particle interpolation between the last two steps |
| `graphs`, `sorts`, `instances`, `parameters` | `LiberaGpuWorkGraph`, `LiberaGpuWorkSort`, `LiberaGpuWorkInstances`, `LiberaGpuWorkParameters` | Per-camera Render Graph rows, particle draw order, sprite/model instance transforms and material parameters |
| `metaballs` | `LiberaGpuWorkMetaballs` | Fused triangle surface and indirect draw arguments (`libera_metaball_tri_table`). `shape`: slot 4 of the Render Graph, 0 when it is -1 |
| `boxes`, `reaches` | `LiberaGpuWorkBox`, `LiberaGpuWorkReach` | Measured draw bounds (`libera_drawn_box_add`) and reach / longest World Offset read-backs |
| `lights` | `LiberaGpuWorkLights` | Light Renderer fake lights from GPU particles appended after CPU fake lights (`libera_fake_light_rows`) |
| `procedurals` | `LiberaGpuWorkProcedural` | A band of lines of a Procedural Texture; split long bakes into several bands, one call and one submission each, using `libera_procedural_pixel_bake_lines` |

</details>

<details markdown="1">
<summary>Shader module numbers</summary>

Numbers are only ever added at the end. Kernels, resources and constants are indexed by their position in each module's `*.shader.json` and the generated shader manifest.

| Number | Module | Purpose |
| ---: | --- | --- |
| 0 | `LIBERA_GPU_WORK_MODULE_PARTICLE_SORT` | Particle draw-order sort |
| 1 | `LIBERA_GPU_WORK_MODULE_INSTANCE_PARAMETERS` | Per-instance material parameters |
| 2 | `LIBERA_GPU_WORK_MODULE_SPRITE_INSTANCES` | Sprite instance transforms and animation |
| 3 | `LIBERA_GPU_WORK_MODULE_MODEL_INSTANCES` | Model instance transforms |
| 4 | `LIBERA_GPU_WORK_MODULE_RENDER_GRAPH` | Per-camera Render Graph evaluation |
| 5 | `LIBERA_GPU_WORK_MODULE_RENDER_GRAPH_BATCH` | Batched Render Graph evaluation |
| 6 | `LIBERA_GPU_WORK_MODULE_POINT_SET_PARTICLES` | Point Set from GPU particles |
| 7 | `LIBERA_GPU_WORK_MODULE_POINT_SET_TOPOLOGY` | Point Set from topology |
| 8 | `LIBERA_GPU_WORK_MODULE_POINT_SET_INSTALL` | Install Point Set region into World Fields |
| 9 | `LIBERA_GPU_WORK_MODULE_DRAW_BOX` | Drawn instance bounding box |
| 10 | `LIBERA_GPU_WORK_MODULE_STRIP_BOX` | Drawn ribbon strip bounding box |
| 11 | `LIBERA_GPU_WORK_MODULE_CONSTRAINT` | Constraint solver |
| 12 | `LIBERA_GPU_WORK_MODULE_FIELD_REDUCE` | World Field cells from GPU particles |
| 13 | `LIBERA_GPU_WORK_MODULE_FIELD_GATHER` | Particle Field grid from GPU particles |
| 14 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY` | Ribbon topology build |
| 15 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY_CUSTOM` | Custom topology rule graph |
| 16 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY_INTERPOLATE` | Topology curve subdivision |
| 17 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY_RENDER` | Ribbon Render Graph evaluation |
| 18 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY_SURFACE` | Camera-facing ribbon triangles |
| 19 | `LIBERA_GPU_WORK_MODULE_METABALL` | GPU metaball surface |
| 20 | `LIBERA_GPU_WORK_MODULE_PARTICLE_BLEND` | Fixed-step particle interpolation |
| 21 | `LIBERA_GPU_WORK_MODULE_REACH` | Instance reach and longest World Offset |
| 22 | `LIBERA_GPU_WORK_MODULE_PARTICLES` | GPU particle interpreter (`GpuParticle`) |
| 24 | `LIBERA_GPU_WORK_MODULE_FAKE_LIGHT_ROWS` | GPU fake light rows |
| 25 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY_JOINED` | Ribbon topology links with a Min Distance or a Join Group; only such a topology asks for it |
| 32 | `LIBERA_GPU_WORK_MODULE_FLUID3D` | Fluid 3D simulation |
| 33 | `LIBERA_GPU_WORK_MODULE_FLUID3D_SURFACE_EVENTS` | Fluid 3D spray and surface events |
| 34 | `LIBERA_GPU_WORK_MODULE_FLUID3D_VOLUME_TEXTURE` | Fluid 3D volume textures |
| 35 | `LIBERA_GPU_WORK_MODULE_FLUID2D` | Fluid 2D simulation and Flow Maps |
| 36 | `LIBERA_GPU_WORK_MODULE_FLUID3D_LIGHT` | Fluid 3D light grid |
| 37 | `LIBERA_GPU_WORK_MODULE_PROCEDURAL` | Procedural Texture band bake |

</details>

### Connect GPU features {#gpu-features}

Enable GPU features one by one on top of your executor:

- **Read the scope's GPU payload.** Each scope holds its GPU data in one payload, `LIBERA_SPAWNABLE_GPU`. Pass it together with the scope's binary render configuration to:
  ```c
  libera_gpu_payload_read(gpu, gpuBytes, render, renderBytes, level, &payload, message, sizeof message);
  ```
  (C++ `readGpuPayload`). Core validates and returns every program's kernel packets, which kernels read Scene Depth (`sceneDepthStages`), renderers (Render Graph packets, targets and bounds), topology draws and fluids. Pass the active Feature Level: a renderer disabled at that level stays as a sprite that no tier draws, because its particles keep running. Packages store GPU operators by full name (`libera.nodes.gpu/Add`); Core resolves them to interpreter opcodes once at load and refuses a package built for another instruction table (naming the node pack in the error). Always build shaders and Core from the same release. See `docs/gpu-backends.md` for phases (Admit, Advance, Submit, Retire), lifetimes and canonical fixtures, and `PackageGpuRenderer::advance` in the Godot reference implementation for the shortest complete example.
- **GPU particle buffers.** GPU particles do not compile a shader per effect; every program runs in one interpreter shader (`GpuParticle`, 64 threads per group). A GPU particle has **32 to 512 bytes**, with its custom attributes stored inside it. `LiberaGpuProgramInfo.particleLayout` states which 16-byte rows it has, and `libera_gpu_particle_storage_bytes` gives the buffer sizes to allocate. Copies of events always have **64 bytes**. Alongside particle buffers, allocate registers, instruction packets, the World Field data block (`worldFieldGpuData`, which also carries Point Sets), field mappings, and the Scene Depth texture for programs that read Scene Depth.
- **Fluid 2D, Flow Maps and Procedural Materials.** A Flow Map Field arrives as a stationary Fluid 2D (model 4) with its texture path: fill its grid once per reader. Particles read fluids and Flow Maps from the World Field data block like any other Field. A Procedural Material can [read a fluid](fluid.md#bend-a-picture): `LiberaProceduralResource.textureOutputs` states what feeds each texture slot (`0` is a Procedural Texture; `LIBERA_GPU_OUTPUT_DYE` and `LIBERA_GPU_OUTPUT_FIELD` are the live textures of the Fluid 2D named by `textureProducers`). Bind them after the fluid's step of the frame, using a signed float format for the field; the shader handles orientation itself. While the fluid is off or has no texture yet, bind a black, transparent texture (still air): draws reading the dye may be skipped, while draws reading only the field must still run.
- **Lit Fluid 3D.** A Fluid 3D can [take scene lighting](fluid.md#light). Pass your main directional light and the fluid box matrix to `libera_fluid3d_light` (`updateFluid3DLight` in C++) once per frame per lit fluid. Core returns the plan (all constants, light grid size and `version`). Keep the plan with the fluid, and submit a `LiberaGpuWorkFluid3DLight` entry in `inputs.fluid3DLights` (module 36, `Fluid3DLight`) whenever `version` differs from the one the grid was made from, or when the smoke moved.
- **Procedural Textures.** Submit a `LiberaGpuWorkProcedural` entry in `inputs.procedurals` (module 37, `Procedural`) to bake a band of lines of a Procedural Texture. Split a long bake into several bands—one `libera_gpu_work_make` call and one GPU submission per band—using `libera_procedural_pixel_bake_lines`.

#### GPU Field sources and fluid grids {#gpu-fields}

GPU particles and fluids can feed Fields and Point Sets that the CPU reads. Core decides when that is needed, records it into your lists, decodes the bytes and hands them to the effect. You copy the buffers and give the bytes back (`Readbacks.h`; in C++ `LbGpuSource.h`).

<details markdown="1">
<summary>Sources, read-backs by tag and GPU fluid grids</summary>

- **Create.** Call `libera_gpu_source_create` with the system or fluid, once for each source that the package describes: its Field source, each Particle Field, its fluid grid and each Point Set. Pass the container and instance that play it, so that Fields inside [Effect nodes](groups.md#effect-nodes) know whose source it is. Release the source with the system.
- **Every frame.** After the advance, call `libera_gpu_source_place` with the matrix from simulation or domain space to effect world, then `libera_spawnable_host_publish_gpu_sources` once. Then put the source into the entry of its list (`LiberaGpuWorkFieldReduce`, `LiberaGpuWorkFieldGather`, `LiberaGpuWorkPointSet`, or the fluid's `gridSource` and its cells). While nobody reads it, the list stays empty.
- **Give the bytes back.** Each entry of `list.readbacks` has a `tag`. When the copy arrives, call `libera_effect_world_give(world, tag, bytes, size)` from any thread. Pass `NULL` when the copy was lost or the list was not run. It is safe when the effect has already ended.
- **Restart.** Call `libera_gpu_source_forget` when a system begins anew. Core does this by itself for a system that quality or the game stops.
- **GPU fluid grids.** For GPU readers, keep the grid on the GPU. `libera_gpu_source_state` returns its ID (`grid`) and who reads the fluid (`readers`). Reader blocks list needed grids (`libera_world_field_fluid_grids` / `world_field_pack::fluidGrid`) and require a buffer of `blockWords`. After stepping the frame's fluids, call `libera_world_field_place_fluid_grid` (`placeFluidGrid`) with the copied grid's matrix, upload the words, and copy the grid into place. When `otherEffect` is set or the reader is a fluid, copy the previous frame's grid so effect order never matters (`gpu::FluidGridShare` in `LbFluidGridShare.h` manages this table in C++).
- **Your own read-backs.** For rows of which you make engine objects, such as decals and lights, `libera_readback_*` keeps at most three copies on their way and returns the newest one once.

</details>

#### CPU particle topologies on compute {#topology-backend}

A host created with `LiberaSpawnableHostOptions::topologyBackend = LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY` (C++ `SpawnableHostOptions::topologyBackend`) builds CPU particle topologies on the GPU through your executor instead of the CPU. Give each ribbon adapter a `LiberaTopologyComputeExecutor` via `libera_ribbon_adapter_set_topology_compute` (`Renderer.h`), Core calls it inside the adapter's update with a `LiberaTopologyComputeFrame`. Submit that frame through `LiberaGpuWorkInputs.topologyFrames` (`LiberaGpuWorkTopologyFrame`), wait for the result, and return the Counters and used Points in `LiberaTopologyComputeReadback` before the call ends. Core builds the strips from them. Without an executor, or when it fails, Core falls back to the CPU; `libera_ribbon_adapter_topology_status` (`libera_topology_fallback_name`) reports which backend ran and why.

## Stage 3: tools {#stage-3}

Everything in Stage 3 is optional and runs in editor or development builds only. An adapter that only plays exported `.lfxp` files is complete without it.

### Live preview {#live-preview}

The editor previews effects in a running engine over a local, authenticated WebSocket link (an invitation with a TLS fingerprint; on Windows the editor is discovered through a named pipe). Your engine sends a hello naming its engine `id`, active `renderer` and capabilities, then receives compiled packages and scene commands.

Link the separate library `liberafx_live_preview` (`liberafx/LivePreview.h`) in editor and development builds only. Give it a callback table, call `libera_live_preview_tick` once a frame, and never block:

1. **Supply your engine's TLS socket**: provide `open`, `send` and `close` callbacks, and call `libera_live_preview_socket_opened`, `_socket_received` and `_socket_closed` from any thread. Use TLS 1.2 or later and follow no redirects.
2. **Verify the editor during the TLS handshake**: pass the editor's certificate to `libera_live_preview_check_certificate`. Only the invited editor yields the access token for the `X-LiberaFx-Preview-Token` header; terminate the handshake for any other certificate. If your socket cannot expose the peer certificate during handshake, set `LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE`: `open` receives the verified certificate text and must trust only that certificate.
3. **Connect**: call `libera_live_preview_discover` on Windows to find a local editor, or `libera_live_preview_connect_invitation` with a pasted invitation.
4. **Play and reply**: handle `acceptPackage`, `setPlayback` and `applyParameters` (frame order and resync requests are handled by the library), and return state through `readValues`, `readStatistics` and `libera_live_preview_send`.

A dropped connection retries five times—after 1, 2, 4, 8 and 16 seconds—to the same editor with all checks repeated, and never after `libera_live_preview_disconnect`. A hung editor that keeps its socket open waits and resumes without reconnecting.

<details markdown="1">
<summary>Protocol details and preview motion</summary>

The Godot script `liberafx_live_preview.gd` is the smallest client to read if you inspect the raw messages.

- **Sequence and resync**: package frames form one sequence. Each Playback frame builds on the previous frame; Core's sequence cursor (`libera_preview_*`) flags gaps as a resync, after which a manual client sends `{"type":"resync"}` once and waits for a fresh Program.
- **Control frames**: Editor Send, `preview_motion`, `preview_quality` and `preview_reset` carry sequence `0` outside the package sequence (do not record them as the last frame) and hold at most 32 KiB of JSON.
- **`preview_quality`**: carries `tier` (`0` Low … `4` Cinematic, `-1` engine setting) before the Program it applies to; keep it, apply when that Program starts, and clear it on disconnect.
- **`preview_motion`**: places 1 to 64 preview instances ([preview motion](editor-reference.md#preview-motion)). `matrices` is a flat array of 16 numbers per instance—row-major, column-vector owner matrices in effect space and metres (last row `0 0 0 1`, values within `±1000`). Convert each with Core's Transform coordinate conversion and apply in the owner's frame. Instance `0` is the previewed effect; additional instances play the same package at the same time. Advance all of them together in one `libera_effect_world_advance` call of the same effect world so they share World Fields. When the count changes, restart every instance together and catch up; `preview_reset` removes the extra instances.

</details>

### Live Game {#live-game}

**Live Game** sends an edited effect directly to a running development build of your game so you can tune it against real lighting, post-processing and scenes. Core owns the entire protocol—sessions, slots, generations, bounded request queues, completions, byte budgets, replacement rules and the isolated local spool folder (`endpoint.json`, `request.json`, `response.json`; no network port). Your engine only creates and counts playbacks:

- **C++** (`liberafx/engine/Live/LbLiveGame.h`): implement `host::LiveGameEngine` (`create` a hidden playback from package bytes, `commit` shows it) and `host::LiveGamePlayback` (`naturalEnd`, `finished`, `renderCount`, `clearDebugDraw`), then call `LiveGameEndpoint::open(root, "<engine>", session, processId)` once and `pump(engine)` every frame.
- **C ABI** (`liberafx/Live.h`): fill `LiberaLiveGameEngine` and use `libera_live_game_create`, `libera_live_game_endpoint_open` and `libera_live_game_endpoint_pump`. Core invokes callbacks only during `process`, `pump` and shutdown, on the owner thread, never under a lock.

Enable Live Game only in development builds after an explicit opt-in, using an existing private absolute folder. See `docs/design/live-game-sessions.md` for trust boundaries and `src/Live/LiberaFxGodotLiveGame.cpp` in the Godot reference implementation for the shortest engine side.

#### Asset overrides {#asset-overrides}

The Live Game endpoint also supports **Transfer**, which sends the open asset so the running game overrides that asset until exit or revocation. New plays of the asset use the transferred package; already-playing effects and game code are untouched. Core holds the process-wide, thread-safe registry (at most 64 overrides, 16 MiB each, 256 MiB total), validates every transfer like any `.lfxp` (including target engine and referenced assets), and handles `asset-override`, `asset-revoke` and `asset-revoke-all`.

Add three hooks in development builds only (shipping builds skip all three):

1. **Check for an override before creating a host or prewarming/pooling**: in C++, call `host::processAssetOverrides().find(bytes, count)` (keep the `shared_ptr` while reading); in C ABI, call `libera_asset_override_copy_for_package(bytes, count, destination, capacity, &size)` (`Package.h`; `LIBERA_NODE_NOT_FOUND` means play the original bytes).
2. **Answer missing-asset checks**: implement `LiveGameEngine::hasAsset(kind, identity)` (C ABI: `hasAsset` at the end of `LiberaLiveGameEngine`; tables without it accept everything) using your renderer's lookup. Returning false refuses the transfer with a message naming the asset; assets themselves are never transferred.
3. **Show an active-override marker**: while `processAssetOverrides().size()` (C ABI `libera_asset_override_count`) is non-zero, display an on-screen indicator (`revision()` changes on every transfer or revoke).

The minimal adapter's `--asset-override` mode (`AssetOverride.log`) demonstrates a host before transfer, after transfer and after revoke.

<details markdown="1">
<summary>How the Godot and Unity reference implementations wire asset overrides</summary>

- **Godot** (`src/Live/LiberaFxGodotAssetOverride.cpp`, only in the library for the editor and debug exports; in the library for release exports `LiberaFxGodotNoDevelopment.cpp` plays the asset's own bytes): `LiberaFxEffect.play`, `prewarm` and `LiberaFxFluidPool.prewarm` load override bytes. `LiberaLiveGameEndpoint` resolves `hasAsset` through its `resource_bindings`, any scene `LiberaFxEffect` bindings, and matching `res://` resources. A scene-root node displays the marker and logs changes; `Tests/live_game_asset_override_smoke.gd` tests it through the real endpoint.
- **Unity** (`Runtime/Live/LiberaFxAssetOverride.cs`, C ABI only; its assembly `LiberaFx.Unity.Live` is in the editor and in Development Builds, and fills `LiberaFxDevelopment` of the runtime): `LiberaFxEffect.Play`, `Prewarm` and `LiberaFxFluidPool.Prewarm` load override bytes. `hasAsset` checks endpoint bindings, loaded effect assets' resolved bindings and overrides, loaded binding assets, and (in the editor) the importer's lookup; `Play` adds newly referenced assets to bindings. An on-screen label persists across scene loads and logs changes; `LiberaFxAssetOverrideVerification` tests it through the real endpoint.

</details>

## Verify your adapter {#verify}

- **Native tests**: run `ctest` on your compiler and platform, and call `libera_math_determinism_check` in a build test.
- **Minimal adapter logs**: with `LIBERAFX_RUNTIME_FIXTURE_ROOT` set, `ctest` plays fixtures through `liberafx_minimal_adapter` and compares output with `Core/examples/MinimalAdapter/expected/*.log`. Log the same values from your adapter to compare; after an intentional change, update expected logs with `CompareLog.cmake -DUPDATE=1`.
- **Fixtures**: `Tests/Program.cs` generates packages for every feature (`--spawnable-adapter-fixtures`, `--cpu-particle-fixture`, `--draw-order-fixtures`, `--bounds-fixtures`, `--point-set-fixtures`, `--render-target-fixtures` and more). The three reference implementations run the same fixtures against the same expectations.
- **GPU canonical tests**: `Converter/Gpu.Tests` defines the exact output expected from the interpreter.
- **Feature checklist**: `Tools/test-features.json` maps every feature to the tests covering it across the reference implementations.

A practical bring-up order: Core tests → play a CPU sprite fixture → owner matrix and coordinates → Game I/O and events → sorting and bounds → models and ribbons → engine meshes → shaders → GPU work executor → GPU particles, fluids and procedural textures → live preview and Live Game.

## What stays in the adapter {#known-gaps}

Core holds every engine-neutral rule—binary render descriptions, procedural resources, GPU payloads, frame flow, GPU work planning, ribbons, fluids, Render View rules, sprite timelines, live preview, Live Game and debug hooks—and every part is reachable through the C ABI alone.

Only your engine's own work stays in the adapter:

- **Finding assets**: resolving opaque identity strings into your engine's materials, meshes and textures.
- **Reading the scene's depth**: capturing the depth buffer for GPU Scene Depth and reading back a small copy for CPU collision.
- **Copying results into your engine's buffers and textures**: running the GPU work executor (and fluid grid pool allocate/destroy callbacks) and placing GPU or CPU results into your vertex buffers, instance buffers and textures.
- **Submitting draws with your engine's materials**: issuing draw calls, full-screen passes and post-process passes on your renderer.
- **Your sorter and culler**: passing Core's draw order keys, per-view rules and bounds (`FrameInputs`, `LbDrawPlacement.h`, `LbRenderViews.h`, `LbDrawVisibility.h`) to your engine's sorter and culler.

For Core contributors: the Unreal Engine build compiles Core through per-file wrappers. After adding, renaming or removing a Core `.cpp`, run `python Tools/Write-CoreWrappers.py`, which writes the wrappers, and build with `-DLIBERAFX_CXX_STANDARD=20` to catch C++20-only issues early.
