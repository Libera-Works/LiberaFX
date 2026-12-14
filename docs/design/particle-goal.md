# Particle Goal (stage 1): per-particle targets, Home, Spring and Arrive

Status: implemented for CPU and GPU particles (#99, part of #93). Decisions agreed with the user on 2026-12-08.

## 1. Goals

- A particle can carry a **goal**: a target position (Float3) and optionally a target colour (Float4), set in Spawn from any graph value (Owner Matrix, Transform, Game I/O, a Point Set read …).
- **Home**: the position where the particle was born, readable later in Update.
- **Spring** pulls a particle toward a target (its stored Target, its Home, or any wired Float3) with a stiffness and a damping ratio (1 = critical: arrives without oscillating). It is an acceleration, so it sums with the existing World Field / Local Field forces.
- **Arrive** moves a particle so it reaches the target exactly at a set time (seconds since spawn, or normalized age), shaped by an easing curve from the existing EasingType set. It outputs Progress (0..1) so colour can be blended toward the target colour. Arrive sets the position directly, so it overrides forces while it is written.
- Out of scope: a seek-only attraction force (World Field Attractor already does it); Point Sets as goal sources are done in #101 (Sample → Read → Target, Index mode Fit, Point Set Count; see `point-sets-attributes.md`); morph colours are #102 (Source Color and the Arrive Color blend, see `morph-colors.md`).

## 2. Storage

### CPU particles

- New advanced pins on **Particle Stage Output** (write) and **Particle Stage Input** (read): `target` (FloatX3), `targetColor` (Color), `home` (FloatX3).
- They live in **custom channels** placed after the user's custom channels and the Point Set Location's four, exactly as the Location does: Target 3, Target Color 4, Home 3, in that order, and only the ones the system uses (`CpuParticleCompilation.Goal.cs`, `AssignGoalSlots`). The CPU particle format and runtime are unchanged: goal pins lower to `CpuParticleCustomRead` / `CpuParticleCustomWrite`, `ComposeVector4` and `BreakVector3/4`.
- A goal that is read but never written reads zero (custom channels start at zero).
- **Home is automatic**: when a stage reads Home (Stage Input Home pin, a Spring whose goal is Home, an Arrive with no Start) and Spawn does not write Home itself, every Spawn Stage Output that writes Position also writes the same value to Home. A Spawn that writes no Position is an error with a clear message.
- **Moving Home (#197)**: Update may write Home like any other goal pin (it lowers to the same custom-channel write in any stage), and later reads see the new value. GPU: an Update kernel writes `@Home` as an ordinary attribute. No runtime or format change was needed. Recipe: move Home only by the undisturbed motion (a Curl Noise drift) and Spring toward it, so a particle a Field scattered rejoins the path an undisturbed one with the same seed follows. Tests: `--moving-home` (.NET), `verifyMovingHome` in `liberafx_particle_goal_tests`, and engine checks `Libera.Runtime.MovingHome` (Unreal), `moving_home_smoke` (Godot), `LiberaMovingHomeVerification` (Unity), all on `--moving-home-fixtures`; samples `CpuDriftHome`, `GpuDriftHome`.

### GPU particles

- Goals are **named custom attributes** declared in the GPU workspace (`attribute-add`): `Target` (Float3), `TargetColor` (Float4), `Home` (Float3). The names are conventions; only `Home` has a rule.
- A declared Float3 `Home` that the Spawn kernel does not write records the final Spawn position (after emitter shapes and the emitter matrix), or the emitter position when Spawn does not move the particle (`GpuGoalLowering.RecordHome`).

## 3. Motion

### Spring

`k = max(stiffness, 0)`, `c = 2 · max(dampingRatio, 0) · sqrt(k)`, `d = target − position`, `dt` = the step.

The acceleration is the implicit-Euler one:

  a = (k·d − (c + dt·k)·v) / (1 + dt·c + dt²·k)

so that `v + a·dt` equals the implicit step of the damped spring. It stays stable at any stiffness and frame rate, and with a ratio of 1 it settles without overshoot. At `dt = 0` it is the plain `k·d − c·v`. Because it is an acceleration it adds to other forces; the CPU node also outputs `Velocity = v + a·dt` for the common case where the spring is the only force.

- CPU node `CpuParticleSpring` (Update; Spawn also compiles): inputs Target, Stiffness (20), Damping Ratio (1), advanced Position / Velocity / Delta (default: the particle's own and its step delta). Parameter **Goal** (`ParticleGoalSource`: Target | Home, default Home) chooses the stored goal when Target is not connected.
- GPU op `Spring` (60): inputs position, velocity, target (Float3), stiffness, dampingRatio; result Float3 acceleration. The kernel multiplies by `deltaTime` and adds it to Velocity with the other forces.

### Arrive

  Progress = Ease(saturate(time / max(arrivalTime, 1e-6)), easing)
  Position = lerp(start, target, Progress)

- CPU node `CpuParticleArrive`: inputs Start (default Home), Target (default the stored Target), Arrival Time (1), advanced Time. Parameters **Easing** (EasingType, default Linear) and **Time** (`ArriveTimeMode`: Age in seconds | Normalized Age = Age / Life) choose the default time when Time is not connected. Outputs Position and Progress.
- GPU ops `Arrive` (61, Float3 position) and `ArriveProgress` (62, Float progress): inputs start, target, time, arrivalTime, ease / time, arrivalTime, ease.
- Progress is the eased value, so colour arrives with the position. Easings that overshoot (Back, Elastic) leave 0..1 in between; they still start at 0 and end at 1.
- Arrive overrides forces while its Position is written. To hand a particle back to forces after arrival, stop writing Position (for example with a branch on Progress) and let Spring hold it.

## 4. GPU: compose, not a new opcode

Spring, Arrive and Arrive Progress are **authoring ops lowered at compile time** to existing typed math (`Max`, `Sqrt`, `Mul`, `Add`, `Sub`, `Div`, `Saturate`, `Ease`, `Lerp`, `ReadUniform deltaTime`) in `GpuGoalLowering`, the way emitter shapes are lowered. The authoring IR keeps the ops; packets contain only existing instructions, so the Shader SDK modules, the generated engine shaders and the engines' packet validation are unchanged. The ops are rejected in render kernels.

Unconnected inputs keep the usual GPU meaning (inline constants). To make the ops work as placed, the GPU workspace wires helper reads when a node is added: Spring gets Position, Velocity and Home (else Target) when declared; Arrive gets Home, Target and Age; Arrive Progress gets Age. MCP plans wire them explicitly (`gpu_describe` → `goal`).

## 5. Verification

- .NET: `--particle-goal` (CPU lowering and channel layout, GPU lowering, a managed evaluation of the lowered GPU math against a reference spring and arrive).
- Native: `liberafx_particle_goal_tests` runs the compiler fixtures written by `--particle-goal-fixtures <dir>` (`<fixture root>/goal`) in the CPU runtime: Arrive lands on the Owner-Matrix target at its arrival time; a critically damped Spring settles home without overshoot.
- Engines: the GPU path adds no instruction, so the engines run it on the existing interpreter. Engine runs are still to do.

## 6. Progress

- [x] CPU per-particle Target / Target Color / Home in custom channels; automatic Home.
- [x] CPU Spring and Arrive nodes.
- [x] GPU Spring / Arrive / Arrive Progress ops lowered to existing math; automatic Home attribute.
- [x] Editor wiring for the GPU ops; easing pickers.
- [x] Docs (EN/JA), node help, MCP discovery, operator skill.
- [ ] Test runs (.NET suites, ctest) — written, not yet run.
- [ ] Engine verification (Unreal, Godot, Unity) — not run.
- [ ] Sample (swarm that scatters and springs home) — not made.
