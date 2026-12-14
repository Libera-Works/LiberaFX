# Shared random rule (#213)

Status: decided 2026-12-15 (user: CPU and GPU match value for value). Public pages: `docs/site/gpu-particles.md#random`,
`docs/site/cpu-particles.md`.

## The rule

One definition, written three times and checked against the same known answers:

| Where | File | Test |
| --- | --- | --- |
| CPU (Core) | `Runtime/include/liberafx/math/LbRandomMath.h`, `Runtime/Core/QuaternionRandom/LbRandomMath.cpp` | `liberafx_quaternion_random_tests` |
| GPU interpreter (shader SDK) | `Runtime/Shared/Shaders/GpuShared/Random.lsl` | engines, through the module sample |
| C# twin (compiler, tests) | `Gpu/LiberaGpu.Core/GpuRandom.cs` | `LiberaGpu.Core.Tests` "Shared CPU/GPU random rule" |

- `mix(x)`: the 32-bit integer mixer every LIBERA FX hash already used (`x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15;
  x *= 0x846ca68b; x ^= x >> 16`).
- `word(seed, sample, stream) = mix(seed ^ mix(sample + 0x9e3779b9) ^ mix(stream + 0x85ebca6b))`.
- `unit(seed, sample, stream) = (word >> 8) × 2^-24`: in [0, 1), 24 bits, so the same number in a binary32 GPU
  register and a binary64 CPU value. The CPU used `word / 2^32` before; the low 8 bits are dropped now.
- Particle Seed: `word(systemSeed ^ hi32(id), lo32(id), 0x53454544) >> 8`, 24 bits (exact in a float register, so it
  feeds a Random node's Seed input). `id` is the 1-based order of the particle's birth in its system.

Integer operations only (wrapping unsigned 32-bit), so every backend, compiler and platform gets the same bits. Floats
appear only in the last step, an exact conversion of a 24-bit integer.

## Seeds and birth order

- **CPU**: `id` is the system's running particle id (starts at 1, one per spawn). The system Seed is the CPU Particle's
  Seed setting.
- **GPU**: the Spawn kernel computes the same id: `SpawnTotal + place in this frame's spawn range + 1`. `SpawnTotal`
  (the uniform formerly called FrameIndex, at the same offset) is the number of particles born before the frame, kept by
  each engine; Unreal's two-part dispatch over the ring wrap offsets it for the second part. The system Seed is the
  program's `Seed` (null = 1, as a CPU Particle), carried in packet header word 15 (byte 60, reserved zero before), so
  no engine reads it. The engine's per-instance seed (`EmitterSeed` uniform) no longer feeds particle Seeds: CPU
  particles never used it, so a GPU effect now looks the same in every instance, as a CPU effect does.
- The GPU id wraps at 2^32 (the high word is 0); a CPU system past 4 294 967 295 births keeps counting in 64 bits.
  Effects do not reach that.

## Who draws what

| Draw | Seed | Sample Index | Stream |
| --- | --- | --- | --- |
| Random Float / Vector3 / Int / Unit Sphere / In Sphere (CPU nodes) | the node's Seed (unconnected in a particle stage: the particle's Seed) | the node's | 0, lane, rejection count, 0–2 |
| GPU `random(seed, sample, stream)` | operand | operand (0 if left out) | operand (0 if left out) |
| GPU module snippets (`random(@Seed, n)`) | particle | the CPU module's (1000 up) | 0 |
| Emitter shapes (Box, Sphere, Circle) | particle | `0xffffff01` | Box: axis; Sphere: 0 z, 1 angle, 2 radius; Circle: 0 angle |
| Point Set Sample | particle | `0xffffff02` | 3 × Stream setting + 0..2 |
| The particle's random value: CPU material value standard[3], Render Particle Seed, Particle Points UV0.y, GPU sprite channel 19 | particle | `0xffffff03` | 0 |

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
- .NET `--gpu-modules`: the CPU row's random Life is the shared rule's value for each particle id.
- Engines (`Libera.Runtime.GpuModules`, `gpu_modules_smoke`, `LiberaGpuModulesVerification`): `GpuStandardModules`
  with random Life, size and rotation; every GPU particle matches a CPU particle within the module tolerances.
