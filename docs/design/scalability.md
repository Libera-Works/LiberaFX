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
preparedHostPool = 128          ; most playbacks one prepared pool grows to (#153; default 1024)
preparedPoolMemoryMiB = 64     ; all prepared pools of a world together (#153; default none)
preparedPoolIdleTrimSeconds = 30 ; grown pools shrink after this many quiet seconds (#153; default off)
maxCpuParticles = 20000        ; #233 budget: live CPU particles of running effects (number or unlimited)
maxGpuParticles = 200000       ; #233 budget: GPU particle slots
budgetEffects = 200            ; #233 budget: running effect instances; [budget.<Group>] effects/cpuParticles/gpuParticles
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
- **Live:** the tier is part of the world context read every step. Scalability nodes re-evaluate when it changes. Quality Branch keeps its signal semantics (it compares when a signal arrives); since #361 no list offers it, and Branch with a Compare of Quality Tier is what authors use ([value-logic.md](value-logic.md)).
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
- Engines: Unreal `ULiberaGpuEffectRuntime::SetQualityTier` from `StageUpdate` (`ULiberaSpawnableComponent::AccessHost`, `hostQuality`: the host's tier — the game's, else the project's default baked into the package, else High, #146) into `FLiberaGpuFrame::QualityTier`; Unity `LiberaGpuParticleRuntime.SetQualityTier` from the render scope (component reads `LiberaFxQuality.Read`, the game's tier, else `libera_spawnable_host_quality_tier`, #146); Godot `PackageGpuRenderer::setQualityTier` from the host's `hostQuality()` before each advance. Packet validators accept uniform 22 (Float).

### Render Graph inputs (done)

A Render Graph is evaluated per renderer × view × particle, on two paths; both follow the same tier as the simulation:

- **CPU** (`RenderGraphEvaluator`, a VFX VM instance): `RenderGraphEvaluator::setQuality(const HostQualitySnapshot&)` forwards to `Instance::setHostQuality`; C ABI `libera_render_graph_set_quality(graph, availability, tier, source, serial)`. Without a snapshot (or when the tier is not Known) the graph reads High. Engines call it next to `setView`/`setContext`: Unreal CPU sprites/models/metaballs (`SetLiberaRenderGraphQuality`, `ReadLiberaQualitySnapshot`) and ribbons; Unity `LiberaFxRenderGraph.SetQuality` with the host's last accepted snapshot (`NativeSpawnableHostBase.HostQuality`) in CPU particles/models/metaballs/ribbons; Godot renderables/metaballs/ribbons with `SpawnableHost::hostQuality()` (the player's `quality_tier_override` in Godot). The ribbon adapter has `Geometry::setQuality`.
- The compiler's value-type record of the Scalability instruction now lists its two constant inputs (Vector4 + Float); before, a Render Graph with Scalability failed the native loader with InvalidBinary (other package-format programs write the same record).
- **GPU** (`GpuRenderGraph.cs`): the Scalability node lowers to `GpuOp.Scalability`, and `GpuRenderKernel.Compile` runs `GpuScalabilityLowering.LowerKernel`, so the render kernel reads the `qualityTier` uniform (render slot 22) through the same select chain; Quality Tier reads the uniform. The gpu-render-graph constants gain `QualityTier` (uint) after `Rows` (tier + 1, 0 = not provided, read as High; Godot's std140 block grows to 160 bytes). Unreal passes `FLiberaGpuState::QualityTier` (the tier of the last simulated frame) through `FLiberaGpuRenderView`; Unity sets `_QualityTier` on the render kernel; Godot writes `emitter.qualityTier` at offset 144. The three render-packet validators accept uniform 22.
- **Not covered:** Custom Topology rule graphs (GPU: rejected at compile, the topology shader has no tier; CPU: High) and Point Set colour rules (evaluated when the set is built, High).

## Over the limit

CPU and GPU behave the same: spawns beyond a capacity or a profile limit are **dropped**, the effect keeps running, and the drop is **counted** and reported once (per effect and kind) as a warning. A number of births that makes no sense (not whole, below 0, not finite) does not stop the effect either (#581, `preview-report.md`).

The counters, the limit registry they cite and the per-effect statistics (CPU time, particles, bytes, engine reports) are in `limits-and-costs.md` (#128, #94 §6, done 2026-12-11).

## Registry, importance and actions (stage 2)

Done as the opt-in budget (#233, quality-lod.md §8.3): unlimited by default; per tier and group limits in the profile.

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

- Done: profile parser (`LbRuntimeProfile`, C ABI `Package.h`); engines load a profile (Unreal `Config/LiberaFx.lfxprofile` or `SetLiberaRuntimeProfileText`, Unity Runtime Profile TextAsset or `LiberaFxRuntimeProfile.SetText`, Godot `runtime_profile`) and apply maxEffects (shared world), preparedHostPool (#153: the most hosts a prepared pool grows to) preparedPoolMemoryMiB (#153: budget shared by a world's prepared pools) and preparedPoolIdleTrimSeconds (#153: automatic shrinking, off by default; Trim APIs in every engine), max active / memory per template; Scalability and Quality Tier nodes as built-in custom nodes (`CustomNodeInvocation::quality`, late-pure so they follow the live tier) usable wherever the VFX program runs (effect graph, CPU particle stages); editor Quality selector (`preview_quality` control; Unreal/Unity override, Godot `quality_tier_override`); Godot tier from `quality_tier_override`; counted drops on CPU (spawns, events, signals) with a once-per-kind engine warning; Scalability and Quality Tier in GPU programs (GPU op + `qualityTier` uniform, live tier from all three engines; see "GPU programs"); Scalability and Quality Tier in CPU and GPU Render Graphs (see "Render Graph inputs").
- Done (#153 survey, 2026-12-14): what a prepared host held at a maximum size without using it. Per-particle VMs no longer carry the root's Point Set count arrays (`Instance` keeps pointers to the world's counts) and exist only for a stage without a shared VM; host spawn queues size their capture lanes to the template's inputs (was 256 lanes x 128 commands, 1 MiB a template); Point Attributes scratch lives only for a run; Game IO event rings exist only with output ports; tagged CPU and GPU sources are written straight into the World Field frame (no per-world staging sized to the capacity); static procedural Point Sets (not animated, no Engine Texture) are shared between hosts by their table bytes. Per default-pool host: Field Noise Sphere 3.4 -> 1.5 MB, Cpu Logo Morph 4.1 -> 0.8 MB, Fireworks sample 2.3 -> 0.34 MB, Cpu Collide Rain 28 -> 10 MB (`PreparedPoolMemoryTests` survey; `liberafx_small_effect_benchmarks` with `LIBERAFX_TRACE_LIVE` lists what is held by call site). Kept: CPU particle columns and per-slot VMs at the authored capacity (prepared hosts must not allocate while playing), fluid grids (authored size, pooled, #123), topology and World Field buffers (sized to the data each frame).
- Not yet: Scalability in Custom Topology rules and Point Set colour rules (read High); per-profile overrides on the node; the remaining profile keys (particle counts, field memory, constraint iterations) are parsed but not applied; `fluidMemoryMiB` caps the fluid grid pool (live + idle grids, `fluid-prealloc.md`, #123); Godot applies only the host options (it has no prepared pool or shared world setting yet).

