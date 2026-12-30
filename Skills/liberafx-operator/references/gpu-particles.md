# GPU particles

GPU Particles are authored as typed kernels (Spawn, Update, renderers) in their own Flow and workspace, not as CPU
Spawn/Update graphs.

- A GPU program has no initial burst of its own: when building a graph by hand, give the GPU Particle an Emission
  child (Initial Burst / Emitter Rate). One without it gets the default Emission, filled from the state's rate and
  initial burst, when opened or compiled.
- When to use a rate, a burst or a Signal: [particles](particles.md#births).
- `gpu_describe` first: operation arities, attributes, limits and the edit schema. Then `gpu_read_program`, and
  `gpu_apply_plan` with `requireValid: true` for one undoable edit. A node's `op` is the full name `gpu_describe`
  lists (`libera.nodes.gpu/Add`), never `Add`; kernel text keeps its function names.
- The standard modules (and any Graph Group of the library) go into a kernel as one card: `group-add` in
  `gpu_apply_plan` with `groupAsset` (ids from `libera_graph_list_modules`), then wire its pins like any node. The
  kernel's text is read-only while it has a group.
- Random modules give the values they give in a CPU particle: both share one random rule and the particle Seed (system
  Seed + birth order; GPU system Seed via the `seed` edit of `gpu_apply_plan`, default 1). GPU `random(seed,
  sampleIndex, stream)` equals a CPU Random Scalar with that Seed and Sample Index (and Node Seed = stream / 65536).
  Every instance mixes its instance seed into the system Seed on CPU and GPU (instances vary; same seed = same result;
  Effect Graph and Emission Random nodes mix it too). Spawn per Unit Distance and Camera Offset: use the CPU modules
  in Emission and in the Render Graph (sample GpuStandardModules).
- A GPU Particle reads at most 4 textures (compile error `TextureSlots`, limit `gpu-texture-slots`): authored
  textures, Flow Map and Fluid 2D fields, Fluid 3D volume fields and Scene Depth each take one. Read fewer fields or
  split the GPU Particle.
- `gpu_create_particle` creates a valid starter; `gpu_open_workspace` opens the workspace for the user.
- `gpu_compile`, `gpu_export_source` and `gpu_export_bundle` validate or return source for the caller; they do not
  execute anything on the GPU. With `lfxgpuPath`, `gpu_export_bundle` also writes a particle as a
  `.lfxgpu` file, which imports as an Unreal GPU effect asset.
- `gpu_runtime_status` reads the engine's last actual GPU feedback. Capacity is not a live particle count.
- Goals on GPU (see `gpu_describe` → `goal`): declare custom attributes with `attribute-add` (`Target` Float3,
  `TargetColor` Float4, `Home` Float3) and write Target/TargetColor in the Spawn kernel; a declared `Home` records the
  Spawn position by itself (the Update kernel may move it: `@Home += ...`). Ops `Spring` (acceleration: multiply by
  deltaTime and add to Velocity with other forces), `Arrive` (position) and `ArriveProgress` (eased 0..1). Their
  unconnected inputs are constants, so wire Position, Velocity, Age and the attribute reads explicitly in a plan.
- Ropes and cloth on the GPU: [constraints](constraints.md#gpu-particles).
