# Standard modules in GPU kernels (#175, #170, #360)

The standard modules (`Editor/Services/Assets/CpuParticleModuleLibrary*.cs`) are locked Graph Groups of ordinary nodes. A GPU particle uses the
same groups: a card in its Spawn or Update kernel ([graph-group-inputs.md](graph-group-inputs.md), part A). There is one definition of each module.

Until #360 a kernel could not have a group, so a second library held each module as a piece of kernel text. The user does not want to maintain both
(2026-12-23), so that library and its MCP tool `gpu_modules` are gone. Kernel text itself stays.

## Rules

- **Same values.** A module gives in a kernel what it gives in a stage of a CPU particle, random draws included: both share one random rule and the
  particle's Seed (#213, [shared-random.md](shared-random.md)), and the module has the Sample Indices (1000 up).
- **Particle Stage Input** in a module reads the attributes of the GPU particle: Life is Lifetime. **Emitter Input** gives Emitter Matrix, Delta Matrix and Effect Time;
  Seed, Rate and Capacity are not known to a kernel and are an error that names the pin.
- Initialize Particle has the output **Inverse Mass**. A GPU particle has no mass, so it stays without a wire and costs nothing.
- **Sphere, Box and Torus Location** take the place of the kernel operators Emitter Sphere, Box and Circle (#192). The outputs are a place and a normal; the kernel adds
  the place to its Position. The surface of a sphere is Inner Radius Ratio 1, a circle is a torus with Minor Radius 0.
- **Spawn per Unit Distance** belongs in the Emission graph and **Camera Offset** in the renderer's Render Graph, which both kinds of particles share.

- **Cost:** see [graph-group-inputs.md](graph-group-inputs.md#e-standard-modules).

## Checks

- .NET `--gpu-modules`: each module in a kernel against the same module in the Update of a CPU particle, with its numbers and with other settings; Inherit
  Velocity with an emitter that moved; the sample `GpuStandardModules` compiles and its CPU row runs.
- Engines (`--gpu-modules-fixtures`): the sample, with Sphere, Box and Torus Location added at Spawn and a Wave on the size (`GpuModulesForEngines`), runs one stack of modules on a CPU row and a GPU row, 2 m apart in Z: Initialize Particle (random Life 2–3 s, Size
  Random 0.3, rotation ±45°), Point Attraction Force, Limit Velocity, the position step, Velocity over Life, Color over Life (fades), Size over Life and Rotation
  over Life. After 60 frames each GPU particle, moved back by the row offset, matches the nearest CPU particle. Tolerances: 2e-3 m, 2e-3 color, 1e-3 size.
  - Unreal `Libera.Runtime.GpuModules`
  - Godot `gpu_modules_smoke` (mobile, forward_plus)
  - Unity `LiberaGpuModulesVerification`
