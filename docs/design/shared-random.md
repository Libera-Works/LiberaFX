# Shared random rule (#213)

Status: decided 2026-12-15 (user: CPU and GPU match value for value). Public pages: `docs/site/gpu-particles.md#random`,
`docs/site/cpu-particles.md`. Where the seed of a play should come from (a seed for the whole game, not built yet):
[game-seed.md](game-seed.md).

## The rule

One definition, `Random.lsl`, for the GPU and the CPU (#395), checked against known answers:

| Where | File | Test |
| --- | --- | --- |
| CPU (Core) | `LbRandom.generated.h`, the text of `Random.lsl` as C++ (`Core/Source/Math/RandomCpp.cmake`); used by `LbSeeds.h`, `Core/Source/Math/LbRandomMath.h`, `Core/Source/Math/QuaternionRandom/LbRandomMath.cpp` | `liberafx_quaternion_random_tests`, `liberafx_random_current` |
| GPU interpreter (shader SDK) | `Core/Shared/Shaders/GpuShared/Random.lsl` | engines, through the module sample |
| Tools (compiler constants, tests) | `Converter/Gpu/GpuRandom.cs` holds the reserved samples and streams only; values come from Core over the C ABI (`libera_random_*`, #291) | `LiberaFx.Converter.Gpu.Tests` "Shared CPU/GPU random rule" |

- `mix(x)`: the 32-bit integer mixer every LIBERA FX hash already used (`x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15;
  x *= 0x846ca68b; x ^= x >> 16`).
- `word(seed, sample, stream) = mix(seed ^ mix(sample + 0x9e3779b9) ^ mix(stream + 0x85ebca6b))`.
- `unit(seed, sample, stream) = (word >> 8) × 2^-24`: in [0, 1), 24 bits, so the same number in a binary32 GPU
  register and a binary64 CPU value. The CPU used `word / 2^32` before; the low 8 bits are dropped now.
- Instance system Seed: `word(authoredSeed, instanceSeed, 0x494e5354)` (stream "INST"), full 32 bits. Every system of
  an instance mixes its authored Seed with the instance seed (see "Instance seeds").
- Particle Seed: `word(systemSeed ^ hi32(id), lo32(id), 0x53454544) >> 8`, 24 bits (exact in a float register, so it
  feeds a Random node's Seed input). `id` is the 1-based order of the particle's birth in its system.

Integer operations only (wrapping unsigned 32-bit), so every backend, compiler and platform gets the same bits. Floats
appear only in the last step, an exact conversion of a 24-bit integer.

## Seeds and birth order

- **CPU**: `id` is the system's running particle id (starts at 1, one per spawn). The system Seed is the instance system
  Seed of the CPU Particle's Seed setting.
- **GPU**: the Spawn kernel computes the same id: `SpawnTotal + place in this frame's spawn range + 1`. `SpawnTotal`
  (the uniform formerly called FrameIndex, at the same offset) is the number of particles born before the frame, kept by
  each engine; Unreal's two-part dispatch over the ring wrap offsets it for the second part. The system Seed is the
  program's `Seed` (null = 1, as a CPU Particle), carried in packet header word 15 (byte 60, reserved zero before), so
  no engine reads it. The Spawn kernel mixes it with the instance seed, which the engine passes in the existing
  `EmitterSeed` uniform: `LiberaInstanceSystemSeed(Seed, EmitterSeed)` (`Random.lsl`), the CPU's `instanceSystemSeed`.
- The GPU id wraps at 2^32 (the high word is 0); a CPU system past 4 294 967 295 births keeps counting in 64 bits.
  Effects do not reach that.

## Instance seeds

Decided 2026-12-15 (user, option B: "if the seed is the same, the result is the same"). Each instance of an effect has a
32-bit **instance seed**; every CPU and GPU system of the instance mixes its authored Seed with it (above). So instances
vary, two instances with the same instance seed are identical, and CPU = GPU for the same seed.

| Instance | Instance seed |
| --- | --- |
| The root (the placed effect) | the seed of the play (`docs/design/game-seed.md`): `SpawnableHost::setSeed` / `libera_spawnable_host_set_seed`, until then the effect's own (default 0) |
| A spawned instance whose group has a typed seed | that seed |
| Any other spawned instance | `lo32 ^ hi32` of the generator pool's 64-bit spawn seed (`instanceSeedOf`), from the slot id and container id, `^ domainSeed(seed above it, Domain.Spawn)`, which is 0 for seed 0 |

- Core works the seed out (`SpawnableHost::instanceSeed()`, `libera_spawnable_host_instance_seed`) and publishes each
  spawned instance's seed in the Spawn event's `seed`; engines give that 32-bit value to the instance's GPU programs as
  `EmitterSeed`, and the root's to the root programs. No engine hashes its own seed any more.
- Engine API: Unity `LiberaFxEffect.Seed` (serialized) and `InstanceSeed`; Unreal
  `ULiberaEffectComponent::Seed` (property), `SetSeed`, `GetInstanceSeed`; Godot `LiberaFxEffect.seed`
  (`set_seed`, `get_seed`, `get_instance_seed`). Set it before play: particles already born keep their Seeds.
- A particle system can receive another seed than its instance's (`receivedSeed` in `LbSeeds.h`, header flags 524288 and 1048576):
  0, or one made from the play's truly random number and the instance seed. Core uses it for CPU systems and for the Random nodes of
  the system's Emission (the converter adds the choice × 2^20 to their Node Seed input); engines ask `SpawnableHost::systemSeed`
  for each GPU program.
- Typed seeds are in the package (header flag 32, after the libraries): the effect's own, then per template an optional one.
- Random nodes in an instance's own VM (Effect Graph, Spawnable Group, Emission) mix the instance seed into their Seed
  with the same rule: `seed' = word(seed, instanceSeed, "INST")`. Core gives the VM the seed
  (`Instance::setInstanceSeed`, `CustomNodeInvocation::instanceSeed`) for the root and for each spawned instance; VMs
  without one (particle stages, whose particle Seed already carries it, Render Graphs, Custom Topology, Point
  Attributes, standalone instances) leave the Seed as typed. Checked by .NET `--quaternion-random` (Effect Graph Random
  through an Output Property: seeds 0, 5 (repeats) and the effect's own 9 against the shared rule).

## Node Seed

Each Random node (Random Scalar, Int, Vector3, Unit Sphere, In Sphere) has a **Node Seed** (0..65535, default 0, also an
input pin). It picks the node's own sequence by offsetting the streams of its draws: `stream = nodeSeed × 65536 + lane`
(lane: component 0–2, the sphere draws 0–2, rejected integer draws counting up). Node Seed 0 is the plain rule, so
graphs saved before it draw what they drew. It does not replace the Seed, so the particle's and instance's seeds still
apply. The GPU has no Random node; the same draw there is `random(seed, sample, nodeSeed * 65536u + lane)`. There is no
per-node "ignore the instance seed" yet (`docs/design/game-seed.md`, request 2b).

## Who draws what

| Draw | Seed | Sample Index | Stream |
| --- | --- | --- | --- |
| Random Scalar / Vector3 / Int / Unit Sphere / In Sphere (CPU nodes) | the node's Seed (unconnected in a particle stage: the particle's Seed) | the node's | Node Seed × 65536 + (0, lane, rejection count, 0–2) |
| GPU `random(seed, sample, stream)` | operand | operand (0 if left out) | operand (0 if left out) |
| Standard modules in kernels | particle | the CPU module's (1000 up) | 0 |
| Emitter shapes (the formulas of Emit from Shape: Box, Sphere, Circle) | particle | `0xffffff01` | Box: axis; Sphere: 0 z, 1 angle, 2 radius; Circle: 0 angle |
| Point Set Sample | particle | `0xffffff02` | 3 × Stream setting + 0..2 |
| The particle's random value: CPU material value standard[3], Render Particle Seed, Particle Points UV0.y, GPU sprite channel 19 | particle | `0xffffff03` | 0 |
| Point File, points spread over the faces (when the editor reads the file) | the card's Seed | the point | 3 × the try + 0..2 |
| Point File, a cloud of too many points: which one of each group stays | 0 | the group | 0 |

The sample indices from `0xffffff01` are reserved for built-in draws; the automatic Sample Indices of Random nodes stay
below 2^24.

## What matches and what does not

- The random values match bit for bit. Math after them follows each side's precision: the CPU module graphs work in
  binary64 and store binary32; the GPU works in binary32. `GpuStandardModules` measures the result (engine checks).
- Spawn counts must match for ids to match: both sides take them from the same CPU Emission graph.
- Not changed: noise (`gradientnoise3d` and friends) already shared one formula; procedural textures (`punit`) and
  Fluid seeds are their own draws; the engines' fallback value for a non-procedural CPU sprite (channel 19 without
  material values) is still each engine's own hash of the id.
- Visual change: every random effect looks different from before #213 (prerelease: no old-format readers, past assets
  re-frozen).

## Checked against the determinism rules

`docs/design/time-determinism.md` promises bit-identical CPU results for the same inputs; the rule is stateless and
integer-only, so it keeps that promise and does not depend on the frame rate or on worker count. GPU vs CPU remains "not
promised" for whole results (float precision), but the random draws themselves are now equal.

## Tests

- Native: known answers for `randomWord`, `randomUnit`, `particleSeed`; `particleRandom` (`liberafx_gpu_point_set_tests`).
- C#: the same known answers, `random()` arity and printing, program Seed in header word 15.
- Native: `instanceSystemSeed`, `instanceSeedOf` known answers; Node Seed draws `randomUnit(seed, sample, nodeSeed << 16)`
  and rejects values outside 0..65535.
- C#: the same instance-seed known answers.
- .NET `--gpu-modules`: the CPU row's random Life is the shared rule's value for each particle id, for instance seed 0,
  a game seed 5 (repeats; differs from 0) and the effect's own seed 9, over which the game's wins. `--seed`: the setting, its package data and the seeds of children.
- .NET `--quaternion-random` (Particle Random): two Random Vector3 nodes that differ only in Node Seed draw other
  values, the same Node Seed repeats, and the values are the shared rule's (the GPU `random()` value).
- Unity `LiberaGpuScopedVerification`: two scopes with other instance seeds differ, a third with the first's seed
  matches it, and the GPU particle Seeds equal the CPU rule's `particleSeed(instanceSystemSeed(1, seed), 1)`.
- Engines (`Libera.Runtime.GpuModules`, `gpu_modules_smoke`, `LiberaGpuModulesVerification`): `GpuStandardModules`
  with random Life, size and rotation; every GPU particle matches a CPU particle within the module tolerances.
