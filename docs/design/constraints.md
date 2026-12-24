# Constraint System (#108)

Status: design and stage 1 plan, 2026-12-10. The domain contract that replaces the solver's own link patterns with Topology links is `constraint-domain.md` (#193). Stage 1 is being implemented. CPU: implemented 2026-12-10 — the Constraint Solver node lowers to the runtime op `CpuParticleConstraintRuntime` (0xC1) with its settings as constants, so the CPU package format did not change; the state takes (until #469: the cards of the stage Connect, no op any more, `constraint-domain.md` §13) the last twelve custom channels (PrevPosition 3, InvMass 1 with start value 1, eight rest lengths with start value −1); solver in `Core/Source/Constraints/LbCpuParticleConstraints.cpp`; samples `CpuConstraintRope` / `CpuConstraintCloth`; `.NET --constraints` and ctest `liberafx_constraint_tests` pass. A particle with a bound link takes v = (x − x0)/dt · (1 − damping), newborns included (their x0 is the Spawn position). Engines not run.

## Goal

Particles that keep structure: ropes, chains, cloth, soft blobs, hair, tethers. The effect declares *what must hold* (a distance, a pin, a bend); a **Solver** enforces it inside the particle simulation. LIBERA FX is not becoming a physics engine: constraints are a particle feature, cheap, CPU and GPU with the same meaning.

## Model

| Part | Responsibility | Stage 1 |
|---|---|---|
| **Constraint Definition** | the condition: Distance, Bend, Pin, (later Collision, Shape, Goal, Separation) | Distance, Bend (as a distance two links away), Pin |
| **Binding** | which elements: particle ↔ particle links, particle ↔ anchor | links built from particle spawn order (Chain, Grid) |
| **Parameters** | rest length, compliance (inverse stiffness), damping, break stretch | constants; rest length captured automatically |
| **Solver** | the algorithm | XPBD, Jacobi (order-independent), owner-side |
| **Scheduling** | where in the step, substeps, iterations | after the Update stage, before render; substeps × iterations |
| **Lifecycle** | create, break, partner died | links created lazily; broken for good; a dead partner unbinds |

Topology describes *relations*; constraints are *conditions on relations*; the Solver *enforces* them. They stay independent: a constraint link is not a ribbon, and a ribbon does not imply a constraint. (A later stage lets a Topology rule supply links and lets Ribbon renderer draw constraint links.)

## Element identity (the Topology element ID / state contract)

Constraints must survive reordering, compaction and rebuilds, so they never refer to storage positions.

- **A link names its partner by the partner's spawn id** (the per-system, monotonically increasing particle id; `particleId` on CPU, the spawn index on GPU). Ids are never reused within a system's lifetime (pool reuse starts a new identity scope, as the topology snapshot already requires).
- **Per-link state lives on the owner particle**: the rest length (captured the first time both ends are alive) and the broken flag. Nothing is stored per pair outside the particles, so there is no global constraint table to rebuild.
- **Resolving an id**:
  - **CPU:** an id → slot map rebuilt once per step (sorted ids or a hash; O(n)).
  - **GPU:** particles keep their slot for life (ring allocation: spawn index mod capacity). A link stores the partner's slot and spawn id; the solver checks the id at that slot, so a recycled slot is detected and the link unbinds. No lookup table is needed.
- **Partner gone** (died, or slot recycled): the link is marked broken (−2) and ignored from then on (it does not re-bind to another particle). A partner not born yet leaves the link waiting (not captured).

This contract is what later Topology feedback (T3 per-particle outputs) and Topology-supplied links will use.

## Binding in stage 1: link patterns from spawn order

A **Constraint Links** setting on the particle system decides each particle's partners from spawn ids (`id` = this particle's spawn id, counted from the burst or stream start):

| Pattern | Partners | Use |
|---|---|---|
| **Chain** | id − 1 and id + 1 (segment length = `strand` per strand, so strands do not join) | rope, chain, hair, tail |
| **Grid** | id ± 1 within a row of `width`, id ± width | cloth, flag, net |
| **Bend** (option on both) | additionally id ± 2 (and ± 2·width on Grid) as weaker distance links | resists folding |

At most 8 links a particle (Grid with bend: 4 + 4). Links are symmetric by construction (both ends hold each other), so the owner-side solver enforces each link fully.

## Pin

A particle's **inverse mass** (`InvMass`, default 1) scales how much it moves; 0 pins it in place (a negative or non-finite value pins it too: the solver reads it as 0) (it still follows its own Update, so a pinned particle can be animated). Stage 1 sets it in Spawn (e.g. the first row of a grid: `InvMass = index < width ? 0 : 1`). Later: pin to Home / Target (#99) with a compliance.

## Solver: XPBD, Jacobi, owner-side

Per step, with `dt` the step time, `S` substeps, `N` iterations:

1. The Update stage runs as today (forces, velocity, position: `x_u = x0 + v dt`). The solver keeps `x0`, the position at the start of the step (`PrevPosition`, written automatically before Update).
2. Substeps (`h = dt / S`). Substep 0 predicts `x = x0 + (x_u − x0) / S` (the Update velocity over `h`); each later substep predicts `x = x_s + (x_s − x_{s−1})` from the previous substep's solved position `x_s` and its start `x_{s−1}`. Every link's multiplier starts at `λ = 0` in each substep.
3. For each iteration, every particle i, for each live link (i, j) with rest length r and compliance α (`α̃ = α / h²`):
   - `d = x_i − x_j`, `C = |d| − r`
   - `Δλ = ω · (−C − α̃ λ) / (w_i + w_j + α̃)`, `λ += Δλ`
   - `Δx_i = w_i · Δλ · d/|d|`, summed over i's links.
   - Both ends of a link read the same positions, weights and λ, so each end keeps its own copy of λ and computes the same `Δλ` (a pinned end, w = 0, still updates it). Positions update **after** all particles computed theirs (Jacobi: double-buffered positions), so the result does not depend on particle order — CPU and GPU agree.
4. Velocity becomes the last substep's motion `(x − x_{S−1}) / h`, then damping: `v *= (1 − damping)`.
5. Break: if `|d| > r · breakStretch` (breakStretch > 1; 0 = never), the owner marks the link broken. Because both ends evaluate the same symmetric link with the same positions, both break it in the same iteration. Each substep tests its own prediction, so a link breaks when a substep's motion stretches it past the ratio.

### CPU/GPU rules (both solvers, checked by `liberafx_constraint_parity_tests`)

The CPU solver (`LbCpuParticleConstraints.cpp`) and the GPU kernels (`GpuConstraint.lsl`) follow the same rules, so a setup gives the same result on both (within float precision):

1. **Rest length from the Update position.** A link captures its rest length in the first step both ends are alive, as the distance between both ends' positions after that step's Update (not a substep prediction), so both ends capture the same value. A non-finite distance leaves the link uncaptured (not live) for that step.
2. **InvMass:** a finite value above 0 is the weight; 0, a negative or a non-finite value pins the particle (weight 0).
3. **Solved set = particles with a live link this step.** A link is live when it is not broken, its partner is born and alive, and its rest length is captured; this is decided once at the start of the solve (a link that breaks during the step keeps the particle in the set for that step). Only those particles take the solved position and the solved, damped velocity. A particle without a live link (no partner in the pattern, partners not born yet or dead, every link broken) keeps its Update position and velocity untouched, exactly like a particle of a system without constraints.
4. **Partner died:** the link is broken for good (−2) on both. **Partner not born yet:** the link waits.
5. **Break test before the zero-length skip**, on the substep's predicted positions; a non-finite multiplier step skips the link for that pass; a non-finite summed correction drops the particle's correction for that pass.
6. **Step time:** with a step time that is 0 or not finite the solver only binds links (captures rest lengths, marks dead partners); positions and velocities stay as Update left them.
7. **Newborns** start the step at their Spawn position (CPU: `PrevPosition` = the position at solve time, which their dt-0 birth Update leaves at Spawn; GPU: Begin runs after Spawn and stores it).

Before 2026-12-11 the GPU kernels differed: they captured the rest length from the substep-0 prediction (so with Substeps > 1 the rest length differed), treated a non-finite InvMass as free (1), solved and damped every bound particle (including ones without links, whose velocity became the prediction's), solved with a zero step time, and left links to dead partners uncaptured instead of broken.

Notes:
- **Why λ.** With the accumulated multiplier the iterations converge to `C + α̃ λ = 0`: a soft link (α > 0) settles at the stretch its compliance gives, whatever the iteration count, substep count or frame rate. A projection without λ (`Δx_i = −w_i / (w_i + w_j + α̃) · C · d/|d|` every iteration) gets stiffer with every extra iteration; the solver used that form until 2026-12-10.
- **Relaxation ω** = `1.5 / D`, where D is the number of links a particle has in the pattern (Chain 2, Grid 4, doubled with Bend), the same for every particle of the system. Jacobi sums the corrections of all links at once; dividing by D keeps the sum from overshooting, and 1.5 over-relaxes for speed. Because both ends use the same ω, their λ copies stay equal, and ω changes only how fast an iteration converges, not the solution. An end or edge particle (fewer links than D) simply converges a little slower. Earlier the solver averaged each particle's corrections over the links it actually had, which made the effective stiffness differ between end, middle and grid-crossing particles; the fixed ω removed that.
- Stage 1 runs Update once per step; substeps re-predict from the Update velocity, they do not re-run forces. Full substepped integration (forces per substep) is a later option.
- `α = compliance` (m/N): 0 = rigid. Bend links use their own compliance.
- Degenerate `|d| = 0`: skipped.

## Scheduling

- The solver runs once per system per step, after Update and before the step's death/ribbon capture, so renderers and topology see constrained positions.
- One solver per system in stage 1. Several systems are independent. Cross-system links are out of scope.
- Determinism: Jacobi with fixed iteration counts and per-link math in a fixed order per particle is deterministic on CPU; on GPU it is deterministic as long as each thread only writes its own particle (it does).

## Authoring (stage 1)

- **CPU particles**: a **Constraint Solver** node (signal node in the Update chain, after the last Update node). Parameters: pattern (Chain / Grid), `strand` (Chain strand length) or `width` (Grid row), bend (on/off), `iterations` 1–32, `substeps` 1–8, `compliance`, `bendCompliance`, `damping` 0–1, `breakStretch` (0 = off). Input pin `invMass` is read from the particle (written in Spawn through Attributes Output's advanced pin `invMass`).
- **GPU particles**: a **Constraints** section on the program (the same parameters), since the solve is its own kernel pass, not an op inside Update.
- Rest length: captured automatically. (Later: from an attribute.)

## Package and runtime

- CPU: a solver block on the system (pattern, sizes, counts, float parameters) and three reserved custom channels (`PrevPosition` 3, `InvMass` 1; a `RestScale` 1 too when it is used, see `constraint-domain.md` §12) plus per-link state (8 rest lengths; a negative value = not captured yet, NaN-free sentinel −2 = broken). Prerelease: the CPU package version stays as is (versions stay 1 until RC; see the version policy).
- GPU: a constraint kernel in the program metadata (iterations, substeps, parameters) and extra per-particle storage (prev position, inverse mass, link rest lengths). The interpreter gets a solve entry point dispatched `S × N` times with ping-pong positions, written in the Shader SDK (`GpuConstraint` module) and wired in Unreal, Godot and Unity.

## Later stages

1. Topology-supplied links (Custom Topology "Link To", Nearest) using the identity contract above; Ribbon renderer of constraint links.
2. Pin to Home / Target (#99) with compliance; attachment to a Point Set location (#103).
3. Collision: SDF (#111), Scene Depth, planes; self-separation via the shared neighbour search.
4. Shape matching (soft bodies), angle constraints, tether (max distance only).
5. Signals: a link broke, a constraint reached rest.
6. Budget: iterations and substeps from Scalability (#109).

## Diagnostics

- Unsupported combinations are compile errors (for example Grid without a width, more than 8 links).
- The editor shows the solver cost (particles × links × iterations × substeps).
- NaN guard: a particle whose position becomes non-finite drops its corrections for that step.

## GPU progress (stage 1)

> Superseded by #193 stage C (`constraint-domain.md`): GPU links now come from ◆ topologies (Stretch / Bend link draws, Reset / Gather / Link kernels, eight partner-id link words per particle, Collide Plane, `RestScale`, `Tension`). The spawn-order patterns, slot table and `ConstraintPattern` code below are history.

Done on GPU particles (compiler, Shader SDK, three engines, editor, MCP). Engine runs confirmed 2026-12-11 (see Tests).

- **Program:** `GpuProgram.Constraints` (`GpuConstraintSettings`, `Converter/Gpu/GpuConstraints.cs`). Validation codes `ConstraintAttribute`, `ConstraintPattern`, `ConstraintSize`, `ConstraintIterations`, `ConstraintSubsteps`, `ConstraintCompliance`, `ConstraintDamping`, `ConstraintBreak`, `ConstraintFlow`. Grid ignores `strand`; Chain ignores `width`.
- **Lowering:** declares `InvMass` (Float; Spawn writes 1 unless the author writes it) and hidden custom attributes `__ConstraintId` (UInt, spawn id + 1, 0 = unbound), `__ConstraintPrev` (Float3), `__ConstraintRest0/1` (Float4 × 2 = 8 rest lengths, −1 not captured, −2 broken). The `__Constraint` prefix is reserved. Engines size the storage through `customFloatStride`; the only extra buffer is a transient scratch of 2 × capacity float4.
- **Metadata:** `metadata.constraints` = settings + custom word offsets (`idOffset`, `prevOffset`, `restOffset`, `invMassOffset`) + `scratchFloat4PerParticle` = 5.
- **Link slots:** 0 k−1, 1 k+1, 2 k−W, 3 k+W, 4 k−2, 5 k+2, 6 k−2W, 7 k+2W (4–7 bend, `bendCompliance`). Break applies to bend links too.
- **Kernels** (`Core/Shared/Shaders/GpuConstraint`, 64 threads, one per slot): **Begin** after Spawn and before Update binds spawn ids from the absolute spawn count (`k = T−1 − ((T−1−i) mod capacity)`, a host counter realigned to the ring cursor), resets rests of new particles and stores x0. **Solve** runs Pass 0..S·N−1. Scratch rows (Capacity float4 each): 0–1 ping-pong positions (Pass 0 predicts substep 0 from Particles and x0, later passes read row (Pass−1)&1 and write Pass&1), 2–3 the eight link multipliers λ (owner-only, zero on the first iteration of a substep), 4 the substep start. α̃ = compliance / h², h = dt / S; ω = Relaxation / D (Relaxation 1.5, `GpuConstraints.Relaxation`); the last iteration of a substep stores its result as the next start and writes the next prediction; rest is captured in the first pass both ends are alive, from both ends' Particles positions (after that step's Update); pinned particles still capture and break links; a link whose partner's slot no longer holds it alive is marked broken. Pass 0 writes row 4's w = 1 when the particle has a live link this step. Constants add `Iterations` and `Substeps` (96-byte block). **Finish** (Pass = S·N), only for particles whose row 4 w is 1, writes positions and v = (x − x_start) / h × (1 − damping); a non-finite result keeps the Update position with v = (x − x0) / dt × (1 − damping). With DeltaTime or SubstepTime not above 0 (or not finite), Solve only binds and Finish does nothing.
- **Engines:** Unreal (`LiberaGpuConstraints.cpp`, RDG passes in `LiberaGpuParticleDispatch.cpp`, including the copy paths), Godot (`LiberaFxGodotGpuConstraints.cpp`, recorded in `recordParticleSimulation`), Unity (`LiberaGpuConstraints.cs`, `LiberaGpuParticleRuntime.Constraints.cs`). Godot recorded/selected/test-replay copies do not run the solver; Unity refuses recorded frames for constraint programs.
- **Editor / MCP:** the Flow's Constraints card (after Update) with the cost line; edits `constraints` / `constraints-remove`; `gpu_describe` → `constraints`.
- **CPU/GPU parity:** ctest `liberafx_constraint_parity_tests` (`Core/tests/Constraints/ConstraintParityTests.cpp`) compiles `GpuConstraint.lsl` itself as C++ through a small HLSL shim, dispatches Begin / Solve × S·N / Finish one thread at a time like an engine, and compares every step with the CPU solver on the same particles: a slack rope pinned at both ends, a rope pinned by a NaN and a negative InvMass, partners dying (leaving a particle with no live link), a kicked end whose links break, an isolated particle whose partner is born later, a zero-dt step; Chain with Bend, 4 substeps × 4 iterations. Positions agree within 1e-4 m and velocities within 2e-4 m/s over 120 steps (float vs double).
- **Tests:** `Converter/Gpu.Tests` (`VerifyConstraintModel`, and `VerifyConstraintSolve`, a managed twin of the kernels: rope worst stretch 2.1 %, cloth 6.9 %, soft-rope sag independent of iterations (8 vs 32 within 2 %), pins, substeps, break, recycled slots); `--gpu-constraints` (editor service, card, package metadata); fixtures `--gpu-constraint-fixtures` (rope, cloth, break) for `Libera.Runtime.GpuConstraints` (Unreal), `gpu_constraint_smoke.gd` (Godot) and `LiberaGpuConstraintVerification` (Unity). The fourth fixture `gpu-constraint-rules` checks the CPU/GPU rules on an engine: a rope of 4 pinned at particle 0 with 4 substeps × 4 iterations (links within 8 %), and particle 4 with no live link (its partner never born; InvMass 0, drifting +X at 1 m/s, Damping 0.5), whose Update velocity must stay (1, 0, 0) after 30 steps.
- **Engine runs (2026-12-11, all four fixtures):** Unreal 5.7 (`Libera.Runtime.GpuConstraints`, D3D12), Godot 4.7.2 (`gpu_constraint_smoke`, Mobile and Forward+, Vulkan) and Unity 6000.3 (`LiberaGpuConstraintVerification`, D3D11) pass (Godot and Unity report rope worst link 2.67 %, cloth 6.91 %); every break pair ends at x = 1.0 and the rules fixture's lone particle at v = (1, 0, 0), x = 0.5 in all three. With the kernels from before the CPU/GPU rules each engine fails only the rules fixture (the lone particle's velocity is damped to 0, x = 0.033).
