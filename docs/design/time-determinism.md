# Time and determinism contract

Status: decided 2026-12-10 (domain batch). Public page: `docs/site/time-and-determinism.md`.

## Facts the contract is built on

- `SpawnableHost::advance(time, frameDelta)`: `time` is monotonic unscaled seconds; an earlier time or a negative
  or non-finite delta is `InvalidArgument` (LbSpawnableHostAdvance.cpp). Effect time = previous effect time +
  (time − previous time) × timeScale. No maximum-delta clamp.
- CPU particles take one step per advance (`time − lastTime`), no subdivision.
  Constraints divide the step by their authored substeps. Fluids split a frame into equal substeps up to
  `maxSubsteps` and drop the remainder.
- Random is a stateless hash `randomWord(seed, sampleIndex, stream)`, the same rule on the CPU and the GPU (#213,
  [shared-random.md](shared-random.md)); per-system seed from the package, particle Seeds from the system seed and the
  birth order on both sides; every system mixes its Seed with the instance seed (the play's seed for
  the root, `docs/design/game-seed.md`, else the spawn seed from slot id and container id, LbGeneratorPool.cpp).
- EffectWorld workers produce the same bytes as single-threaded hosts (EffectWorldTests).

## Promises (tested)

1. Same package + same inputs + same (time, delta) sequence → bit-identical CPU results (`--time-contract`,
   ConstraintTests, CpuParticleBatchTests, InteropHostPoolTests).
2. A replay from zero with the same steps reproduces a frame (`--time-contract`).
3. Worker count does not change results (EffectWorldTests).
4. A timeline loop does not rewind effect time; N-pass loops end with the last pass (#113, `PlaybackLoopTests`).
5. Time is monotonic inside one play (`--time-contract`).
6. An effect with a fixed step gives the same CPU and GPU results at any frame rate for the same total time, when no
   time is dropped (`--fixed-step`, `--fixed-step-gpu`, engines' fixed-step tests, #147).
7. Play runs the start step, so the t = 0 burst is born at Play in every engine on CPU and GPU (#224, below).

## Not promised

Different step sequences (frame rate, hitches, preview speed) without a fixed step; continuous editor play vs seek replay (wall-clock
steps vs 1/60 chunks); GPU vs CPU; bits across platforms/compilers; inputs not recorded (hand-sent Signals, game
values, camera, scene depth, physics).

## Fixed step (#147)

Decided 2026-12-12 (user): per effect, off by default; a hitch may spoil the look, but what happens then is defined.
Built 2026-12-14.

- **Setting.** Effect root only: rate 0 (off) / 30 / 60 / 120 Hz (whole tick counts, `LbTicks.h`) and max steps per
  advance 1-16 (default 4). `GraphSnapshot.FixedStepRate/FixedStepMaxSteps`, project fields of the same names,
  package header flag 2 (`kLbPackageHeaderFixedStep`): a u16 rate and a u8 max steps after the keep-alive flags,
  before the asset identity. Packages without it are unchanged byte for byte, so no format version moves.
- **Clock.** `SpawnableHost::advance` → `advanceFixedImpl` when the package has a rate. The engine's time (ticks)
  feeds an accumulator after the time scale; each whole step is an ordinary `advanceStepImpl(simTime, 1/rate)` with
  the inner time scale at 1, so promise 1 ("same steps, same result") gives frame-rate independence for free. The
  first advance starts the effect at the engine's time with delta 0 (the same at every frame rate). The simulation
  clock (`realTicks`/`effectTicks`) is the sum of steps; `fixedInputTicks` keeps the engine's time, which
  `timeSnapshot().realTime` reports so an engine retry with that time continues where it was.
- **Can't keep up.** More than max steps in one advance: run max steps, drop the rest of the time
  (`fixedStepInfo().droppedSeconds`). The effect falls behind instead of making the frame heavier. A step
  never ends half done: QueueRejected comes before the first step, when events wait to be read (#376).
- **Drawing (#250, 2026-12-17).** Interpolated between the last two steps by `fixedStepInfo().alpha` (time not yet
  stepped / step): drawn = previous + (last - previous) * alpha. A constant delay of exactly one step (33.3 ms at
  30 Hz, 16.7 ms at 60 Hz, 8.3 ms at 120 Hz) instead of 0 to one step with stutter. Render-side only: the simulation
  is bit-identical with it on or off. Switch per host: `SpawnableHost::setRenderInterpolation` (C:
  `libera_spawnable_host_set_render_interpolation` / `..._render_interpolation`), default
  `kLbRenderInterpolationDefault` (`LbSpawnableHost.h`, the one constant; a pooled host returns to it on reuse);
  `renderBlend()` (C: `..._render_blend`) is alpha while it interpolates and the clock has started, else 1.
  - *CPU particles.* The step loop copies each system's live slots (`RenderPrevious`: id, position, colour,
    orientation, size, rotation, age) just before the last step of an advance (`captureRenderPrevious`,
    `LbCpuParticleRenderBlend.cpp`). The render readers (`at`, `read`, `readRender`, `readMaterial`, `timing`) take
    the blend: a slot whose copy has the same particle id mixes (orientation: normalised lerp on the shorter arc),
    any other slot (born in the last step, pool reuse) reads its last step. The copy is dropped when interpolation
    turns off and on pool reset.
  - *CPU ribbons and topologies.* A Ribbon renderer on CPU particles builds its topology (every rule: Chain, Trail,
    Spatial, Custom, ...) from `cpuParticleRead` (`ribbon_adapter::Geometry::updateParticles`), so its strip points
    are the interpolated particle positions. Ribbons on a Field or a Point Set draw that data as the last step left it
    (they are simulation data).
  - *GPU ribbons.* Built once per drawn frame from the drawn particles, with the links of the last step (#277): see
    "GPU ribbons between two steps" below.
  - *GPU particles.* A fixed-step effect's emitters get two more particle buffers: *previous* (copied just before the
    last step's dispatch) and *drawn*, which every draw-side kernel and material reads (Render Graph, sprite and
    model instances, metaball, sort, decal rows). After the steps the shader SDK kernel `gpu-particle-blend` writes
    drawn: a slot alive both times with the same seed and not younger mixes position, age, colour, size and rotation
    (velocity, lifetime and the seed / alive words are the last step's); otherwise, or with a blend of 1, it
    is the last step (Godot copies). Simulation-side readers (the simulation, constraints, published and link topologies,
    Field gather/reduce, Point Sets) read the particles. Unreal: `LiberaGpuParticleBlend.cpp`
    (`FLiberaGpuParticleResources::DrawnParticles`), driven by `IssueGpuFrame`; Godot: `LiberaFxGodotGpuBlend.cpp`
    (`EmitterResources::drawParticles`), in `PackageGpuRenderer::advance`; Unity: `LiberaGpuParticleRuntime.Blend.cs`
    (`DrawParticles`), driven by `LiberaFxRenderScope.Update`. Effects without a fixed step allocate nothing.
  - *Engine switch.* Unreal `ULiberaEffectComponent::SetRenderInterpolation`, `FLiberaEffectPlay::ReadRenderBlend` (C++), Unity
    `LiberaFxEffect.RenderInterpolation` (null = the runtime default) / `RenderBlend`, Godot
    `LiberaFxEffect.set_render_interpolation` / `get_render_interpolation` / `get_render_blend`.
  - *Attached effects (#283).* A draw whose Draw Matrix is the owner's matrix times a matrix that does not depend on
    the owner (Owner Matrix itself, or through Reroute, Matrix Multiply's Parent and Transform's Parent, the other
    inputs not reading the owner; found by data flow in `OwnerDrawRows.Targets`, before Owner Matrix nodes are routed
    into scopes) follows the owner: the compiler lists its four Draw Matrix row ids in the scope's render configuration
    (`"ownerDrawRows"`, CPU, Direct and Ribbon draws and `gpuDrawTransforms`; the Ribbon cards of a Direct Draw under their
    own ids, also those of GPU particles, since #648). Core keeps the owner the last step read
    (`stepOwnerMatrix`) and, while interpolation is on, the clock has started and the present owner differs, the
    correction C = R(now) x R(last step)^-1 (R = the owner relative to the origin O). Value reads of those rows outside
    a step (`rootValue` / `childValue`, which every engine renderer uses) return C x the row's matrix, so the draw sits
    on the owner's present pose while its particles still interpolate in the owner's space. Reads inside steps, the
    per-step values (`fixedStepValue`) and the simulation never see it: bit-identical with or without it. Cost: off,
    or no following draw, nothing; static owner or a step that ends with the frame, one 16-double compare; a moving owner else
    (a step reads the owner at its own time, #632), one 4x4 inverse per host and a 4x4 x row per row read. Measured 2026-12-17 (owner-follow fixture, advance plus
    reading its 8 rows, 144 fps, quiet machine): 0.0014-0.0021 ms per frame off, 0.0015-0.0022 static, 0.0020-0.0029
    moving, against 0.0015-0.0019 / 0.0015-0.0020 / 0.0019-0.0021 before #283: within the run-to-run noise. No new API: the engines' existing reads draw
    it. Not covered: a Draw Matrix built from part of the owner
    (only its position, say) or from an Effect node's own Matrix input, Ribbon renderer copies made by Merge, GPU
    ribbons' own Draw Matrices, and world-space bursts (placed once per step; the births of
    a rate are spread along the owner's way, `spread-births.md`).
  - *Tests.* `liberafx_fixed_step_tests` (CPU readers mix at 144 fps, turning it off gives the never-interpolated
    particles, capture is before the last step, `render_blend` equals alpha); the engine fixed-step checks run their
    30/60/144 fps comparison with interpolation off and add a 144 fps run with it on that must simulate the same
    particles bit for bit and draw each GPU slot as the mix of its previous and last step.
    #283: `liberafx_fixed_step_tests` plays `owner-follow.lfxp` (30 Hz, owner moving 20 m/s and turning 90 deg/s at
    144 fps): the attached rows equal the present owner x offset every frame (exactly C x the last step's rows), a
    static owner gets no correction, and the particles are the same with it on or off; the engine checks
    (`Tests/Engines/owner_follow.py`) read the rows the renderers
    read while moving the engine's owner object.
- **GPU ribbons between two steps (#277, 2026-12-23).** The strips join what they joined in the last step; their points show
  the drawn particles. One Build kernel does it, with one more input:
  - *Kernel.* `gpu-topology` and `gpu-topology-custom` read a second particle buffer, `Drawn`. Which particle is alive,
    their order, max segment, neighbours, Shortest Path, ranks, Custom Topology's outputs and the Trail history come from
    `Particles`, the last step. Position, width, colour, age and the material's values of a point come from `Drawn`. A live
    particle's newest trail point is the drawn particle; the other trail points are the committed ones. Bound to one buffer
    twice, the result is the same bit for bit as before (`liberafx_topology_compute_parity_tests`).
  - *When.* A drawn ribbon of a fixed-step effect runs Trail / Neighbors / Seed / Relax (Custom Topology: Rank, Evaluate)
    after each step, and Build, its Render Graph and the draw arguments once per drawn frame, after the particles were
    mixed. The frame's build clears only the point and segment counts: the reached distances of the step stay. Without
    a fixed step everything runs once after the step, as before: no pass, no buffer and no copy more. Interpolation off:
    the same frame build, with the last step's particles.
  - *Published ribbons.* Topology Points and the solver's links always have a topology draw of their own that is never drawn
    (`publishOnly`; Core refuses a Point Set of a drawn one). It is simulation data: built whole after each step from the
    last step's particles. So a ribbon that is drawn and published is built twice, with and without a fixed step, and the
    drawn one cannot change what the simulation reads.
  - *Born, dead, other order.* A particle born in the last step has no step before: it is drawn where the last step left
    it, and is in its strip already. A particle that died in the last step has left its strip already. No strip changes its
    order between steps, because the order is not worked out again.
  - *Split screen.* One build per frame serves all cameras. Only a Render Graph that reads the camera runs per camera, on a
    copy of the build, as before (#285).
  - *Not chosen.* Building the topology again from the mixed particles: a particle born in the last step keeps its whole
    age while the ages of the others are moved back, so it can seem older than the one before it and cut the chain; links near a
    limit would differ from those the step found; trails would need a second history. Mixing the built points in the draw: U,
    taper and strip length need a walk along the strip, so the draw would hold a second copy of the build.
  - *Against CPU ribbons.* The same in both: a point is the drawn particle, a trail's newest point follows it every frame,
    Max Age drops the tail once per step (both take the time of the last step). What stays different:
    1. Links. A CPU ribbon finds max segment, neighbours, Shortest Path, propagated colours and Custom Topology again every
       frame, from the mixed particles; a GPU ribbon once per step, from the step. A link that appears or breaks shows up
       to one step earlier on the GPU, and propagated colours and a Custom Topology's own width and colour change once
       per step there.
    2. Committed trail points. The GPU commits each step's exact position. The CPU keeps its trail on the drawing side: it
       commits the position it drew last before the next step, and one point for a frame that ran several steps, so its
       older points depend a little on the frame rate. On a smooth path the points lie on the same line; in a sharp turn
       they differ by at most one step of the movement (more when a frame runs several steps).
    3. Max Length. The CPU cuts the tail every frame, measured from the drawn particle; the GPU once per step, measured from
       the last step. Between steps a GPU trail is up to one step of the movement shorter than Max Length.
  - *Storage buffers of the Build kernels.* `gpu-topology`: 8 (7 before): 3 read, 5 written (since #225 3b 10 and 11 for the two; [particle-layout.md](particle-layout.md) §7). `gpu-topology-custom`: 9
    declared (8 before): 3 read, 6 written; its Build uses 7. Unity and Unreal bind them as 3 SRVs and 5 or 6 UAVs, within
    the limits we keep (8 UAVs in Unity on Direct3D 11, 64 SRVs in Unreal SM5); Godot as 8 and 9 storage buffers in one
    set. We keep no limit of our own for storage buffers per stage. `gpu-particle` already declares more than either, so a
    device that runs GPU particles runs these.
  - *Cost.* With a fixed step, one build per drawn frame instead of one per step, so what the same ribbon costs without a fixed
    step; at more steps than frames it is less than before. Without a fixed step: one more binding, and one particle read instead
    of three history reads for each trail's newest point. Godot 4.8 at 60 frames a second, 2026-12-26, quiet PC, ms per frame:

    | Ribbon | fixed step of 1/30 s | no fixed step |
    | --- | --- | --- |
    | Trail | 0.43 | 0.46 |
    | Chain | 4.51 | 4.45 |
    | Shortest Path | 1.13 | 2.67 |

    Command: `python Tools/Benchmarks/measure-gpu-live.py --engines godot --runs 2 --warmup 150 --packages
    trail=gpu-live-ribbon-trail-30.lfxp,trail-free=gpu-live-ribbon-trail-free.lfxp,...`; `--gpu-live-timing-fixtures` writes the
    packages (trail, chain and path, each `-30` and `-free`). Unity and Unreal are not timed, nor is the build before the change.
  - *Code.* Godot `TopologyStage` (`LiberaFxGodotGpuTopology.h`), Unity `LiberaGpuTopologyStage` (`LiberaGpuTopology.cs`),
    Unreal `ELiberaGpuTopologyStage` (`LiberaGpuTopology.h`); the frame's build follows the particle mix (`present` in
    `PackageGpuRenderer::advance`, `LiberaGpuParticleRuntime.BlendRender`, `FLiberaGpuState::BlendRender`).
  - *Tests.* `fixed-step-ribbon.lfxp` (60 Hz; a particle is born in the last step) draws a Chain, a Trail, a Shortest Path and
    a Custom Topology of GPU particles and publishes the Chain, which a second GPU system reads every step. At 144 fps with
    interpolation on, every point is a drawn particle and the strips have as many points and segments as with it off; both
    systems' particles and the published ribbon are the same bit for bit (`Tests/Engines/fixed_step_ribbon.py`).
- **Events, Signals, spawns.** They happen inside steps, at step times, exactly as in a step-per-frame effect with
  that delta. Signals sent by the engine between steps are handled at the next step (as between frames today).
- **Parent / child.** The root's setting covers the whole host (root, Spawnable Groups, nested instances). A child
  has no setting of its own.
- **Per system.** CPU particles, CPU topologies and constraints, World Field (the self-field frame settles per step),
  effect graph, timeline, Delays: fixed in Core. GPU particles (and the GPU topologies, GPU Field and fluids that run
  with them): the engines run them once per step of the advance (below). In an EffectWorld the shared World Field
  frame is captured once per engine frame.
- **GPU per step (2026-12-16, #562).** Core records the values the engines' GPU code reads (burst counter and burst value, spawn
  rate, Emitter Matrix rows, Owner Discontinuity rows) after every step, of its own accord: it knows them from the package. The engine
  reads them with `fixedStepValue(scope, node, step)`, and asks `gpuStep(scope, step)` (C: `libera_spawnable_host_gpu_step`) for the step's
  end, delta and emission window. The World Fields and Point Sets that the GPU programs read are recorded too, up to 64 MB for an advance:
  `worldFieldGpuData(scope, step, ..)` gives those of the step, step -1 those of now. Above the limit a step reads those of now. The engine then dispatches each GPU program once per step with that step's delta,
  emission window, burst triggers (counter difference) and spawn rate, so a burst or spawn-rate change inside a
  30 fps frame lands in the step whose time window holds it, as at 60 fps. A frame with no step dispatches nothing
  (draws the last step). Every step has the same delta at every frame rate. Unreal: `LiberaGpuFrames.cpp`, with the steps
  and values of Core's frame; Godot: `Player::advanceGpu` (`EmitterFrame::inputStep`); Unity:
  `LiberaFxRenderScope.RunRound`, with the steps and values of Core's frame. Godot's game player and execution
  debugger share `PackageGpuRenderer::advanceFrame`. Not changed: no GPU shader or particle layout.
- **Tests.** `--fixed-step`: settings, package block, CpuFountain at 60 Hz bit-identical at 30/60/144 fps over 2 s
  (and different without the fixed step), a 1 s hitch runs 4 steps. `--fixed-step-gpu`: the recorded per-step
  emission counter of `--fixed-step-fixtures` (30/s plus bursts of 5 and 3 inside a 30 fps frame) is the exact
  expected sequence at 30/60/144 fps. Engines (fixture `fixed-step`): `Tests/Engines/fixed_step.py`
  plays 1 s at 30/60/144 fps in every engine and requires bit-identical CPU
  particles and the whole GPU particle buffer. Native: `liberafx_spawnable_package_version_tests` covers the header
  flag. `liberafx_fixed_step_tests` checks the four C functions on the same fixture (step times n / 60, the
  recorded counter, refusals past the last step).
- **Editor preview at another frame rate.** Timeline **Game FPS** (`EditorPlayback.PreviewFrameRate`, 0 = the
  editor's own ticks, else 1-240): the editor plays real time in whole frames of 1/rate, one preview state per
  frame (at most 8 per editor tick; the rest of a hitch is dropped). The engines already follow the state's
  `ForwardSeconds`, so no preview-protocol field is needed (`--signal-timeline`, PlaybackLoopTests). Godot's package preview (`liberafx_package_preview.gd`) queues each state's time and ends an advance at each one (#250), so two states that arrive in one engine frame (Game FPS above the editor's rate) are two advances, not one merged advance (`package_preview_smoke`).

## Start step (#224)

Decided 2026-12-15. **Rule: Play runs Core's start step, `advance(0, 0)`; the first engine frame advances by its
delta.** The t = 0 burst is born in the start step on CPU and GPU, and no time passes, so the burst stands at its
spawn place in the Play frame and frame N shows N engine deltas of motion.

- **Why this rule.** It is what Core already means by starting: the
  fixed-step clock starts with a zero delta, and the editor preview and past assets run `advance(0, 0)` then 1/60 s
  frames (past-assets.md). The other candidate, "the first Advance after Play spawns", would make the burst's first
  visible position already moved by one frame and would make the first frame's delta differ between engines that
  have one (Godot's first `_process`) and those that do not.
- **Engines.** Unreal (`FLiberaEffectPlay::Play`) and Unity (`LiberaFxEffect.Play`) already ran
  the start step, and their GPU paths spawned a pending burst on a zero-delta dispatch. Godot did not:
  `LiberaFxEffect::play` only armed playback and the GPU renderer skipped every zero-delta frame, so the
  burst appeared one `_process` later and had already moved. Now `play` ends with `advance(0)` and
  `PackageGpuRenderer::advance` reads the burst triggers on a zero-delta frame (`readBurstInputs`).
  Since #574 one rule holds in all three (gpu-children.md §8.5): the first step of a GPU system runs at time 0, and a later
  zero-delta frame steps nothing, so a burst triggered in a pause waits until time moves, as it does for CPU particles.
- **Skinned sources.** When a Skeletal Mesh Point Set source exists, Unreal and Unity run the start step in the
  first frame after the source published its pose, and that frame does not advance further. Godot reads the
  skinned pose from the scene inside every advance (`updateCurrentCamera` → `publishPointSetPoses`), the start step
  included, so it needs no deferral.
- **Tests.** `liberafx_spawn_timing_tests` (CPU reference: 8 particles at x = 0 after the start step and after a
  second zero-delta advance, x = n/60 after n frames), `--spawn-timing` (.NET fixture), and in the engines
  `Tests/Engines/spawn_timing.py`: CPU and
  GPU counts and positions right after Play and after each of the first three 1/60 s frames.

## Warm-up (#419)

**Rule: with an Effect Warmup of W seconds the effect shows at the engine's time t what it shows at t + W without one.**

- **Package.** Header flag 262144: f64 seconds, u16 steps per second. A package without a warm-up has neither.
- **Core.** The first advance starts the effect as always; `SpawnableHost::warmUp` then runs ordinary advances of one step each
  until W is reached, in that same call. A step is the package's fixed step, else 1/rate; the last one may be shorter. From then on
  the host adds W to the times the engine gives, and `timeSnapshot().realTime` takes it off again, so engines know nothing of it.
- **During it** the owner, the game's values and the quality are those of the start, the time scale is 1, a freeze waits, Output
  Signals and the host's Signal events are not queued, and Output Properties are published once at its end. The host is alone with
  its own World Fields, in an effect world too: the world's time has not moved. The wind that its Fields leave
  behind (Linger) goes into the world's grid once, at the next frame before that grid's step, to the nearest cell when the effect
  does not stand at the Field origin.
- **GPU particles (#562).** Core records the steps of the warm-up as it does those of a fixed step ("GPU per step" above), step 0 being the
  start with a delta of 0. The engine dispatches each GPU program once per step before its first draw. A scope that begins within the
  warm-up runs from its own first step.
- **A heavy one goes on over several advances (#630).** Core alone decides it, from the package, so every engine and every computer cuts at the
  same steps, also one without a graphics card. The work of a step is, for each GPU program of the effect and of its groups, the capacity and
  4,096 for the dispatch (`kLbWarmupProgramWork`); one advance takes the steps that fit in `kLbWarmupWork`, at least one. An effect without GPU particles is never cut. In the meantime:
  - `displayHidden()` is true, which the engines ask before they draw. The game is not told Hidden or Shown.
  - The engine's time does not count: the effect begins when it is warm, and the rule above holds from there. `timeSnapshot().realTime` is the engine's time all the while.
  - The warm-up keeps the owner of the start. When the owner has moved by then, the last part is not shown either, and the next step takes the way as one after a rest (no births along it).
  - Signals that the game sends wait for its end. Input Properties do not: a new value counts from the next part on. Finish and Stop act at once.
  - An Advance By is the game's own time: it takes all that is left, then its seconds.
  - What the GPU sends back may arrive within the warm-up.
- **Not in it:** fluids, which take one step at its end; what comes back from the GPU, which comes frames later (events, World Fields and
  Point Sets that GPU particles make for the CPU); and the history of Trail ribbons, which the drawing side keeps per drawn frame.
- **Groups** have none: an instance that runs ahead would need its own time in the host's queue of Delays, which has one clock.
- **Tests:** `--warmup` (every bundled effect, alone and in an effect world), `liberafx_cpu_particle_stage_time_tests`,
  `liberafx_spawnable_package_version_tests`, `liberafx_gpu_frame_fixture_tests` (in parts the GPU gets the same steps as at once), and `Tests/Engines/effect_nodes.py` (CPU and GPU).

## Later

- #117 stage 4 (frozen past assets compared at fixed times) builds on promise 1 and 2 with fixed 1/60 steps:
  done as `--past-assets`, see [past-assets.md](past-assets.md).
