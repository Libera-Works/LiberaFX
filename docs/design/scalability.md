# Scalability and budget (#109)

Status: design, 2026-12-10. Stage 1 is being implemented. LOD and effect optimisation patterns are in `effect-lod.md`.

## Model: two axes and one node

| Part | Who sets it | Where it lives | Changes at runtime |
|---|---|---|---|
| **Platform profile** | the game team, per platform | an engine project file (`.lfxprofile`), not in packages | no (chosen at startup) |
| **Quality tier** | the game (options menu, platform default) | the runtime world | yes, any time |
| **Scalability node** | the effect author | the package (value tables) | follows the tier and the profile |

The same package runs on every platform: the profile sets the hardware limits and the default tier; the tier picks the author's values.

## Platform profile (`.lfxprofile`)

An INI-like UTF-8 text file. Core parses it (`libera_runtime_profile_parse`); the three engines only choose which file to load, so the format is identical everywhere.

```ini
; LIBERA FX platform profile
[profile]
name = Handheld                ; matched by Scalability node overrides
defaultTier = Medium           ; Low | Medium | High | Ultra | Cinematic

[limits]
maxEffects = 256               ; live effect instances in a world (EffectWorldOptions.maximumEffects)
maxActivePerTemplate = 16      ; SpawnableHostOptions.maxActivePerTemplate
memoryPerTemplateKiB = 2048    ; SpawnableHostOptions.memoryBudgetBytesPerTemplate
preparedHostPool = 128
maxCpuParticles = 20000        ; whole world; spawns beyond it are dropped and counted
maxGpuParticles = 200000
fluidMemoryMiB = 64
fieldMemoryMiB = 32
constraintIterations = 8       ; upper bound for Constraint Solver iterations (#108)

[tier.Low]                     ; optional per-tier caps on top of [limits]
maxCpuParticles = 8000
```

Rules:
- Unknown sections and keys are ignored with a warning (forward compatible); a malformed value is an error that names the line.
- Missing keys keep today's built-in defaults, so no profile = today's behaviour.
- Where engines look: Unreal `Config/LiberaFX/<Platform>.lfxprofile` (platform name from the target platform, fallback `Default.lfxprofile`); Unity `StreamingAssets/LiberaFX/<platform>.lfxprofile` chosen by the settings asset; Godot `res://liberafx/<feature tag>.lfxprofile`. A project setting can force one file.

## Quality tier

- The existing tiers: Low, Medium, High, Ultra, Cinematic (`HostQualityTier`), plus "not provided".
- Set with the existing ABI (`libera_instance_set_quality`, `libera_spawnable_host_set_quality`); the profile's `defaultTier` applies when the game sets nothing.
- **Live:** the tier is part of the world context read every step. Scalability nodes re-evaluate when it changes. Quality Branch keeps its signal semantics (it compares when a signal arrives).
- Godot passes the real tier (today it always passes "not provided").

## Scalability node

- **Kind** `Scalability`, group Logic. Parameters: five values (Low … Cinematic), the value type (Float, Int), optional per-profile overrides (`profile name → five values`).
- Output `value` = the value for the current tier (after the profile override); output `tier` = the tier index 0–4.
- Usable anywhere a parameter value is: CPU particle graphs (spawn rate, counts, sizes), GPU programs, Render Graph inputs (material simplification), Fluid/Metaball resolution parameters that are read at runtime.
- **Package:** a small table per node (5 floats + overrides by profile name). The profile name is matched at load, so the runtime only selects by tier.
- **Capacity:** buffers are sized by the authored capacity (the largest case); Scalability only reduces what is used. Re-allocating on a tier change is not done (no hitches when the player changes options).

### GPU programs (done)

- Authoring op `GpuOp.Scalability = 63`: no inputs, `Value` = five tier values, Float result; DSL `scalability(l, m, h, u, c)` (five number literals). Uniform `qualityTier` (Float, slot `GpuUniformSlot.QualityTier = 22`), Spawn and Update kernels only.
- `GpuScalabilityLowering` (after the goal ops in `GpuCompiler.Compile`) replaces the op with one `qualityTier` read (shared with an authored read) and four `LessThan` + `Select`, so packets keep the existing opcodes; equal values fold to one constant.
- The gpu-particle constant block gets `QualityTier` (uint) in the padding before `EmitterPosition` (still 128 bytes, push constants on Godot): **tier + 1, 0 = not provided**, which the interpreter reads as High. A dispatch path that never sets it therefore reads High, matching the CPU rule.
- Engines: Unreal `ULiberaGpuEffectRuntime::SetQualityTier` from `StageUpdate` (`ReadLiberaQualitySnapshot`, Known tier else High) into `FLiberaGpuFrame::QualityTier`; Unity `LiberaGpuParticleRuntime.SetQualityTier` from the render scope (component reads `UnityHostQuality`); Godot `PackageGpuRenderer::setQualityTier(quality_tier)` before each advance. Packet validators accept uniform 22 (Float).

### Render Graph inputs (plan, not done)

A Render Graph is evaluated per renderer × view × particle, on two paths that both lack the tier today:

- **CPU** (`RenderGraphEvaluator`, a VFX VM instance): the built-in Scalability custom node already compiles into a Render Graph, but the evaluator's instance never receives a quality snapshot, so it reads High. Plan: `RenderGraphEvaluator::setQuality(const HostQualitySnapshot&)` forwarding to `Instance::setHostQuality`, a C ABI `libera_render_graph_set_quality`, and one call per frame next to `setView`/`setContext` in every engine renderer that owns an evaluator (Unreal CPU sprites/models/metaballs, Unity `LiberaFxRenderGraph`, Godot renderables/metaballs, ribbon adapter, point rules and custom topology in Core).
- **GPU** (`GpuRenderGraph.cs` lowers VFX nodes to a render kernel): map the Scalability custom node to the same select chain on a render uniform, add `qualityTier` to `GpuRenderKernel`'s uniforms (render slot 22 is free there), a `QualityTier` constant in `GpuRenderGraph.shader.json`, and set it in the three engines' render-kernel dispatches (and in the validators' render uniform ranges, today `1` or `13..21`).

## Over the limit

CPU and GPU behave the same: spawns beyond a capacity or a profile limit are **dropped**, the effect keeps running, and the drop is **counted** and reported once (per effect and kind) as a warning. Today CPU stops with an error (`InsufficientWork` / `QueueRejected`); that becomes the counted drop.

## Registry, importance and actions (stage 2)

The world keeps the list of live effects, computes importance per effect and view (distance, screen size, visibility, priority; see `effect-lod.md`), and applies the author's LOD strategies within the budget. When reductions are not enough it ends the oldest effects first (Landmark parts are never reduced).

## Editor

- A **tier selector** in the timeline toolbar previews any tier (editor preview and connected engines).
- A **profile selector** previews a profile's limits and the node overrides (stage 2).
- Cost estimate per system (stage 2); profiler data from the engines (stage 3).

## Stages

1. **Stage 1:** profile parser in Core + C ABI; engines load the file; Scalability node (CPU, GPU, Render Graph) with live tier; Godot tier fix; counted drops on CPU; editor tier preview; docs and tests.
2. **Stage 2:** registry and importance, LOD roles and strategies (`effect-lod.md`), eviction oldest first, profile preview, cost estimate.
3. **Stage 3:** profiler data and GPU timing from the engines.

## Stage 1 progress

- Done: profile parser (`LbRuntimeProfile`, C ABI `LbInteropProfile.h`); engines load a profile (Unreal `Config/LiberaFx.lfxprofile` or `SetLiberaRuntimeProfileText`, Unity Runtime Profile TextAsset or `LiberaFxRuntimeProfile.SetText`, Godot `runtime_profile`) and apply maxEffects (shared world), preparedHostPool, max active / memory per template; Scalability and Quality Tier nodes as built-in custom nodes (`CustomNodeInvocation::quality`, late-pure so they follow the live tier) usable wherever the VFX program runs (effect graph, CPU particle stages); editor Quality selector (`preview_quality` control; Unreal/Unity override, Godot `quality_tier`); Godot tier from `quality_tier`; counted drops on CPU (spawns, events, signals) with a once-per-kind engine warning; Scalability and Quality Tier in GPU programs (GPU op + `qualityTier` uniform, live tier from all three engines; see "GPU programs").
- Not yet: Scalability in Render Graph inputs (plan above; CPU Render Graphs read High today); per-profile overrides on the node; the remaining profile keys (particle counts, fluid/field memory, constraint iterations) are parsed but not applied; Godot applies only the host options (it has no prepared pool or shared world setting yet).

