# Time and determinism contract

Status: decided 2026-12-10 (pillar batch). Public page: `docs/site/time-and-determinism.md`.

## Facts the contract is built on

- `SpawnableHost::advance(time, frameDelta)`: `time` is monotonic unscaled seconds; an earlier time or a negative
  or non-finite delta is `InvalidArgument` (LbSpawnableHostAdvance.cpp). Effect time = previous effect time +
  (time − previous time) × timeScale. No maximum-delta clamp.
- CPU particles take one step per advance (`time − lastTime`), no subdivision. Warmup runs in 1/60 s chunks.
  Constraints divide the step by their authored substeps. Fluids split a frame into equal substeps up to
  `maxSubsteps` and drop the remainder.
- CPU random is a stateless hash `randomWord(seed, sampleIndex, stream)`; per-system seed from the package,
  per-instance seed from slot id and container id (LbGeneratorPool.cpp). GPU random uses the same mixing constants
  but hashes `FrameIndex` into spawn seeds, so it depends on the frame count and differs from CPU.
- EffectWorld workers produce the same bytes as single-threaded hosts (EffectWorldTests).

## Promises (tested)

1. Same package + same inputs + same (time, delta) sequence → bit-identical CPU results (`--time-contract`,
   ConstraintTests, CpuParticleBatchTests, InteropHostPoolTests).
2. A replay from zero with the same steps reproduces a frame (`--time-contract`).
3. Worker count does not change results (EffectWorldTests).
4. A timeline loop does not rewind effect time; N-pass loops end with the last pass (#113, `PlaybackLoopTests`).
5. Time is monotonic inside one play (`--time-contract`).

## Not promised

Different step sequences (frame rate, hitches, preview speed); continuous editor play vs seek replay (wall-clock
steps vs 1/60 chunks); GPU vs CPU; bits across platforms/compilers; inputs not recorded (hand-sent Signals, game
values, camera, scene depth, physics).

## Later

- A fixed-step option for effects that must match across frame rates (accumulator with interpolation) — not before
  a user need.
- #117 stage 4 (frozen past assets compared at fixed times) builds on promise 1 and 2 with fixed 1/60 steps:
  done as `--past-assets`, see [past-assets.md](past-assets.md).
