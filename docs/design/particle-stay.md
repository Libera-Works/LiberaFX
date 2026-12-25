# Particles that stay until the effect ends (#465)

Status: decided 2026-12-25 (user: the choice, its words and Finish; the coordinator, by recommendation: where the Age stops).
Built 2026-12-25, CPU and GPU particles.

## The problem

A particle that should stay had a Lifetime of 1,000,000 s or more. Then Age / Lifetime is 0 for ever, so nothing that runs over
the life (Color over Life, a flipbook, a curve) can open the particle, and Finish never lets it go.

## The setting

On the CPU Particle and the GPU Particle, in the Inspector:

| | |
|---|---|
| **When life ends** (`whenLifeEnds`) | **Disappear** (0, the default), or **Stay until the effect ends** (1) |
| **Age stops at (x Lifetime)** (`ageStopsAt`) | 0 to 1, at first 1. Only for particles that stay |

## What it does

- The Age goes on as always until **stop value x Lifetime** and stands there. It is the Age itself, so Age, Age / Lifetime, a
  renderer's age and an Age that Update writes agree everywhere, and no shader of an engine changed. **Age stops here; use Time for
  a movement that never ends.**
- **At 1 the Age is a hair below the Lifetime** (Lifetime x (1 - 2^-22), `kLbLongestStay`, `GpuStayLowering.LongestStay`). So
  every test "Age >= Lifetime" takes the particle for alive without knowing the setting, and `floor(Age / Lifetime x frames)` is
  the last frame and not the one after it.
- **The end of the effect lets go.** Finish, a Life Time and an automatic end play the rest: the Age goes on from where it stopped,
  and the particle disappears at its Lifetime. With the stop at 1 nothing is left to play. Stop removes at once, as always.
- **In a Spawnable Group "the effect" is the instance.** CPU particles are let go when the instance ends, so no instance is held by
  its own particles. GPU particles in a group go away with the instance and play no rest: the kernel knows when the effect is
  finishing, not when its instance ends. An effect that ends by itself while its groups still play lets nothing go in them.
- **An Effect node without a Life Time** goes on while its particles stay. Finish of the effect ends it once nothing else in it
  is alive, and that lets them go.
- **Lifetime 0 still removes a particle**, and so does Alive in a GPU Update.
- **An effect that ends when idle goes on** while particles stay. The inspector of the root names the system.

## How

- **CPU**: byte 8 and one number in the package of the system. `System::over` is the only death test; it holds the Age first.
  `holdsAge` is the setting and "the scope still emits", asked at every step.
- **GPU**: `ParticleStayLowering` writes the Age in Update: `finishing ? age : min(age, Lifetime x stop)` (in a group only the second), with the age as the
  engine would have advanced it. What Update reads as Age is this one, as on the CPU. The three engines run it as any Age write.
- **How long Finish waits for GPU particles**: `GpuLifetimeBound.Of(program, finishing: true)`, the bound of the same program while
  the effect is finishing. The package says that such a scope goes on by itself (`DynamicEmissionKeepAlive`), as the CPU cannot
  count GPU particles. The effect waits for the whole longest life, also when only the rest of it is left to play, as for
  every GPU particle. For an Effect node its GPU lifetime says so: not known, but known after Finish (`endScopeIfDone`).

Tests: `--particle-stay`, `particle_stay_smoke`, `Libera.Runtime.ParticleStay`, `LiberaParticleStayVerification`: systems that stay
(at 0.6 and at 1) and one that does not in one effect, each on the CPU and on the GPU.
