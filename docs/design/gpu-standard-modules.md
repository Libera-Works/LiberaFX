# GPU standard modules (#175 box 5, #170 on the GPU)

The CPU standard modules (#170, `Editor/Services/Assets/CpuParticleModuleLibrary.Common.cs`) are locked Graph Groups of CPU
nodes. GPU particles run kernels on the shared interpreter, so they cannot host those groups. This note records how
the same modules reach GPU particles.

## Decisions

**(a) DSL snippets, no format change.** `Converter/Gpu/GpuModuleLibrary.cs` holds one kernel-text snippet per
module, for its stage (Spawn or Update), with named settings and the same math as the CPU module. A snippet is ordinary
kernel text: `GpuDsl` compiles it like text the user typed. There is no runtime change, no new opcode, no new group
format and no new package field.

- Settings become literals. Setting names are the CPU module's setting names (checked by `--gpu-modules`), so a
  settings table can move between the two.
- Local `let` names are prefixed per placement (`$` in the template), so several modules, and the same module twice,
  join into one kernel text (`GpuModuleLibrary.Compose`).
- `Writes` lists the attributes a snippet writes, read from its template.

**(b) Random modules: the same values (#213).** Initialize Particle, Add Velocity, Add Velocity from Point, Size over
Life and Rotation Rate draw `random(@Seed, n)`, where n is the CPU module's Sample Index (1000 up). Size over Life repeats
Initialize Particle's draw (1001), as on the CPU. Since #213 the GPU and the CPU share one random rule and the particle
Seed (docs/design/shared-random.md), so a GPU particle gets the values its CPU twin of the same birth order gets.

**(c) No editor menu yet** (features before UI). The library, the MCP tool `gpu_modules` (list, or one joined text
with settings, ready for a `gpu_apply_plan` text edit), the docs and the `GpuStandardModules` sample. An "Add module"
menu in the GPU kernel editor is UI-phase work, proposed as its own issue.

## Coverage

| CPU module | GPU |
| --- | --- |
| Initialize Particle | Snippet (Spawn). No Mass: GPU particles have no inverse mass. |
| Sphere, Box, Torus Location | Snippets (Spawn), which add the place to Position; no Normal output. They took over from the kernel operators Emitter Box, Sphere and Circle (#192). The surface of a sphere is Inner Radius Ratio 1, a circle is a torus with Minor Radius 0. |
| Add Velocity, Add Velocity from Point, Inherit Velocity | Snippets (Spawn). Inherit Velocity uses `emitterDeltaPosition / dt`. |
| Size / Color / Alpha / Velocity / Rotation over Life, Rotation Rate | Snippets (Update). No Scale Curve or Alpha Curve: add an FCurve in the kernel graph. |
| Size by Speed, Color by Speed, Limit Velocity, Point Attraction Force | Snippets (Update). |
| Kill in Sphere, Kill in Box | Snippets (Update): Lifetime becomes 0, as Life on the CPU. |
| Spawn per Unit Distance | The CPU module itself: GPU particles are spawned by the same CPU Emission graph. |
| Camera Offset | The CPU module itself, in the renderer's Render Graph. |

## Copies, until a Graph Group can stand in a kernel

Every text in `GpuModuleLibrary.cs` is a second copy, written by hand, of a CPU module: Initialize Particle; Sphere, Box and Torus
Location; Add Velocity; Add Velocity from Point; Inherit Velocity; Size, Color, Alpha, Velocity and Rotation over Life; Rotation Rate;
Size by Speed; Color by Speed; Limit Velocity; Point Attraction Force; Kill in Sphere; Kill in Box. With #360 a Graph Group can stand in a
kernel; the CPU module and its text then become one, and these texts go. The groups must then also give what a text leaves out or does
differently today: Mass, the curves, the Normal output of the Location modules, and writing to an attribute instead of to an output.
Cone Location, Mesh Shell and the older force modules have no text.

## Parity check

The `GpuStandardModules` sample runs one module stack on a CPU row (CPU modules) and a GPU row (snippets), 2 m apart in
Z: Initialize Particle (random Life 2–3 s, Size Random 0.3, rotation ±45°; #213), Point Attraction Force, Limit Velocity, the
position step, Velocity over Life, Color over Life (fades), Size over Life and Rotation over Life.

- .NET `Converter/Gpu.Tests`: the places of the Location snippets equal the CPU modules' formula for 256 seeds.
- .NET `--gpu-modules`: every snippet compiles alone, with changed settings and twice in one kernel; the settings are
  named as on the CPU; every #170 module has a snippet or is shared; the sample compiles and the CPU row runs.
- Engines (`--gpu-modules-fixtures`): the effect they play is the sample with Sphere, Box and Torus Location added at Spawn (their places
  add up on the row's Position; `GpuModulesWithLocations`). The sample itself keeps its plain rows. After 60 frames, each GPU particle (moved back by the row offset) matches the
  nearest CPU particle. Measured: Unreal and Unity 4.8e-7 m, color 1.2e-7; Godot 2e-7. Tolerances: 2e-3 m, 2e-3 color,
  1e-3 size.
  - Unreal `Libera.Runtime.GpuModules`
  - Godot `gpu_modules_smoke` (mobile, forward_plus)
  - Unity `LiberaGpuModulesVerification`

Random modules are checked by the same comparison: the sample's random Life, size and rotation give each GPU particle the
CPU values of its birth order (decision b, #213). `--gpu-modules` also checks the CPU row's Life against the rule as Core
computes it (`libera_random_*`, #291).
