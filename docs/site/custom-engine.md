---
title: Integrate into your own engine
---

[Documentation home](index.md) · [SDK and runtime reference](engine-integration.md) · [Engine differences](engine-differences.md)

# Integrate into your own engine

> **Audience:** engine programmers who want LIBERA FX effects in an in-house or other engine that has no ready-made adapter. This page assumes you know your engine's renderer, asset pipeline and job system.

LIBERA FX ships adapters for Unreal Engine, Unity and Godot, but none of them is special. All three sit on the same portable runtime, **Core**: a C++17 library without engine, JSON or third-party dependencies. Core simulates, evaluates every graph and Render Graph, and owns the package format. An adapter is **glue**: it feeds Core the engine's inputs (time, owner transform, cameras, meshes), turns Core's outputs into draw calls, and connects assets. This page is the map for writing that glue for a fourth engine.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## What Core does and what you write

| Core (portable, shared) | Your adapter (per engine) |
| --- | --- |
| Loading `.lfxp` packages (`loadSpawnablePackage`) | Reading the file through your asset system |
| Signals, lifecycle, Spawnable Groups, Game I/O | Calling `advance` once a frame; forwarding game values and signals |
| CPU particles, Fields, Topology, Point Sets, Fluids (CPU side) | Publishing engine data Core cannot see: owner matrix, cameras, meshes, skins, splines |
| Render Graph evaluation (per renderer × view × particle) | Building vertex/instance buffers and submitting draws |
| Draw order keys, per-view rules, unseen-draw skipping (`LbRenderViews.h`, `LbDrawVisibility.h`) | Sorting and culling with your scene's bounds |
| Shader modules in a portable language (`.lsl`, Shader SDK) | A shader backend that emits your shading language, or use of an existing output |
| GPU particle program packets (one interpreter shader) | GPU buffers, dispatches and synchronisation on your RHI |

Rule of thumb: when you are about to write *logic* in the adapter (a formula, a rule about which particle is drawn, an evaluation order), look for it in Core first. [What stays in the adapter](#known-gaps) lists the engine work that is left to you.

## Step 0: choose the API

Core has two public surfaces:

- **C++** (`Core/include/liberafx/engine/`, in the same feature folders as Core's sources): `Host/LbSpawnableHost.h`, `Package/LbSpawnablePackage.h`, `Renderer/LbRenderGraph.h`, `Particles/LbCpuParticles.h`, `Renderer/LbRenderViews.h` and the other helpers there. The Unreal and Godot adapters use it. Choose it when your engine is C++ and compiles Core in; these headers may change between versions.
- **C ABI** (`liberafx/LiberaFX.h`, which includes every entry below; include only the entries you use if you prefer), exported by the shared library `liberafx_native`. The Unity adapter uses only this. Choose it for a managed or scripting host, or when you need a stable binary boundary. Every call returns a `LiberaResult`; handles are opaque 64-bit values; check `libera_abi_version` at startup.

The C ABI covers the spawnable host, Game I/O, events, CPU particle readback, Point Set inputs, Fields, the Render Graph, sprite and ribbon helpers, post process and statistics. Since #139 it also covers what used to be C++ only. Its declarations are split by feature into entries under `liberafx/`; each compiles alone as C99 and includes the entries it needs:

| Entry | What it gives a C ABI adapter |
|---|---|
| `Base.h` | the export and calling macros, handles, result codes (`LIBERA_OK` …), values (`LiberaValue`) and `libera_abi_version` |
| `Package.h` | reading packages, bundles and libraries (`libera_package_read_info` …), asset overrides (`libera_asset_override_*`) and platform profiles (`.lfxprofile`, `libera_runtime_profile_*`) |
| `Playback.h` | the spawnable host and its pool, effect worlds, time, quality, fixed steps, finishing, events, templates, budgets; the prepared playback cache (`libera_prepared_cache_*`, including compatible acquires), effect world options with your engine's job system (`libera_effect_world_create_ex`, stats) and every host option (`LiberaSpawnableHostOptions`, `libera_spawnable_host_create_ex`); applying a platform profile to a host or world |
| `Player.h` | the playback of a running game: start, stop, restart, finish, pause and errors, the frame of all effects, and the order of the events ([below](#playback)) |
| `GameIo.h` | Game I/O properties and signals, frame inputs (`libera_frame_inputs_*`) and game tags |
| `GlobalGameIo.h` | the values and Signals all effects share ([below](#global-game-io)) |
| `Particles.h` | CPU particle counts, reads, timings and events |
| `PointSets.h` | Point Set inputs (meshes, skins, morphs, curves, points, textures), shared Point Sets and GPU Point Sets |
| `Fields.h` | World Fields, external shapes and field queries, GPU, fluid and particle field sources, the settings, light and draw of Fluid 2D / 3D, the Fluid Field grid and the fluid grid pool (the step itself is in `GpuWork.h`) |
| `Constraints.h` | the constraint data of a GPU program |
| `Collision.h` | the scene depth CPU particles collide with |
| `Renderer.h` | drawing: includes every part below (one file per renderer under `liberafx/renderer/`; a new renderer is a new file there) |
| `renderer/RenderGraph.h` | the Render Graph and the draw order of particles (sorting) |
| `renderer/Draw.h` | what every renderer shares: draw descriptions, LOD and levels, visibility, Render View rules (names, camera lists, stereo centre, same view), draw bounds, post process entries |
| `renderer/Sprite.h` | sprites, sprite animation sampling (`libera_particle_sprite_animation_*`, including the material flipbook channels) and CPU sprites on your GPU sprite path (#151: `libera_render_description_draw_cpu_sprite_gpu`, `libera_cpu_sprite_gpu_pack`, the Auto bounds helpers) |
| `renderer/Procedural.h` | procedural models and pixels and their constant identity (`libera_render_description_procedural*`, `libera_procedural_adapter_*`), geometry plans, particle material values |
| `renderer/Metaball.h` | metaball meshes |
| `renderer/VertexAnimation.h` | models that move from a texture: the file and its frames |
| `renderer/Ribbon.h` | ribbons (`libera_ribbon_*`; `libera_ribbon_adapter_*` builds ribbon geometry from a draw description and a host, and after an update `libera_ribbon_adapter_build_view` builds the strip again for each further camera, up to 15, when the draw's `viewDependent` is not 0; for a ribbon that no camera sees, `libera_ribbon_adapter_set_build_mesh` leaves the strip out and `libera_ribbon_adapter_build_pending` builds it in the same frame after all; `libera_ribbon_adapter_set_surface_normals` and `libera_ribbon_adapter_surface_normals` give a normal for each vertex, for a material that reads it; `libera_ribbon_adapter_camera` places your camera in the ribbon's space, `libera_ribbon_adapter_decide_strip` says whether an update needs a new strip, and `libera_ribbon_adapter_write_strip` writes the finished vertices, indices and box straight into your own buffers) and ribbons along topology (`libera_ribbon_topology_*`, `LiberaTopologyComputeExecutor`) |
| `renderer/Decal.h` | the boxes of decals from the Render Graph's rows of CPU or GPU particles (`libera_decal_boxes`): you place one decal of your engine in each |
| `renderer/Project.h` | a project's own renderer: one frame of a draw of kind `LIBERA_DRAW_PROJECT` as arrays in your axes and units (`libera_renderer_frame_*`), and the renderers that game code registers by name (`libera_renderers_register`, `libera_renderers_find`) |
| `Gpu.h` | GPU payloads, batches, the GPU particle layout and pure GPU operations |
| `GpuWork.h` | The GPU work of a frame as one list: buffers, dispatches and constants for your executor (today Render Graphs, the sort, sprite and model instances, material parameters, metaballs, the mix of particles between two steps, what is measured of a draw, Point Set sources, constraints, Field sources, the strips of ribbons, and the whole step of a Fluid 2D or 3D: start, substeps, spray, the grids for its readers, stop) |
| `Vm.h` | programs, instances and generators below the spawnable host, and Core's own values for tools: one VM operation by number (`libera_vm_operation_info`, `libera_vm_evaluate`) and a stateless built-in node (`libera_builtin_node_evaluate`) |
| `Math.h` | coordinate bases (`libera_coordinate_convert`), an authored F-Curve at given times (`libera_curve_sample`) and with its weighted segments split as packages hold it (`libera_curve_expand_weighted`), the shared random rule (`libera_random_*`) and the determinism check (`libera_math_determinism_check`): call it once in a test of your build. Core's CPU results are bit-identical on every platform only without fast-math and without fused multiply-add; a mismatch means your compiler flags differ from those in `Core/CMakeLists.txt` |
| `CustomNodes.h` | runtime custom node registration (`libera_custom_nodes_register`). Custom node ABI v2: values are `float`; each port has a type (`LiberaVmType`: Float to Float4, Int32, Matrix3x3/3x4/4x4, a matrix is one row-major value), up to 16 inputs and 8 outputs, located by `inputSlots` / `outputSlots`; an optional `functionBatch` entry takes SoA columns. The field `time` is what the node **Time** gives where the custom node stands: the seconds of the effect or Spawnable instance, also in a particle stage (up to 2026.12.583 it was the particle's age there; take the age as an input, from **Particle Age**). `lanes` + `parallelFor` + `parallelForUser`, or `workerThreads`, give a host advancing on its own the game's threads for one large CPU particle system's Update (see [Threads](#threads)) |
| `Statistics.h` | counters, limits, cost timings and profiling markers |
| `Live.h` | Live Game, the live preview protocol (frames, sequence cursor, dispatch to your callbacks, preview clock, invitations, live restart check: `libera_preview_*`) and execution debug hooks on every platform |
| `LivePreview.h` | the whole live preview: find the editor, check it, connect, receive (`libera_live_preview_*`). Not in `LiberaFX.h` and not in `liberafx_native`: a library of its own, `liberafx_live_preview`, for your editor and your development builds. A shipped game does not link it |

## Step 1: build Core

There are three ways. In none of them do you set a definition.

| Way | Choose it when | You link |
| --- | --- | --- |
| [The DLL](#build-dll) | your host is a managed or scripting language, or you want to replace Core without building your engine | `liberafx_native` |
| [Static, with CMake](#build-static) | your engine is built with CMake | `liberafx_static` |
| [The sources in your project](#build-sources) | your engine has a build system of its own, for example a Visual Studio solution | nothing: Core is a part of your module |

### The DLL {#build-dll}

```sh
cmake -S Core -B build
cmake --build build --config Release --target liberafx_native
```

Include path `Core/include`. On Windows, link `build/Release/liberafx_native.lib` and put `liberafx_native.dll` beside your program. It has the C interface only.

### The DLL in C# {#csharp}

You do not write `DllImport` lines yourself. Copy one file into your project,
`Plugins/Unity/Runtime/Interop/LiberaNative.generated.cs`: it has every function, record and enum of the C interface, is generated from the headers
and uses nothing of Unity. It needs C# 9 and `AllowUnsafeBlocks`. Take the file and the library from the same version.

```csharp
fixed (byte* bytes = package)
    LiberaNative.libera_spawnable_host_create(bytes, (ulong)package.Length, 0, 0, 128, 10000, out var host);
```

The names are those of the headers, with `Native` for `Libera` in front of a type, so the comments in the headers are its manual. A call copies and allocates
nothing. `Samples/OwnEngine.CSharp` is a console program that plays an effect with it. Define `LIBERA_NATIVE_INTERNAL` when the library is linked
into your program, as on iOS.

### Static, with CMake {#build-static}

```cmake
set(LIBERAFX_BUILD_INTEROP OFF)   # leaves out the DLL
add_subdirectory(<path>/Core liberafx)
target_link_libraries(my_engine PRIVATE liberafx_static)
```

Your project needs the languages C and CXX. `liberafx_static` holds all of Core: the C++ classes and the C interface.

### The sources in your project {#build-sources}

Add every `.cpp` file below `Core/Source`, except `Gpu/LbInteropGpuReference.cpp`: it needs a file that CMake makes, and has one function for tools (`libera_gpu_pure_operation`). Then set:

| | Visual Studio | GCC, Clang |
| --- | --- | --- |
| Include path | `Core/include` | `Core/include` |
| Language | `/std:c++17` or later, `/EHsc`, `/utf-8` | `-std=c++17` or later |
| Floating point | `/fp:precise`, the default | `-ffp-contract=off -fno-fast-math` |
| Link | `advapi32.lib` | threads |

With fast floating point, effects would look different on different computers. In Visual Studio, `/fp:fast` stops the build with a message.

When your own **shared** module contains Core and has to export its C functions, define `LIBERA_INTEROP_API` as your export macro for the whole module. The Unreal plugin does this. `LIBERA_INTEROP_BUILD` is only for building `liberafx_native`.

### Check the build

```c
#include <liberafx/LiberaFX.h>
#include <stdio.h>
int main(void) { printf("%u\n", (unsigned)libera_abi_version()); return 0; }
```

If this links and prints a number, the way you chose works. On a new compiler or platform, run Core's own tests next. They need no engine:

```sh
cmake -S Core -B build -DLIBERAFX_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release
```

Other options for CMake: `LIBERAFX_PROJECT_NODE_SOURCES` (your project's C++ nodes), `LIBERAFX_BUILD_BENCHMARKS`, `LIBERAFX_MATH_FORCE_SCALAR` (no SIMD, for unusual targets) and `LIBERAFX_CXX_STANDARD` (`17`, or `20` to build Core as C++20).

## Step 2: register the engine in the editor {#engine-definition}

The editor learns about engines from JSON files. The built-in ones are `Assets/Engines/unreal.json`, `unity.json` and `godot.json`; add yours to `%LOCALAPPDATA%\LiberaFx\Engines\` (or `<LIBERAFX_DATA_ROOT>\LiberaFx\Engines\`):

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

- `id` is the engine name your adapter reports when it connects (see [Live preview](#live-preview)).
- `fileSuffix` names exported packages: `Fire.myengine.lfxp`. A package records its target engine; your importer should refuse packages made for another engine, as the three built-in importers do. Read it with `libera_package_read_info` (`Package.h`: target engine, package version, template and Game I/O port counts, flags such as `LIBERA_PACKAGE_AUTO_DESTROY_WHEN_IDLE` and `LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE`, which says the root stays alive while its emission can continue) or, in C++, from `loadSpawnablePackage`'s `targetEngine`; do not parse the header yourself. `libera_package_read_needs` (`readPackageNeeds` in C++) says what a package needs of a renderer, such as a depth texture or decals: compare it with the project's settings at the import, and warn.
- `binding` is `path` (assets are referenced by a path string, with `pathPrefix`) or `engine` (the engine resolves an opaque identity).
- `coordinates` (required) is your engine's space, the one place it is written. `axes` names the engine axis that the effect's X (right), Y (up) and Z (forward) become: 1, 2 or 3 for your X, Y, Z, negative to flip, each once. `unitsPerMetre` is how many of your units one metre is (1e-9 to 1e9). The example is a Z-up, left-handed engine in centimetres: effect up is your +Z and effect forward your −Y. The editor refuses a broken basis, works out the handedness and shows it (`libera_target_engines`), and converts the Engine Meshes your adapter sends with it; your `asset_mesh` replies may then leave out `axes` and `unitsPerMetre`. If a reply does name them and they differ, the editor uses the reply's values for that mesh and writes a warning to its log. At run time, give Core the same values with `setCoordinateBasis` (Step 3); a game with its own space may set others there ([Units](engine-differences.md#units)).
- `renderers` (required, at least one) names the renderers of your engine and what each can draw. See [below](#renderers).
- `preview` (optional) is how [live preview](#live-preview) reaches your engine: `capability` is the hello capability that asks for package preview; `framing` is `package` (each Program frame is the package) or `packageWithBindings` (`LFXU`, then the resource bindings JSON, then the package); `signalControl` names the Editor Send control message; `projectResources: false` says your engine cannot resolve project-scoped resources; `parameterDeltaCapability` limits parameter deltas to clients that also announce it. Without it, the editor sends your engine no packages.

### Renderers {#renderers}

Name the renderers that a game can use with your engine. For most engines Deferred and Forward are enough; Forward+ counts as Forward. If your engine has only one, or one of another name, list just that.

- `id` is what projects and effects save, so keep it. `name` is shown behind the engine's name. `engineName` is your engine's own name of it.
- `featureLevel` is required: 3 (full), 2 (reduced) or 1 (minimal). This Feature Level is LIBERA FX's own scale, not the feature level of your engine or of Direct3D. It groups renderers for the project, which can choose another one; it does not say what a renderer can draw.
- `usual: true` on one renderer: a new project starts with it checked. `note`: a sentence shown beside it in the settings. Both are optional.
- `features` says what the renderer does with each feature. A feature that you leave out is unknown, so a short file claims nothing. The features: `cpuSprites`, `cpuModels`, `cpuRibbons`, `cpuMetaballs`, `gpuParticles`, `gpuSurfaceMaterials`, `fluids`, `stillTextures`, `movingTextures`, `proceduralMaterials`, `openOpacity`, `depthFade`, `decals`, `decalFluidTextures`, `sceneDepth`, `postProcess`, `renderTargets`, `renderTargetModels`, `distortion`. The table on the [engine differences](engine-differences.md#renderers) page shows what they mean.
- `is`: `yes`, `limited`, `no` or `unknown`. `from`: `run` when you have seen it in the engine, `code` when you only know it from the code. `check` can name your test for a `run`.
- `then` is required for `no`: `leftOut` when the rest of the effect plays, `effectDoesNotStart` when it does not.
- `why` is a sentence for the author: the limit, the reason or the setting that is needed.

The editor refuses a file with an unknown feature or field and names it.

Packages are made with the editor's export or the converter ([Batch conversion](batch-conversion.md)). Effects reference engine assets (materials, meshes, textures) by **identity strings** the package keeps opaque; your adapter resolves them. See `docs/design/engine-resources.md` and `docs/asset-references.md` in the repository.

## Step 3: play an effect

The minimum: load the package, create a host, advance it every frame.

**Start from the minimal adapter.** `Core/examples/MinimalAdapter/MinimalAdapter.c` plays an exported package with no engine, in C against the C ABI only: it describes each scope's draws, procedural resources and GPU payload (`libera_render_describe`, `libera_render_description_procedural*`, `libera_gpu_payload_read`), runs the frame loop below, opens and closes scopes from the lifecycle events, and logs particle counts where an engine would fill its buffers. Build it with the native tests (`liberafx_minimal_adapter <package.lfxp> [frames] [fps]`) and replace each logged step with your engine's code.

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

With the C ABI the same is `libera_spawnable_host_create(bytes, size, maxActivePerTemplate, memoryBudgetBytes, eventCapacity, instructionBudget, &host)` and `libera_spawnable_host_advance(host, time, delta)`.

The memory budget is per Spawnable template (4 MiB by default). It pays for the instance slots, usually 1 to 3 KiB each (the effect's values plus its inputs). Slots are added as instances need them, as many again as there are (1, 2, 4, 8, ...), so the memory in use can be up to twice what the live instances need; the budget and `maxActivePerTemplate` still cap it. The event queues start small and grow as needed, so `eventCapacity` takes no memory by itself: it is the number of unread events at which `advance` asks the game to read them. A spawn past either limit is left out and counted, and the effect goes on: `libera_spawnable_host_counters` has the counts, `libera_spawnable_host_instance_limit_report` the group that left out the most, and `libera_spawnable_host_copy_group_name` its name with its owners ("Rocket / Burst").

### Many effects: let Core keep the plays {#playback}

A game has many components that play effects. For them, use the **stage** and the **player** of `liberafx/Player.h`. Core then decides what Start, Stop, Restart, Finish, Pause and an error do, advances all effects together, and tells the game what happened, always in the same order. The Unreal, Unity and Godot plugins work this way.

| | How many | What it is |
| --- | --- | --- |
| Stage (`LiberaStageHandle`) | one for each running game | the frame of all effects, and the list of events |
| Player (`LiberaPlayerHandle`) | one for each component | the state of its play: idle, loading, playing, ending, finished or failed |

**Start.** `libera_player_play` says whether a new play needs a host. If it does, create the host, set the seed, the quality and the Input Properties, and give it to `libera_player_begin`. The player owns the host from then on, so do not release it. If the package does not load, call `libera_player_fail`. To restart, call `libera_player_stop` first.

**The frame.** Make these calls in every frame of the game, also when nothing plays or the game is paused:

| | Call | What you do |
| ---: | --- | --- |
| 1 | `libera_stage_add` | once for each component, with its seconds and its speed. Core leaves out a component that does not play or is paused |
| 2 | `libera_stage_begin_frame` | write the inputs of each player that it returns: owner, cameras, poses |
| 3 | `libera_stage_advance` | nothing. You may call it on another thread |
| 4 | `libera_stage_scopes` | make and remove what you draw for Spawnable instances, then draw |
| 5 | `libera_stage_next_event`, until there is none | call the game's handlers. A handler may start, stop and release effects |
| 6 | `libera_stage_end_frame` | nothing. Call it also when a handler threw an exception |

A player tells you of instances, Signals, properties, errors and the end only after `libera_player_set_heard`. For Gone, Hidden, Shown, Paused and Resumed, give the stage a [store for them](#state-signals).

`Core/examples/MinimalAdapter/PlaybackAdapter.c` is a whole small game in this form, with two components that start, pause, restart and finish. The tests build it as `liberafx_playback_adapter <package.lfxp>`.

You can still advance hosts yourself, as described next. Then your adapter decides all of this alone.

### The frame loop

All three adapters run the same order every frame. Keep it:

1. **Publish inputs** before advancing:
   - the owner matrix, camera views and owner discontinuities through **`FrameInputs`** (`liberafx/engine/Host/LbFrameInputs.h`; C ABI `libera_frame_inputs_*`). Each frame call `beginFrame`, give it each view's camera (`cameraViews` lists the views the package reads) and the owner's transform with the identity of what it hangs from, then `publish`. Core decides camera cuts (your engine's own cut flag, or a jump past `cameraCutDistance`), teleports, re-attachments and game-reported discontinuities, writes the `__LFX_CAMERA*` and `__LFX_DISCONTINUITY*` inputs, and writes the Owner Matrix only when the package reads it. Publishing twice in one frame writes the same values. Effects are authored in metres, X right, Y up, Z forward; tell Core your engine's signed axes and units once with `setCoordinateBasis` instead of converting yourself ([Coordinates and units](engine-integration.md#coordinates-and-units));
   - skeletal poses and morph weights for skinned Point Sets, splines and game points;
   - quality level and time scale (`setHostQuality`, `setTimeScale`);
   - the renderer in use, once before the first advance and again when it changes: `setRenderer(id)` (`libera_spawnable_host_set_renderer`), with the `id` from your engine definition, not your engine's own name for it. Core turns it into the Feature Level and stops what is off there. When the effect does not know the id, nothing is switched off; log the sentence of `rendererWarning()` (`libera_spawnable_host_copy_renderer_warning`) once per effect. In the hello of the live preview send the same id as `renderer`;
   - the seed of the play, once before the first advance (`setSeed`, C ABI `libera_spawnable_host_set_seed`). At the Play call ask `libera_package_seed_source` where it comes from: `LIBERA_SEED_FIXED`: set none, the effect has its own; `LIBERA_SEED_SHARED`: the next `libera_random_play_seed(gameSeed, counter++)` of your game, which starts with `libera_random_initial_game_seed()`; `LIBERA_SEED_TRULY_RANDOM`: `libera_random_truly_random_seed`. A seed that the game sets on the placed effect wins ([the seeds of the game](time-and-determinism.md#game-seed)). `instanceSeed()` (`libera_spawnable_host_instance_seed`) returns the seed in use. Give it to the root's GPU programs as their `EmitterSeed`, and give each spawned instance's GPU programs the `seed` of its Spawn event, so GPU particles draw what CPU particles draw. A particle system can have a setting of its own: pass each of these seeds through `systemSeed(nodeId, seed)` (`libera_spawnable_host_system_seed`) first, with the node id of the program. When `libera_package_seed_source` says `takesTrulyRandom`, draw one `libera_random_truly_random_seed` for the play and give it to `setTrulyRandomSeed` (`libera_spawnable_host_set_truly_random_seed`) after `setSeed` ([GPU random numbers](gpu-particles.md#random)).
2. **Advance** with monotonic, unscaled time and the unscaled frame delta: `advance(time, delta)`. If it returns `QueueRejected`, it has done nothing because `eventCapacity` events or more wait for you: drain events and advance again at the same time, at most 16 times: `host::advanceRetrying(host, time, delta, drain)` does exactly that, and `host::advanceFrame(host, inputs, time, delta, drain)` (C ABI `libera_frame_inputs_advance`) runs steps 1 to 3 in one call: publish, advance with the retry, then drain. Through the C ABI, `drain` runs outside the library's lock, so it may call back into the API. GPU particles take their births from `host::scopeEmissionWindow` (`libera_spawnable_host_emission_window`), which applies each scope's emission end.
3. **Drain outputs**: `popEvent` (lifecycle, spawns, ends) and `popGameIoEvent` (Output Signals and properties for gameplay code), CPU particle events, statistics.
4. **Render**: read each scope's particles and draw them (next step). Read the post-process entries if your engine has a post stack.
5. **End**: the game's own soft end is `finish(seconds)` (`libera_spawnable_host_finish`), its hard one `stop()` ([Finish and Stop](signals-and-lifecycle.md#finish)). When the root reports finished, release or return the host to a pool. `finishState()` (`libera_spawnable_host_finish_state`) has the values of **Finish State** nodes: pass them to your GPU kernels' `FinishTime` (time + 1 while finishing, else 0) and `FinishProgress`, and to `libera_render_graph_set_finish_state`, every frame. Its `requested` (the first C value is 2) means the game called Finish: from then on do not set the take-events bit for the event spawns of root GPU systems.

Ownership: ordinary calls are owner-thread only and never concurrent. A host may be handed to a worker between input and publication boundaries (shared simulation), which is how the adapters spread many effects over cores; start single-threaded.

### Control one effect from the game {#game-api}

All of these are in `GameIo.h` and `Playback.h`.

- **Options at creation.** Fill `LiberaInstanceOptions` (`size = sizeof`, the game tags, and `flags` for each of seed, time scale, budget priority, start hidden and start frozen that you set) and call `libera_spawnable_host_pool_acquire_with_options`.
- **Properties.** `libera_spawnable_host_set_game_property` also works before the first advance, so a burst at time 0 sees the value. `libera_spawnable_host_get_game_property` reads an Input Property (the value that holds now) or an Output Property (the last completed step). `libera_spawnable_host_clear_game_property` puts the start value back: the package's Initial value, or your own.
- **Start values.** `libera_package_read_game_io_port` reads the ports of a package before it plays, each with its name, kind, width and Initial value: enough for a list in your inspector. For a port with `LIBERA_GAME_IO_PORT_SETTABLE`, `libera_spawnable_host_set_start_game_property` gives one placed effect a value of its own in place of the Initial value; call it before the first advance. The value that the game sets counts before both.
- **Names as numbers.** For a call in every frame, get the number of the name once with `libera_name_id` and use the function that ends in `_by_id`: set, get and clear a property, send a Signal, stop with a Signal, and the same for one spawned instance. The number needs no effect and is the same for every effect. Do not save it in a file. 0 is no name.
  ```c
  uint64_t speed = libera_name_id("Speed", 5);                                        /* once */
  libera_spawnable_host_set_game_property_by_id(host, speed, &value, 1);              /* every frame */
  ```
- **Shared names as numbers.** Effects and the game share the tags of World Fields. Get the number of a tag with `libera_shared_name`, once, and use `libera_effect_world_set_external_shape_by_id`, `libera_effect_world_query_fields_by_id`, `libera_spawnable_host_set_gpu_field_source_by_id` or `libera_spawnable_host_set_fluid_field_source_by_id`. The same number is for Shared Points, slots and meshes of Point Sets: `libera_effect_world_set_shared_points_by_id` and the `_by_id` functions in `PointSets.h`. If two names have the same number, the second one gets 0 and connects to nothing, and `libera_spawnable_host_point_set_message` tells you both. This is very rare. Rename one of them.
- **First advance.** A Signal before the first advance returns `LIBERA_NOT_READY`.
- **State.** `libera_spawnable_host_game_state` returns bits: hidden, frozen, and one of stopped, ending or finished. Stop and Finish on an effect that is already over return `LIBERA_OK`.
- **Advance by hand.** To thin out far effects, give an effect `LIBERA_FRAME_HOLD` in most frames of `libera_effect_world_advance`: nothing is simulated, and its Fields stay in the world. In every Nth frame give it `LIBERA_FRAME_ALL_STEPS` with the time that piled up as `delta`: every step runs and no time is dropped. `libera_spawnable_host_advance_by(host, seconds)` does the same without a world. One call takes at most 10 seconds (`LIBERA_ADVANCE_BY_MAXIMUM_SECONDS`); to play as if the effect had started 25 seconds ago, call it three times after the first advance.
- **World delta.** The last argument of `libera_effect_world_advance` is the time that passed in the world, normally your frame delta. Lingering World Fields age by it, whatever time a single effect catches up. In a frame without effects call `libera_effect_world_pass_time(world, delta, &left)` instead; once `left` is 0 you can leave it out until the next advance.

With a **fixed step**, the same total time gives the same particles however you split it, as long as the inputs change at the same times. Without one, one long advance is one long step, and the result differs.

### Values and Signals for all effects {#global-game-io}

`GlobalGameIo.h` has the store behind [Global Game I/O](game-io.md#global-game-io). Create one for each running game, and another for each preview.

```c
LiberaGlobalIoHandle globals;
libera_global_io_create(&globals);
libera_global_io_load_list(globals, settingsJson, settingsByteCount); /* project.lfxsettings, for names and initial values */
libera_effect_world_set_global_io(world, globals);                    /* one store may serve several worlds */
```

- **Which effects hear it.** Those advanced by a world that has the store. A host you advance alone gets it with `libera_spawnable_host_set_global_io`. An effect without a store plays the values in its package.
- **Set and fire.** `libera_global_io_set_property`, `_get_property`, `_clear_property` and `_fire_signal` take the 16-byte id. The converter's [`globals` command](batch-conversion.md#globals) writes the ids and typed functions into a C header.
- **When it arrives.** An advance takes the values and Signals when it starts: values first, then the Signals in the order of the calls. Everything set during an advance belongs to the next one, and all effects of one advance see the same. A frame with `LIBERA_FRAME_HOLD` takes neither. In a frame in which no effect advances, call `libera_effect_world_skip_global_signals`; otherwise an effect that starts later hears the Signals of that time. When you resume a paused host that you advance alone, call `libera_spawnable_host_skip_global_signals`; otherwise it hears the Signals of the pause. A world that does not advance keeps the newest 1024 Signals and drops older ones; `droppedSignals` in `libera_global_io_statistics` counts them.
- **Threads.** You may set, fire and receive from any thread at any time; a call never waits for an advance.
- **Receive.** Call `libera_global_io_next_signal` until `has` is 0, once after each advance. The events come in the order of the effects in the frame, then in the order each effect sent them. `LiberaGlobalSignal` has the id, the host (0 when it is already released), the effect time, the value and the position.
- **Signals after the last advance.** Signals reach the store with an advance. When a call of the game ends an effect that will not advance again, `libera_spawnable_host_hand_over_global_signals` hands over what it sent.
- **Only when needed.** `libera_spawnable_host_uses_global_io` tells whether an effect has a global, so that a game without them needs no store. `libera_global_io_describe` gives the kind, type and name of an id.
- **Fix mistakes early.** `libera_global_io_statistics` counts ports whose type differs from the list; `libera_spawnable_host_global_io_mismatches` names the number for one host. Such an effect keeps its package's value until it is exported again.

Every `LiberaGameIoEvent` and `LiberaGlobalSignal` has `position[3]`, in effect coordinates and absolute (the instance origin is included): [where the Signal was sent](game-io.md#signal-position). Convert it to your engine's coordinates as you do for a World Position.

### Which effect it was, and that it is gone {#state-signals}

Every `LiberaGameIoEvent` and `LiberaGlobalSignal` has two numbers that say who sent it:

- `effectId` names one Play of an effect. It is never used again while the program runs, also when a prepared host plays again. `libera_spawnable_host_effect_id` gives it for a host.
- `instanceNumber` names the instance of a Spawnable Group that sent the Signal, counted over all groups of the effect. `0` is the effect itself. The number stays with a Signal that leaves its group and goes to an Output Signal at once; after a wait outside the group, for example in a Delay, it is `0`.

`StateSignals.h` tells your game what happens to these effects, without a node in the graph. Create one store for each running game, and give it to each host when its Play begins:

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

| Type | When |
| --- | --- |
| `LIBERA_STATE_GONE` | The Play is over, or one instance of it. It comes once, and nothing with this ID comes after it. |
| `LIBERA_STATE_HIDDEN`, `_SHOWN` | The whole effect is not drawn any more, or again: by the game or by the budget. |
| `LIBERA_STATE_PAUSED`, `_RESUMED` | The effect's own time stands still, or goes on. |

- **Ignore what you do not know.** Later versions may have more types and reasons.
- **Reasons.** A Gone has one: ended by itself, stopped, its object is gone, failed, or switched off (instances only). Call `libera_spawnable_host_end_play` before you release a host that still runs, to give the reason. Without it, its object is gone. A host that has stopped, finished or failed keeps its own reason.
- **Instances.** You hear of an instance only when it had sent a Signal. When the whole effect goes, there is one Gone with the instance number `0` for everything in it.
- **What only your engine knows.** Tell with `libera_spawnable_host_set_owner_state` that the object of the effect is hidden, or that you do not advance the effect because the game paused it.
- **From ID to effect.** `libera_state_signals_find` gives the host, or 0 once the Play is over.

### Output Properties with a Signal {#signal-properties}

Read the [Output Properties that came with an Output Signal](game-io.md#signal-properties) from its event, by name:

```c
double values[16];
uint32_t width;
libera_spawnable_host_game_io_event_property(host, &event, "Strength", values, &width);
libera_global_io_signal_property(globals, &signal, "Strength", values, &width); /* a global Output Signal */
```

- `libera_spawnable_host_get_game_property` gives the value of the last step of the advance. The event gives that of the step in which its Signal was sent, and of the instance that sent it.
- The values stay until the first advance after you took the event, for a global Signal the first advance of its effect's world. You may take all events first and read afterwards, also after a stop. After that advance the result is `LIBERA_NOT_READY`.
- `LIBERA_NODE_NOT_FOUND`: the effect has no such Output Property. `LIBERA_QUEUE_REJECTED`: too many Signals with properties were unread ([limit](limits-and-costs.md)); take all events each frame.
- `libera_spawnable_host_copy_output_signal_names` lists the names that the Output Signals of a host can have, one per line, those of its Spawnable Groups included. Use it to refuse a wrong name when a game asks for one Signal.
- `libera_spawnable_host_copy_no_graphics_warning` is for a server without graphics. It gives the warning to log when the CPU part of the effect reads values that come back from the GPU, and nothing when it reads none.
- An effect without Output Properties, or without Output Signals, copies nothing. Others copy their Output Properties once for each step and sender with a Signal.

### What a package needs {#dependencies}

A package lists what it depends on. `libera_package_read_info` fills `dependencyCount` (0 for most packages), and `libera_package_read_dependency(bytes, size, index, &entry)` reads one entry (`LiberaPackageDependency`; set `structSize` first, like every struct of the C ABI):

| `kind` | Meaning | `id` | `name` |
|---|---|---|---|
| `LIBERA_PACKAGE_DEPENDENCY_EMBEDDED_EFFECT` | An effect played inside this one. Its content is already in the package; the entry tells you which effect it was. | its asset id | its name |
| `LIBERA_PACKAGE_DEPENDENCY_RESOURCE` | An engine asset or resource the package uses. | the resource id | its name |
| `LIBERA_PACKAGE_DEPENDENCY_READ` | A tag the effect reads (`category`: particles, fields, fluids or game). Soft: with no publisher it stays empty. | zero | the tag |
| `LIBERA_PACKAGE_DEPENDENCY_PUBLISH` | A tag the effect publishes. | zero | the tag |

`strength` is `LIBERA_DEPENDENCY_HARD` (needed to play), `SOFT` (plays without it) or `COPY` (copied in at authoring time). Effects that read each other see each other's previous frame, so the order you advance hosts in never changes the result. A malformed table makes the whole package invalid (`LIBERA_INVALID_BINARY`).

## Step 4: draw CPU particles

Core does not hand you draw calls; it hands you **data and rules**:

- Each scope's **render configuration** (per renderer: kind, blend mode, material identity, textures, Render Graph, sprite animation, model, ribbon settings) comes from the package as one binary block, `LFDR` (`copy_root_payload` / `copy_template_payload` in the C ABI; `renderConfiguration` in C++). Do not read it yourself: hand it to **`describeRender`** (`LbDrawDescription.h`) or **`libera_render_describe`** (`Renderer.h`). You get one description per renderer with the shared rules already applied: the Target and its Sort Group's Global Order, the order rank, checked bounds, blend, metaball settings, the Render Graph (loaded, with the offsets of the outputs the renderer kind needs), material slots, textures and inputs, and for Model renderers the model after the Material pin merge. Malformed or out-of-range data is an error with a message naming the place, never a silent fallback. Pass the Feature Level of the renderer in use, `featureLevel()` (`libera_spawnable_host_feature_level`) after `setRenderer`, or `featureLevelOf(package, id)` before there is a host: draws and resources that are off at it are then not in the description. With 0 everything is there; an engine whose renderer can change while an effect plays reads it so and asks `libera_render_description_level_off_at`.
- **Particles**: `cpuParticleRead` / `libera_spawnable_host_scoped_cpu_particle_read` pages through the live particles (position, colour, size, rotation, custom data).
- **Two ids**: a draw's `nodeId` is its renderer's card and is its own; `systemNodeId` is the CPU Particle or Direct Draw whose particles it shows. Give `systemNodeId` to the particle count and read calls. Several renderers in one system share it. Read the particles once and evaluate each renderer's Render Graph.
- **Render Graph**: create one evaluator per renderer (`LbRenderGraph.h`, `libera_render_graph_*`), set the view and context, and evaluate per particle. It produces the per-instance values your material reads: facing, size, colour and up to 32 custom channels.
- **Several cameras** (split screen, a mirror): simulate once, then look at each draw's `viewDependent` (`LiberaDrawInfo`, `LiberaGpuRendererInfo`, `LiberaGpuTopologyInfo`; `LIBERA_VIEW_DEPENDENT_*`). 0 means that no camera changes the draw: evaluate it once and share it. Otherwise evaluate it for each camera that draws it: `libera_render_graph_set_view` with that camera, then evaluate, and give `libera_particle_sort` the same camera. A ribbon gets each further camera's strip from `libera_ribbon_adapter_build_view`. A decal is usually one object of your engine: evaluate it for one camera. `liberafx_minimal_adapter --two-cameras <package.lfxp>` shows the calls.

Then draw by renderer kind:

| Renderer | What you build | Notes |
| --- | --- | --- |
| Sprite | One unit quad, instanced | Channels 0-3 colour, then flipbook data (`cur/next/blend`); textures come through the material, never the renderer. |
| Model | Instances of the engine mesh | Send the Render Graph colour and custom values as per-instance custom data (the three adapters use their engine's per-instance custom data slot). |
| Ribbon | Triangle strips | `libera_ribbon_generate` builds them from points; `ribbon_adapter::HistoryScope` keeps point history per instance. See [Ribbon geometry in a custom host](engine-integration.md#ribbon-geometry-in-a-custom-host). |
| Metaball | A surface mesh | `libera_metaball_build`. `libera_metaball_memory_must_build` says whether anything changed since the last mesh, so balls at rest cost no new one. `libera_metaball_memory_build` and `libera_metaball_memory_read` then give the same surface with shared vertices and indices, built on the threads of `libera_metaball_memory_set_threads`. `libera_metaball_memory_same` tells you that a second renderer can draw the mesh of the first one. |
| Fluid, post process, render targets | Textures and full-screen passes | Optional; start without them. |

**Order and culling:** use the draw order keys and the per-view rules from Core (`LbRenderViews.h`, `LbDrawVisibility.h`, [Draw order](draw-order.md)). Unseen draws can be skipped with the visibility API instead of drawing everything.

**Where each instance is:** the effect's root sorts, measures LOD and centres its bounds at the owner; each Spawnable instance does so at its own anchor, the position of its group's Instance Matrix ([Groups](groups.md)). Ask for it every frame with `SpawnableHost::instancePosition` / `libera_spawnable_host_instance_position(host, container, instanceId, out[3])` (host coordinates, O already added), or for the whole matrix in effect space with `instanceMatrix` / `libera_spawnable_host_instance_matrix(host, container, instanceId, out[16])`. An unconnected pin answers identity: the effect's world origin.

## Step 5: shaders and materials

Every runtime shader is a portable module (`Core/Shared/Shaders/<Module>/<Module>.shader.json` + `.lsl`). The converter's `shaders` command turns them into each engine's language through **backends** (`LiberaFx.Shaders.Backends`): Unreal USF, Unity HLSL/compute, Godot GLSL. For your engine you either

- reuse an output that already fits (the HLSL or GLSL outputs are plain shader code with a binding manifest, `LiberaShaders.manifest.json`; the Godot GLSL comes as a C++ header that declares one constant per kernel and a `.cpp` beside it that holds the text, listed under `sources` in the manifest), or
- write a backend: implement `IShaderBackend` (`LiberaFx.Shaders.Abstractions`), give it an id like `mycompany.myengine`, and load it with `LiberaFxConverter shaders --plugins <dir>`. See [Libera Shader Language (.lsl)](shader-language.md) and `docs/design/shader-sdk.md`.

Your materials then include the generated helpers, the same way the Unity and Godot sprite materials include theirs ([Engine materials](engine-integration.md#engine-materials)).

## Step 6: GPU particles (optional)

GPU particles do not compile a shader per effect. Every GPU program runs in **one interpreter shader** (`GpuParticle` module) that reads a program packet. Your adapter owns:

- read/write buffers: particles, registers, trace. A particle has 32 to 512 bytes, with its custom attributes in it: `LiberaGpuProgramInfo.particleLayout` says which rows of 16 bytes it has, and `libera_gpu_particle_storage_bytes` gives the size of the buffers. Give the same word to every kernel with a `ParticleLayout` constant. Copies of events always have 64 bytes;
- read-only buffers: the instruction packet, the World Field data block (`worldFieldGpuData`, which also carries Point Sets), field mappings, the depth picture of a program that reads Scene Depth;
- dispatches of 64 threads: spawn (stage 0), then update (stage 1), then the Render Graph and instance kernels, then draws;
- optional readback for Fields that GPU particles write.

Do not read the GPU block yourself: `readGpuPayload` / `libera_gpu_payload_read` hand you each program's kernel packets, resources (Scene Depth slots), renderers (with their Render Graph packets, targets and bounds), topology draws and fluids, already checked. A Flow Map Field comes as a Fluid 2D that stands still (model 4) with the path of its texture: fill its grid once for each of its readers. Particles read a fluid and a Flow Map from the World Field data block, like every other Field. Pass the same Feature Level here: a renderer that is off at it stays as a sprite that no tier draws, because its particles live on. Packages name GPU operators in full (`libera.nodes.gpu/Add`); Core turns the names into the numbers your interpreter shader uses once, at load, and refuses a package made for another instruction table, with the node pack in the message. Build the shaders and Core from the same release. The phases (Admit, Advance, Submit, Retire), resource lifetimes and the canonical fixtures are in `docs/gpu-backends.md`. The Godot adapter (`PackageGpuRenderer::advance`) is the shortest complete example. Ship CPU particles first; an effect with only CPU particles needs none of this.

A Procedural Material can [read a fluid](fluid.md#bend-a-picture). `LiberaProceduralResource.textureOutputs` says for each texture slot what feeds it: 0 is a Procedural Texture, `LIBERA_GPU_OUTPUT_DYE` and `LIBERA_GPU_OUTPUT_FIELD` are the live pictures of the Fluid 2D that `textureProducers` names. Bind the textures as your fluid made them, the field with its sign (a float format), after the fluid's step of the frame. The program turns them the right way round itself. While the fluid is off or has no texture yet, bind a black, transparent one: that is still air. A draw whose material reads the dye may then be left out; one that reads only the field must stay.

A Fluid 3D can [take the light of the scene](fluid.md#light). Find your main directional light, and give it to `updateFluid3DLight` / `libera_fluid3d_light` with the matrix of the fluid's box, once per frame and lit fluid. Core answers with every constant, the size of the light grid and a `version`. Keep that plan with the fluid. Run the `Light` pass again when `version` is not the number your grid was made from, or when the fluid has made a step. A fluid that is not lit needs none of this.

### CPU particle topologies on compute (optional) {#topology-backend}

A host created with `LiberaSpawnableHostOptions::topologyBackend = LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY`
(C++ `SpawnableHostOptions::topologyBackend`) builds CPU particle topologies with the same compute kernels as GPU
particles (`GpuTopology` module), if you give each ribbon adapter an executor:
`libera_ribbon_adapter_set_topology_compute` with a `LiberaTopologyComputeExecutor` (`Renderer.h`). Core
calls it inside the adapter's update with a `LiberaTopologyComputeFrame`: the particles to upload, the buffer sizes,
the 128-byte constant block and the dispatch list (kernel, rule word, repeat; `ceil(capacity / 64)` groups each).
Bind the particle buffer as `Particles` and as `Drawn`.
Keep History and Meta between calls when `keepState` is 1, zero Counters first, run the list, then return Counters
and the used Points in the `LiberaTopologyComputeReadback` before you return. Core builds the strips from them, the
same as the CPU would. Without an executor, or when it fails, the CPU builds them;
`libera_ribbon_adapter_topology_status` says which and why (`libera_topology_fallback_name`).

## Step 7: engine data

Effects can read what only your engine knows. Each is a call on the host, made when Core asks for it:

- **Engine meshes** (Point Sets): `pointSetMeshIdentities` lists what the effect needs; answer with `setPointSetMesh` (vertices of 18 floats: position, normal, tangent, UV0, UV1, colour; 32-bit indices), then optionally `setPointSetMeshSections` (first triangle and material slot name of each section), `setPointSetMeshSkin` (4 bones and weights a vertex, bone names), `setPointSetMeshMorphs`. Every frame, `setPointSetMeshPose` and `setPointSetMeshMorphWeights` for skinned meshes.
- **Splines and game points**: `setPointSetCurve`, `setPointSetPoints` by slot.
- **Fields**: GPU and fluid field sources, scene depth.
  - Register a source with `setGpuFieldSource`, `setFluidFieldSource` or `setParticleFieldSource`, then call `setFieldSourceScope` / `libera_spawnable_host_set_field_source_scope` **once** with the container and instance that the particles or the fluid play in. An effect placed with an [Effect node](groups.md#effect-nodes) has Fields of its own, and this call is how Core knows whose the source is. If you leave it out, nothing fails: the source counts for the outer effect, so the placed effect's **Exclude this effect** does not leave it out and its Particle Fields stay empty. Core writes one line to stderr when that can happen.
  - For a **fluid**, `fluidFieldSourceReaders` / `libera_spawnable_host_fluid_field_source_readers` says who read it in the last advance: the CPU, the GPU, or nobody. Reduce the grid only while somebody does, and read it back only for the CPU. Core keeps the order of the read-backs for you: `gpu::FluidReadback` (`LbFluidReadback.h`) / `libera_fluid_readback_*`. Ask it for a slot after the steps, copy the grid, and tell it when the bytes are there. It gives you the newest grid with its matrix once, and drops what belongs to a fluid that began anew.
  - For **GPU readers of a fluid**, keep the grid on the GPU. Call `setFluidGrid` / `libera_spawnable_host_set_fluid_grid` once, after you register the source: it gives the grid a number. The words of a reader then name the grids that they need (`world_field_pack::fluidGrid` / `libera_world_field_fluid_grids`), and the buffer of the words must be as large as `blockWords` says. This grid is finer than the one for the CPU: `libera_fluid2d_field_grid` / `libera_fluid3d_field_grid` give its size, and the `FIELD_GRID_GPU` pass makes it. When both read the fluid, make the CPU's grid first and record its read-back before you make the other over it. When the fluids of the frame have stepped, call `placeFluidGrid` / `libera_world_field_place_fluid_grid` with the matrix of the grid that you copy, upload the words, and copy the grid to its place in the buffer. When `otherEffect` is set, or the reader is a fluid, copy the grid of the frame before, because effects have no order. In C++, `gpu::FluidGridShare` (`LbFluidGridShare.h`) keeps this table for you. If you leave all this out, fluids stand still for GPU particles.
  - For a **Particle Field**, ask `fieldOrigin` / `libera_spawnable_host_field_origin` for the same scope and subtract it from the translation of the system's Draw Matrix before you make the rows of the gather pass (`liberafx::particle_field::gridFromSimulation`). It is 0, 0, 0 except in a placed effect.
  - Remove a source (no tags, or null cells) when its instance is gone. Its scope goes with it. Drop readbacks that are still in flight for that instance; do not hand them over under an id that another instance uses.
- **Materials, textures, meshes for drawing**: resolved by identity from the render configuration.

The Unreal, Unity and Godot code for each of these lives in files named `*PointSets*` in their adapters; they are good references for what to bake at import time and what to send each frame.

## Step 8: live preview {#live-preview}

The editor previews effects in a running engine over a local, authenticated WebSocket link (an invitation with a TLS fingerprint; on Windows the editor is discovered through a named pipe). Your engine connects, sends a hello naming its engine `id` and capabilities, and then receives compiled packages and scene commands (asset catalog, thumbnails, parameter deltas). The library `liberafx_live_preview` does all of this (`liberafx/LivePreview.h`). Your engine gives it a table of callbacks, calls `libera_live_preview_tick` once a frame, and never waits for it:

1. **The socket is yours**, because your engine has one with TLS already: `open`, `send` and `close` for the library, and `libera_live_preview_socket_opened`, `_socket_received` and `_socket_closed` from you, from any thread. Use TLS 1.2 or later and follow no redirect.
2. **During the TLS handshake give the certificate of the editor to `libera_live_preview_check_certificate`.** Only for the invited editor do you get the access token, which goes into the header `X-LiberaFx-Preview-Token`. For any other, end the handshake. An engine whose socket cannot show the certificate sets `LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE`: `open` then gets the certificate as text, already checked, and must trust only this one.
3. `libera_live_preview_discover` finds the editor on this PC (Windows), or `libera_live_preview_connect_invitation` takes what the user pasted.
4. `acceptPackage`, `setPlayback` and `applyParameters` play the effect. The library has checked the order of the frames and asks for a new package by itself when one is missing. Values, statistics and answers go back through `readValues`, `readStatistics` and `libera_live_preview_send`.

A lost connection is tried again five times, after 1, 2, 4, 8 and 16 seconds, only with the same editor and with every check again, and never after `libera_live_preview_disconnect`. An editor that hangs without closing its socket is not a lost connection: the preview waits, and goes on when the editor does.

The rest of this step describes what the callbacks get, and what a client without the library has to do. The Godot script `liberafx_live_preview.gd` is the smallest client to read.

Package frames form one sequence: a Playback frame builds on the frame before it, and Core's sequence cursor (`libera_preview_*`) reports anything else as a resync, after which your client sends `{"type":"resync"}` once and waits for a fresh Program. Control frames (Editor Send, `preview_motion`, `preview_quality`, `preview_reset`) carry sequence 0 and stand outside that sequence: do not record them as the last frame. `preview_quality` (`tier` 0 Low … 4 Cinematic, -1 = the engine's own setting) arrives before the Program it applies to; keep it, apply it to the previewed effect when that Program starts, and drop it when the connection closes. `preview_motion` places the previewed owners ([preview motion](editor-reference.md#preview-motion)): `matrices` is one flat array of 16 numbers per instance, 1 to 64 instances, each a row-major, column-vector owner matrix in effect space and metres (last row 0 0 0 1, every number within ±1000). Convert each with Core's coordinate conversion (Transform kind) and apply it in the owner's own frame. Instance 0 is the previewed effect; every further instance is another instance of the same package playing the same time. Step them like game instances: every preview step advances all of them in one `libera_effect_world_advance` call of the same effect world, so they write to and read from World Fields together (advancing each host on its own gives each one only its own Fields). When the count changes, start every instance again from the start of the package and catch them up together; `preview_reset` removes them. A control frame carries at most 32 KiB of JSON.

Live preview is optional: an adapter that only plays exported `.lfxp` files is complete. [What stays in the adapter](#known-gaps) lists the engine work a fourth engine still writes itself.

## Step 9: Live Game {#live-game}

Live preview shows the effect being edited in the engine's editor. **Live Game** sends it to a running development build of the game instead, so you can tune it against the real lighting, post-processing and backgrounds. The experience is the same (edit, send, look); only the destination differs.

Core owns the whole protocol: the session (slots, generations, a bounded request queue, completions, byte budgets, which replacements are allowed) and the isolated local spool endpoint (`endpoint.json`, `request.json`, `response.json` in a private folder; no network port). Your engine only makes and counts playbacks:

- C++: implement `host::LiveGameEngine` (`create` a playback from package bytes, hidden; `commit` shows it) and `host::LiveGamePlayback` (`naturalEnd`, `finished`, `renderCount`, `clearDebugDraw`), then call `LiveGameEndpoint::open(root, "<engine>", session, processId)` once and `pump(engine)` every frame (`liberafx/engine/Live/LbLiveGame.h`).
- C ABI: fill a `LiberaLiveGameEngine` callback table and use `libera_live_game_create`, `libera_live_game_endpoint_open` and `libera_live_game_endpoint_pump` (`liberafx/Live.h`). Core calls your callbacks only from `process`, `pump` and shutdown, on the owner thread, never under a lock.

Run it only in development builds, after an explicit opt-in, with an existing private absolute folder. `docs/design/live-game-sessions.md` has the trust boundary and the rules; the Godot node `LiberaLiveGameEndpoint` (`src/Live/LiberaFxGodotLiveGame.cpp`) is the shortest engine side to read.

### Asset overrides (tune while playing) {#asset-overrides}

The same link carries a second operation. **Transfer** sends the whole open asset, and the game keeps it as an override of that asset until the process exits (or the editor revokes it). Effects your game creates from the asset afterwards play the transferred package; effects already playing are not touched, and game code does not change. Every exported package names its asset (an identity written on the first save), so Core finds the override from the bytes your engine already loads. Core keeps the registry (process-wide, thread-safe, at most 64 overrides, 16 MiB each, 256 MiB in all) and checks every transfer like any `.lfxp`. It also checks that the target engine matches and that the game project has every engine asset the package references. The endpoint answers `asset-override`, `asset-revoke` and `asset-revoke-all`. Engine glue, development builds only:

1. **Before creating a host from an asset**, ask for the override and play its bytes when there is one. C++: `host::processAssetOverrides().find(bytes, count)` returns the override's package (hold the `shared_ptr` while you read it). C ABI: `libera_asset_override_copy_for_package(bytes, count, destination, capacity, &size)` (`LIBERA_NODE_NOT_FOUND` = play your own bytes; `liberafx/Package.h`). Do the same where you prewarm or pool for an asset, so the warmed package is the one the next effect plays.
2. **Answer the missing-asset check**: implement `LiveGameEngine::hasAsset(kind, identity)` (C ABI: the `hasAsset` callback at the end of `LiberaLiveGameEngine`; tables without it accept everything). Resolve the identity as your renderer does. If you answer false, the transfer is refused with a message that names the asset; assets themselves are never transferred.
3. **Show that an override is active**: while `processAssetOverrides().size()` (C ABI `libera_asset_override_count`) is non-zero, put a marker on screen in development builds. `revision()` changes with every transfer or revoke.

Shipping builds skip all three steps. The minimal adapter's `--asset-override` mode (expected log `AssetOverride.log`) shows the three hosts: one before the transfer, one after it, one after the revoke.

The Godot extension is a complete example (`src/Live/LiberaFxGodotAssetOverride.cpp`). It runs only when `OS.is_debug_build()` is true (the editor and debug export templates). `LiberaFxEffect.play`, `prewarm` and `LiberaFxFluidPool.prewarm` play the override's bytes. `LiberaLiveGameEndpoint` answers the asset check from its `resource_bindings`, the bindings of any `LiberaFxEffect` in the scene, then a `res://` resource of the right kind. A scene-root node shows the marker and prints every change. The smoke test `Tests/live_game_asset_override_smoke.gd` checks all of it through the real endpoint.

The Unity adapter does the same through the C ABI alone (`Runtime/Live/LiberaFxAssetOverride.cs`), in the editor and in Development Builds. `LiberaFxEffect.Play`, `Prewarm` and `LiberaFxFluidPool.Prewarm` play the override's bytes. The `hasAsset` callback appended to the session's engine table resolves an identity the way the renderers do: the endpoint's bindings, every loaded effect asset's resolved bindings and resource overrides, every loaded binding asset, then (in the editor) the identity as the importer reads it. If a transferred package names an asset the effect's own import never resolved, Play adds that asset to its bindings. The marker is an on-screen label plus a log line on each change, and it stays across scene loads. `LiberaFxAssetOverrideVerification` checks it through the real endpoint.

## Threads {#threads}

LIBERA FX never starts simulation threads; your engine hands them over in one of two forms (`Playback.h`).

- **A parallel-for function.** `LiberaEffectWorldOptions.lanes` (how many threads may run at once, yours included) and `parallelFor(user, count, task, context)`. It must run `task(context, i)` once for every `i` from 0 to `count - 1` on any threads and return when all have run. Unreal's `ParallelFor` and Godot's WorkerThreadPool group tasks work this way.
- **Advance on a task (#256).** To overlap the advance with your game's work, call
  `libera_effect_world_claim_owner_thread(world)` on the task, then `libera_effect_world_advance` there. The hosts stay
  your game thread's. Wait for the task, then call `libera_effect_world_claim_owner_thread(world)` again on the game
  thread before you touch the world or a host of that frame, and complete the effects there (events, render data). In
  between, every other call on that world from the game thread returns `LIBERA_BUSY`. A host that is not worker safe
  (`libera_spawnable_host_worker_safe`) runs its callbacks on the owner, so advance a frame with one of those on the
  game thread. C++: `EffectWorld::claimOwnerThread()`.
- **Your own threads.** `libera_worker_threads_create(workers, &threads)`, then start `workers` threads that each call `libera_worker_threads_main(threads, index)`. The call blocks and runs LIBERA FX work. Pass the handle as `LiberaEffectWorldOptions.workerThreads`, as `libera_effect_world_create(maximum, threads, &world)`, or in `LiberaSpawnableHostOptions.workerThreads`. To shut down, call `libera_worker_threads_stop`, join your threads, then call `libera_worker_threads_release`. Unity's adapter does this with managed threads.

- **Prepared-host pools (#259).** Pools prepare hosts on the same threads. Hand them over with a `LiberaThreads`
  (`structSize`, `lanes` + `parallelFor` + `parallelForUser`, or `workerThreads`) in
  `libera_prepared_cache_set_threads(cache, &threads)` or `libera_spawnable_host_pool_create_ex`. Its optional
  `runInBackground(user, task, context)` runs `task(context, 0)` exactly once on another thread, later, and returns
  1 (or 0 when it will not; the task then never runs). The pools grow there, and free the hosts a trim removed, so
  neither holds up a frame. It may be called with the library lock held: only hand the job over. With your own
  threads (`workerThreads`), an idle worker runs these jobs and you leave `runInBackground` unset. Without it, a pool
  grows in the acquire that finds no host free and frees trimmed hosts in the trim call, on your thread.

Give neither and everything runs on the calling thread. Results are bit-identical for any number of threads and any order. The effect world runs small effects as one task each, longest first. Until an effect has been timed, its order comes from the cost weight the compiler wrote into its package; after that, from its measured time. `LiberaEffectStatistics` gives both (`scheduleWeight`, `scheduleCostNs`) when your `structSize` includes them. A big effect runs alone, with the threads as its particle systems' lanes. The two never nest.

## Verify your adapter

- **Native tests** (`ctest`) on your compiler and platform.
- **Logs of the minimal adapter**: with `LIBERAFX_RUNTIME_FIXTURE_ROOT` set, `ctest` plays fixtures through the minimal adapter and compares each log with `Core/examples/MinimalAdapter/expected/*.log` (each scope's draws, procedural resources and GPU programs, renderers, resources and fluids; then events, scopes and particle counts per frame). Log the same values from your adapter to compare with it; after an intended change, rewrite the expected log with `CompareLog.cmake -DUPDATE=1`.
- **Fixtures**: the test program writes packages for every feature (`--spawnable-adapter-fixtures`, `--cpu-particle-fixture`, `--draw-order-fixtures`, `--bounds-fixtures`, `--point-set-fixtures`, `--render-target-fixtures` and more; `Tests/Program.cs`). The three adapters play the same fixtures and compare against the same expectations, so yours can too.
- **GPU canonical tests** (`Converter/Gpu.Tests`) define what the interpreter must produce.
- `Tools/test-features.json` maps every feature to the tests that cover it in each engine; use it as a checklist.

A practical bring-up order: Core tests → play a CPU sprite fixture → owner matrix and coordinates → Game I/O and events → sorting and bounds → models and ribbons → engine meshes → shaders through your backend → GPU particles → live preview.

## What stays in the adapter {#known-gaps}

No engine-neutral rule is duplicated across the built-in adapters any more: render configurations, procedural resources and GPU programs are described and checked by Core (`describeRender`, `readGpuPayload` / `readGpuProgram`; C ABI `libera_render_describe`, `libera_gpu_payload_read`), and the frame flow, live preview, Live Game, ribbons, fluids, Render View rules, sprite timelines and debug hooks are Core calls. Unity reaches all of it through the C ABI alone, so a fourth engine can too.

What remains in an adapter is engine work only:

- **Resolving identities to engine assets.** Textures, materials and meshes arrive as identity strings; your engine finds or creates the asset.
- **Handing draw order and bounds to the engine's sorter and culler.** The rules behind them (the sort stack offset, the bounds box), camera views, owner discontinuities, the `QueueRejected` retry and the emission window are in Core (`FrameInputs`, `LbDrawPlacement.h`); the adapter only passes the results on.
- **GPU resources and dispatch.** Creating buffers and textures and issuing the dispatches Core plans (including the fluid grid pool's allocate / destroy callbacks).

For Core contributors: the Unreal build compiles Core through per-file wrappers. When you add a Core `.cpp`, add its wrapper too (the CMake build alone does not show a missing one); build with `-DLIBERAFX_CXX_STANDARD=20` to catch C++20-only breakage before the Unreal build does.

