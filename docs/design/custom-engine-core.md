# Custom engine integration: what Core owns (#139)

Status: in progress. User-facing page: `docs/site/custom-engine.md` (EN/JA); its "Known gaps" section lists what is
still open and shrinks as items land.

Goal: a fourth engine (an in-house engine, a console framework, a tool) integrates by writing glue only. Logic that
the Unreal, Unity and Godot adapters each re-implement moves into Core, reachable from both the C++ API and the C ABI.

## Rules

- `liberafx_native` is built from Core sources only. No file under `Plugins/` is compiled into it.
- Core comments and headers describe engines as examples ("Unity today"), never as the owner of an API.
- Every new C ABI struct that may grow starts with `uint32_t structSize` (set by the caller to `sizeof`); Core
  writes only the fields that fit, so a host built against an older, shorter struct keeps working. C++ uses the same
  struct where a struct is shared (decided 2026-12-11: one flat versioned POD per description, C++ and C ABI alike).
- Namespace-scope constants and variables in headers carry the `kLb` prefix (decided 2026-12-11), so including
  Core headers into an engine never brings bare names such as `epsilon` or `version` into its namespaces.
- `LIBERAFX_CXX_STANDARD=20` builds Core and its tests as C++20, the way the Unreal plugin compiles it. Both 17 and 20
  must stay green.

## Done

| Item | Where |
|---|---|
| Package metadata (target engine, version, template / Game I/O port counts, flags) | `libera_package_read_info`, `Package.h`; Unity importer uses it |
| Pool options carry the per-host limits (`maxActivePerTemplate`, `memoryBudgetBytesPerTemplate`; 0 = default) | `LiberaSpawnableHostPoolOptions` |
| C++20 build option | `Core/CMakeLists.txt` |
| Core JSON reader (strict, escapes, depth 64) | `liberafx/engine/Package/LbJson.h` |
| Render configuration → draw descriptions, C++ and C ABI | `LbDrawDescription.h`, `Renderer.h`; 313 fixture configurations pass |
| The constants of the material parameter kernel, filled once (#574) | `materialParameterConstants` in `LbDrawDescription.h`, `libera_material_parameter_constants` in `Draw.h` |
| Camera views, Owner Matrix, owner discontinuities, QueueRejected retry, emission window | `host/LbFrameInputs.h`, `GameIo.h` |
| GPU program JSON (one scope: containers, manifest, render configuration) → checked payload, C++ and C ABI; Godot uses it | `gpu/LbGpuPayload.h`, `Gpu.h`; `Core/Source/LbGpuPayload*.cpp`; 316 fixture GPU scopes pass |

## C ABI gaps 1–17 closed (#139, 2026-12-11)

The audit below found 17 C++-only features. Each now has a C ABI with a native ctest (`Core/tests/Interop*Tests.cpp`):

| # | Feature | C ABI |
|---|---|---|
| 1, 3 | Runtime custom nodes; all `SpawnableHostOptions` | `CustomNodes.h` |
| 2, 4 | `PreparedPlaybackCache` incl. `acquireCompatible`; `EffectWorldOptions` with an engine scheduler, stats | `Playback.h` |
| 5, 6 | Ribbon adapter from a draw description; procedural resources, adapter and constant identity | `Renderer.h` |
| 7 | Live preview frames, cursor, dispatch, clock, invitation, live restart | `Live.h` |
| 8 | Particle sprite animation | `Renderer.h` |
| 9, 10 | Render View rules; World Field consumer matrix | `Renderer.h` |
| 11–13 | Fluid 2D / 3D step as a GPU work list; Fluid Field grid; fluid grid pool; Particle Field grid | `GpuWork.h`, `Fields.h`, `Gpu.h` |
| 14, 15 | Execution debug hooks (all platforms); profiling hooks (standalone instances) | `Live.h` |
| 16 | `profile::apply` onto the `_ex` options | `Package.h` |
| 17 | GPU particle layout constants | `Gpu.h` |

Callbacks that run inside evaluation (custom nodes, debug and profiling hooks, the effect world's enqueue) are called
with the library lock held and must not call back into the library; the others (preview dispatch, fluid grid pool)
run on the caller's thread without it. Unity uses the prepared cache (shared simulation), sprite animation, the
World Field consumer matrix, the ribbon adapter (`libera_ribbon_adapter_*`: history, topology and Render Graph per
adapter), the Fluid 2D / 3D plans, frames and constants, the fluid grid pool (engine callbacks allocate and destroy
the textures), the Render View rules, the live preview client (decode, cursor, dispatch, clock, invitation) and the
procedural resources (Core's description and `libera_procedural_adapter_*`) through the C ABI since 2026-12-11.
Unity keeps only engine work: dispatching the fluid passes, the program frame's
binding metadata ("LFXU" prefix in the payload Core hands to `loadPackage`), and the control and compile-error
frames. Item 10 was not a bug in Unity: it already wrote the
consumer matrix for GPU particles (with a float inverse); it now calls Core's.

## C++ hooks without a C ABI (audit 2026-12-11)

Public `SpawnableHost` methods compared with `libera_spawnable_host_*`:

- Covered: quality (`set_quality`), parameter deltas (`apply_parameter_delta`), node parameters, Point Set freeze,
  CPU particle events (root and scoped), Game I/O events and port names (root and instance), world Field sample /
  grid / GPU data, worker safety and execution capabilities, execution debugging (`libera_spawnable_debug_*`),
  effect worlds, pools.
- Gap closed: pool creation could not set the per-host limits (above).
- Not exposed on purpose: `simulationWorkEstimate` (used inside the effect world's scheduler) and the private
  `*Impl` methods.
- Custom node registries reach the C ABI at build time (`LIBERAFX_PROJECT_NODE_SOURCES`) and, since gap 1, at run
  time through `libera_custom_nodes_register`.

## Rules Core applies to draw descriptions (decided 2026-12-11, posted on #139)

- Global Order −128..127 from the Sort Group the framebuffer target names (sort-order.md §3); out of range or a
  missing group is an error.
- Target order 0..2^20, always applied. A missing kind is the framebuffer; an unknown kind is an error. A render
  texture names its slot; its blend override is Add, Max, Alpha or Multiply.
- Bounds: auto / fixed / camera; padding 0..1e6, center and extent lanes within ±1e7, extent >= 0; fixed and camera
  need an extent. Malformed bounds are an error (no silent fallback). Missing bounds: auto, padding 0.5.
- Metaball: missing settings take the defaults 0.5 / 0.1 / 48; out-of-range values are an error.
- A sprite has no blend: its material decides it (#342); `blendMode` in a package is an error. Render Graph outputs required per kind (sprite 5,
  model 6, metaball 4), with their offsets returned.
- Model Material pin: the card's Engine Material slots replace the model's slots of the same number, with the
  model's textures and material parameters for those slots; placement inputs stay last.
- Ribbons are read into `ribbon_adapter::Definition` and checked by `ribbon_adapter::validate`.
- Debug draws (decided 2026-12-11, with the Unreal move): `debugVersion` 1 (newer is UnsupportedBinary), size in
  (0, 1e4], text at most 1024 bytes without NUL, model asset path 1..512 bytes, inputs `row0`..`row3` (width 4) and
  `visible` (width 1) once each: the limits of `DebugDrawCommand`.
- Node ids are unique: two draws with one `nodeId`, or one node bound twice in a GPU row binding list, are malformed.
- `nodeId` of a CPU draw is its renderer's card, `systemNodeId` the CPU Particle or Direct Draw whose particles it shows (#420): several
  renderers in one system have one `systemNodeId`, and every read of particles uses it. Sprite, model, metaball, decal, light
  and project draws must have it (a package without it is refused: export it again). A ribbon has none; it names its
  source itself.

## Frame input rules (decided 2026-12-11)

- Camera cut per view = the engine's own cut flag, or a move farther than `cameraCutDistance` metres (default 10)
  since the last valid sample. A Game view cut is also an owner discontinuity (-3).
- Owner: a new parent identity is a reattach (-1); otherwise a move farther than `teleportDistance` metres (default
  0 = off) is a teleport (-2). Reattach wins in one frame. Game reports clamp to >= 0.
- Several reports before one publish keep the first previous transform and the latest next transform and kind.
- `beginFrame` starts a frame; a second `publish` in the same frame writes the same values (the cut is no longer
  lost when the shared queue refuses a frame).
- The Owner Matrix is written only when the package has an Owner Matrix or Post Process port; NotReady and
  NodeNotFound are tolerated.
- Emission window in effect time: births in [max(stepStart, scopeStart), min(now, end)]; a released child has ended.

## Rules Core applies to GPU payloads (decided 2026-12-11)

Where the engines' readers differed, Core takes the stricter rule. Unknown keys are ignored; values out of range are
an error with the place of the value (the only optional default: a renderer's `sizeScale`, 1). An object that repeats a member
name is malformed JSON.

- A program has exactly two kernels (Spawn, Update) and any number of RenderSprite steps; Core returns every renderer.
  All of them show the same particles, which are simulated once, also without a renderer (#562). In Godot and Unity the first renderer's
  emitter simulates, and each further one borrows its particles.
- Kernel packets: the shared interpreter's opcode table (including Ease, 48).
- Resources: Texture2D (path or `builtin:white`, or a generated fluid output), SceneDepth (`builtin:sceneDepth`). The producer of
  every generated slot (Texture2D) must be a local or ancestor fluid of the kind its output names
  (VolumeOutput: a Fluid 3D; the plane outputs: a Fluid 2D). Identities are 1..1024 bytes.
- Render Graph packets: output ids unique; every contract output of the renderer kind required; metaball and ribbon
  packets allow no extra outputs.
- Targets and bounds use the draw description rules; topology draws in one program have unique node ids.
- Render configuration bindings (draw and emitter matrices, discontinuity rows, burst triggers, spawn rates) must
  name scope containers, be unique, and each must be consumed by a program or fluid. `gpuEmitterPositions` must be
  empty: a GPU emitter takes its place from an Emitter Matrix (UnsupportedBinary otherwise).
- One program delivery on its own (an engine asset made from a single program, outside a package scope) is read by
  `readGpuProgram` / `libera_gpu_payload_read_program` with the same program rules; there are no scope bindings.
  A `.lfxgpu` file is an `LFGE` block ([effect-ir.md](effect-ir.md) 4.3) with that one program: `LiberaGpu.UnrealExport` writes it, and so does
  `gpu_export_bundle` with `lfxgpuPath` (`--gpu-program-export` reads both through the native library); there is no other bundle format.
- Fluid Field grids must equal the grid the fluid's settings give. Ancestor producers come with `parentScopes`
  (1..128, only the last may be null).
- Textures, materials and meshes stay identity strings; the engine resolves them.
- A generated resource or draw binding gives its fluid output as a kind (`GeneratedOutput`, `LIBERA_GPU_OUTPUT_*`).
  The adapters keep that kind and pick the producer's texture by it; none compares output names (#143).
- `LiberaProceduralResource` grew from 72 to 80 bytes (#488, 2026-12-26): `textureOutputs` at its end says for each texture slot whether a
  Procedural Texture or an output of a Fluid 2D feeds it. A host with the shorter struct still gets its 72 bytes and does not learn of the
  fluid. A plugin that needs the field and gets a smaller `structSize` back from an older library says so and names both (Unity:
  `LiberaFxProceduralNative.cs`). The mirror in C# checks the size, and so do `MinimalAdapter.c` and `InteropAdapters` in the native tests.

## Open

1. Draw descriptions: done for all three adapters. Unity reads both through the C ABI since 2026-12-11:
   `libera_gpu_payload_read` (scope programs, fluids, topology draws, generated draw bindings) and
   `libera_gpu_payload_read_program` (a single delivery) replace its C# GPU program reader, manifest checks and
   hashing, and `libera_render_describe` replaces its render configuration reader; Unity only resolves identity
   strings into assets and rejects what it cannot draw. Godot moved onto `describeRender` 2026-12-11: `readDraws`
   takes its descriptions (CPU Sprite / Model / Metaball renderers, Ribbon renderers, targets, Sort Groups, Render View,
   bounds) and only resolves meshes, materials and textures, checks shader uniforms and rejects what Godot cannot
   draw; its GPU sprite materials and models reach the same resolvers as Core's types (`sprites::MaterialSource`,
   `draw::Model`), so Godot reads no render configuration itself. Unreal reads
   both through Core since 2026-12-11: `ReadDraws` takes `describeRender`'s descriptions, and the Spawnable, package
   import, resource keys, fluid prewarm and the GPU effect asset (`readGpuProgram`) take `readGpuPayload`'s programs;
   Unreal only resolves assets, checks material parameters and picks engine materials. Procedural resources moved into
   `describeRender` 2026-12-11 (`Core/Source/Renderer/LbDrawDescriptionProcedural.cpp`, `RenderDescription::procedural`): Core
   decodes each definition (a model as an LFGP packet, see [geometry-plan.md](geometry-plan.md); a texture or material as
   PFX1), checks its inputs (ids 1..128 bytes and unique, three per pixel operation, for a model only the connected ones, finite defaults within 1e6, canonical source ids), material texture slots (Procedural Texture
   producers in the same configuration) and every draw reference (`proceduralModel` only on Model renderers, each
   naming a resource of its kind), and computes the constant identity and retained bytes (64 MiB per configuration without the pixels of textures,
   else InsufficientWork). The `proceduralModel` scene node the
   compiler no longer emits has no place in the block. Unreal, Godot and Unity build from it.
   Since 2026-12-30 (#589) the render configuration of a scope is an `LFDR` block ([effect-ir.md](effect-ir.md) 4.3): the same functions take its bytes, and a game reads no JSON of an effect.
2. Done 2026-12-11: Unreal, Godot and Unity use `FrameInputs`, `scopeEmissionWindow` and Core's sort stack; the box of a draw is `resolveBounds` in all three (since #571; only Auto in Unity adds its padding itself).
3. Done 2026-12-11: `Core/examples/MinimalAdapter` (C, C ABI only) plays fixtures and compares its log with
   `expected/*.log`; `advanceFrame` / `libera_frame_inputs_advance` run publish → advance → drain in one call, with
   the C ABI drain outside the registry lock.
4. Done 2026-12-11: live preview is selected by the engine definition JSON (`preview` block). Live Game is in Core
   (`host/LbLiveGame.h`, C ABI `Live.h`); Unreal and Godot use the C++ API, Unity the C ABI. Applying
   a transfer to the next spawned instance of a game's own effect (not only session-owned playbacks) is #141:
   phase A (Core registry `host/LbAssetOverrides.h`, C ABI `Package.h`, the endpoint's
   `asset-override` / `asset-revoke` / `asset-revoke-all`, package asset identity, editor Transfer, Unreal glue) is
   done; Unity (C ABI) and Godot (C++) glue are phase B. See `docs/design/live-game-sessions.md`, "Asset overrides".
