# GPU backends and the portable Core Runtime

The Core Runtime remains required for an effect. It owns CPU execution, signals,
object lifetimes and package scopes. A GPU backend executes the `GpuParticle`
programs attached to those scopes; it is not an alternative Core Runtime. The
authoring compiler validates and lowers the graph to common typed GPU IR before
an engine adapter consumes it.

## Every engine runs every operation

Unreal, Unity and Godot run the same validated LGPK packets on one interpreter, written once in
`Core/Shared/Shaders/GpuParticle/GpuParticle.lsl` and `GpuShared/GpuInterpreterCore.lsl` and generated for each engine. The
instructions are the enum `GpuInstructionOpcode`, generated from `Editor/Assets/Vm/Operations.json`. So there is **no list of
operations or resource kinds per engine** (#392: the hand-written one said that Unity and Godot have no Fields, Point Sets and
Scene Depth, long after they had them). Three things keep this true:

- `Tools/Write-VmOperations.py --check` fails when the particle interpreter has a case that is no instruction, or an
  instruction has no case there.
- The engines' shader files are generated from the one source, and their check fails when one is out of date.
- Core refuses a package with an instruction that the engine does not have, and names the node pack.

An operation counts as working in an engine only when a test in that engine plays it. For those that need something from the
engine:

| Operations | Unreal | Unity | Godot |
|---|---|---|---|
| `SampleField`, `FieldInside` (a fluid's fields) | `Libera.GPU.Fluid2D.GeneratedFieldConsumers` | `LiberaFluid2DFieldConsumersVerification` | `fluid_2d_field_consumers_smoke` |
| `WorldField` | `Libera.Runtime.WorldField` | `LiberaWorldFieldVerification` | `world_field_smoke` |
| `SceneDepth`, `SceneCollide` | `Libera.Runtime.SceneDepth` | `LiberaSceneDepthVerification` | `scene_depth_smoke` |
| `PointSetSample`, `PointSetRead`, `PointSetCount` | `Libera.Runtime.PointSetGpu` | `LiberaPointSetGpuVerification` | `point_set_gpu_smoke` |
| `EmitEvent` | `Libera.Runtime.GpuEventPoints` | `LiberaGpuEventPointsVerification` | `gpu_event_points_smoke` |

What a **renderer** of an engine cannot draw (Godot Compatibility has no GPU particles at all) is in the engine definitions,
`Editor/Assets/Engines/<engine>.json` ([target renderers](design/target-renderers.md)); `gpu_describe` of the MCP server
answers from there.

The converter checks two limits that are the same everywhere (`GpuProgramBudget`): 512 register words per kernel, and 256 MiB
for the particles, custom attributes, registers and packets of a program. An engine may add limits for device resources or for
all effects together.

## ABI, resources, and ownership

- LGPK (version 1) is little-endian: a 64-byte header, 32-byte instructions and a
  constant pool (#225; the format is in `docs/design/vm-typed-values.md`, "#225: the
  concrete GPU format"). An instruction number is a key into the `operators` list beside
  the packet (full names, `libera.nodes.gpu/Add`), and the header's word 6 is the hash of the
  instruction tables it was compiled against. Core turns names into the engine's numbers
  once, at load, and refuses a package whose table differs, naming the node pack (#294). Registers are 32-bit words, word-major in a `uint` buffer
  of capacity × register words. `CompiledRegisterKernel` and `GpuEncodedKernel` are
  the authoritative encoder; do not marshal host-language structs directly. The shared particle stride is 80 bytes
  (`ParticleAbi`), and the exported dispatch width is 64 threads.
- Extended attributes use a deterministic uint sidecar with typed bit decoding,
  included in the work-memory budget. Program metadata (version 1) always describes
  its stride and fields; the LGPK header records the stride at byte 52 (zero when
  there is no sidecar) and uses attribute slots 12 onward as sidecar word offsets.
  See [particle materials](particle-material.md)
  for renderer links, stable field identities and verification scope.
- Resolve each declared resource by its binding in the selected project. Do not
  substitute a same-named asset. `FlowMap2D` stores linear RG vector data,
  decoded to signed XY with linear-clamp sampling. World projection uses the
  authored axis pair and bounds; UV mode consumes authored UVs.
- The engine adapter owns the GPU buffers and resolved resources. Portable
  workers never call engine graphics APIs. The compiler requires Spawn before
  Update and all simulation kernels before rendering. Preserve the authored
  order within each phase, and make writes visible to later dispatches and
  draws according to the host graphics API. Draws consume the simulated state;
  they do not mutate it. Successful submission is not a GPU fence.
- Reject incompatible versions, unknown instructions and missing bindings before replacing
  an active program. Do not reinterpret a failed GPU program as CPU playback.

## Connecting an engine adapter

These are responsibilities, not shared GPU function pointers or a C++ binary
plugin ABI. The public C++ integration point is `Core/include/liberafx/engine/Host/LbSpawnableHost.h`.
Link the portable Core into the host and use one `SpawnableHost` for each
playing package, including mixed or entirely GPU-rendered effects.

| Phase | Portable Core / engine boundary |
|---|---|
| Admit | Load the `.lfxp` via `loadSpawnablePackage`. Resolve its GPU payloads and binds, validate versions, resources and limits, and prepare a replacement before retiring the current effect. |
| Advance | Capture inputs on the host owner thread. Advance Core; once its job is complete, consume scope start/stop events and read root or child values from that same host. Key child state by `(containerId, instanceId)`, not only the authored GPU node ID. |
| Submit | Advance each eligible scope on the engine's permitted thread. Submit simulation before rendering, with engine-owned barriers/lifetime. GPU draw Matrix, when present, changes draw placement and bounds, not spawn/update positions or FlowMap. A topology draw builds its points in effect world with its own draw rows times the system's Draw Matrix, except one flagged `LIBERA_GPU_TOPOLOGY_DIRECT` (drawn by a Direct Draw): its own rows alone (one Draw Matrix per point, the drawer's). |
| Retire | Stop issuing work for a retired scope. Retain buffers, bindings and materials until previously submitted GPU work can no longer reference them. Report errors to the host; never fall back to CPU or swallow a rejected GPU payload. |

Unreal validates LGPK packets in `ULiberaGpuEffectAsset::ValidateProgram`,
submits simulation on the render thread, and renders billboards in its view
extension. Unity 7 validates imported shader metadata, kernel entry points,
thread-group sizes and resource bindings in `LiberaGpuParticleRuntime`. Its
source hash check is Editor-only; an exported game must carry the imported
shader and matching metadata together. Unity submits compute and draw work via
engine APIs and retires in-flight resources separately. Godot has a
global RenderingDevice LGPK interpreter on the render thread. A GPU pass
publishes particle state to an RGBA32Float texture sampled by the MultiMesh
billboard shader; normal playback does not read particle state to CPU.
Root and child scopes own separate buffers/textures and read their own authored
draw Matrix rows. Fixed-capacity draws bypass CPU bounds culling, and command
processing currently synchronizes the main/render threads. This is a basis for
resource sharing, not implemented cross-container field binding. See the
[Godot integration guide](../Plugins/Godot/USAGE.txt) for
admission limits and device verification.

## Adding and distributing a backend

Write an engine definition ([custom engine](site/custom-engine.md)): its `renderers` say what each of them can draw. There is
nothing to register in the converter. An own engine gets the same `.lfxp` and runs the packets of its GPU programs on the
shared interpreter, generated for its shader language, so it has every operation once that runs. A host that writes its own
interpreter must implement all of them and check packet ranges at the runtime boundary. Link the portable Core,
connect scope start/stop to the host GPU adapter, and run the canonical fixtures
in `Converter\Gpu.Tests` before comparing readback on the intended engine and
graphics backend. Distribute the Core package and engine-imported artifacts
together; do not require the authoring project's paths or source files at
runtime. Package format, LGPK ABI, and engine build
compatibility are separate checks. Incompatible versions must fail admission
rather than be guessed from available fields.

The canonical exporter supplies typed math, noise and FlowMap inputs and
reference outputs. Use Unity's `LiberaGpuMathNoiseVerification.Run`, Unreal's
`Libera.GPU.Compute` automation cases, and Godot's
[canonical Vulkan harness](../Plugins/Godot/Tests/GPU_CANONICAL.txt)
for device readback. Test draw placement separately with billboard framebuffer
tests. Compiler tests alone do not establish device parity. Standalone engines
and console SDKs are not covered by these tests. For a console target, validate the actual target
engine's shader compilation, build/cook and device execution before advertising
support.

On Windows, Unreal 5.7 passed the `Libera.GPU.Compute` suite on both D3D11
and D3D12/SM6, including spawn/update, canonical math and noise, and FlowMap
readback. `Libera.GPU.Render.BillboardFramebuffer` also passed on both RHIs.
D3D12 diagnostic readback submits the RHI work before polling for completion;
production dispatch does not wait on these diagnostic fences.

See the [Unity GPU guide](../Plugins/Unity/GPU-USAGE.txt) and
[Unreal integration guide](../Plugins/Unreal/USAGE.txt) for
engine-specific fixture and runtime instructions.
