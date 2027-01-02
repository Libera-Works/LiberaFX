# Topology backend: CPU particle topology on GPU compute (#88)

Status: implemented in Core, the C ABI and the three engines (see Progress at the end).

## What the user chose (2026-12-12)

- The choice is made once, at runtime initialization: a host creation option in C++ and the C ABI, fed by a
  per-engine project setting. It is not part of the package (`.lfxp`) or the authoring graph; both stay unchanged.
- **GPU particles always build their topology on the GPU**, as before. The option is only about **CPU particles**.
- Two values:
  - **Parent** (default): follow the particle type. CPU particles build their topology on the CPU, GPU particles on
    the GPU. This is the behaviour before #88.
  - **ComputeOnly**: CPU particles build their topology with the same compute kernels GPU particles use
    (`Core/Shared/Shaders/GpuTopology/GpuTopology.lsl`).
- The issue's third value, **Hybrid**, is not shipped: with GPU particles always on the GPU it would mean the same
  thing as ComputeOnly, and two names for one behaviour only confuse. The issue text predates this decision.
- When compute is not available, the CPU path runs and a diagnostic says why (below).

## Core guarantees the meaning

**ComputeOnly gives the same strips as Parent for the same particles.** Same strips, same order, same points
(position, width, colour), same splits. Ribbon renderer and every later stage (Width/Tint, the Render Graph, Profile,
geometry) run on that result unchanged, so a Ribbon renderer looks the same under both settings.

How Core keeps that promise:

1. **The GPU decides only the relations.** Core turns the live CPU particles into the GPU particle records the kernels
   read (`LiberaTopologyComputeParticle`, the shader's `LiberaParticle`), picks the kernel constants and the
   dispatch list (`libera_ribbon_topology_compute_prepare`). The kernels find which particles connect, in which order,
   the Trail history, the propagated colours and the Shortest Path reach. The kernels run with Tint 1, Width Scale 1,
   no taper and no Filter. Core reads the points back (`libera_ribbon_topology_compute_complete`) and applies the
   Filter, Subdivisions and the tail taper with the same CPU code as Parent (`addStyledStrip`).
2. **Particle order is spawn order.** CPU particles have no GPU slot. Core packs the live particles in id order
   (spawn order) into slots 0..n-1 and gives slot k the age n-1-k, so the kernels' "older" (larger age, ties: lower
   slot) is the CPU's "lower id". Chain links the next slot (all slots are live), Shortest Path seeds at slot 0, the
   oldest, as the CPU seeds at the lowest id.
3. **Trail keeps a stable slot per particle.** Trail history lives on the GPU per slot, so a particle keeps its slot
   for as long as its trail is drawn, also after it died (its trail shrinks from the tail, as on the CPU). A slot is
   free again once every point of the dead particle's trail is older than Max Age. Core gives each occupancy its own
   seed, so a reused slot starts a new trail.
4. **Trail time is exact.** Instead of seconds (float on the GPU, double on the CPU) Core sends frame ordinals: Time is
   the ordinal of this update and Max Age the distance in ordinals to the oldest update whose time is still within
   Max Age (double comparison on the CPU side). The kernel's `w >= Time - MaxAge` then keeps exactly the points the CPU
   keeps. The same time twice replaces the last point; a time that goes back resets, as on the CPU.
   **Max Length (#149)** travels in `Center.w` (Trail has no centre). After the age cut, whole segments past the
   length drop and the oldest kept point moves toward the next one (position, width, colour) but keeps its time, so
   the ordinal comparison above still agrees. The last committed point is never dropped. Every length cut is added to
   the slot's emitted length: the History width row is `(width, emitted, 0, 0)` and Meta.w gains bit 4 ("the ring slot
   before x still holds the last dropped point", so a trail emptied by age adds the gap to that point when it
   restarts). Build adds the strip's emitted length to U in UV mode 4 (Tile (World)), wrapped by the repeat length
   (`Uv.y == 0`); the compute path asks for the raw value instead (`uvMode 4, uv = {1, 1}`) and Core reads it back as
   the strip's origin, so `generate_points` sets `uvOrigin` like the CPU path.
5. **Strip order is canonical.** On the GPU the strips stand in the order of the slots that build them, whatever thread
   comes first (#634): Count notes how many points and strips each slot makes and adds them up in a tree (`Places`,
   `GpuStripPlaces.lsl`, 16 entries a node), and Build takes the sum of all slots before its own. A pair belongs to the lower
   slot when both list it; the strips of Custom Topology stand by birth rank. The CPU's order is another one for some rules, so Core
   sorts: with rule bit 15 ("identify") set, Build writes each point's source slot into the point's spare lane (as a
   float value, exact below 2^24: raw slot bits would be denormals, which D3D11 shader compilers may flush), and Core
   puts the strips in the order in which the CPU emits them: Chain / Sequential / Radial by the first slot, Trail by particle id,
   Spatial / Propagation by (lower slot, higher slot), Shortest Path by the head's slot.
6. **Shortest Path converges.** Relax runs n-1 times (n live particles), enough for any path, so the reach equals the
   CPU's Dijkstra distance. A pass reads the distances of the pass before and writes another set (#650), so pass k knows every
   path of up to k links and nothing else, in any order of the threads. A pass after one that changed nothing returns at once.
   GPU particles get at most 128 passes (`gpu_work::kLbMostPathLinks`): what is further away is not joined. Propagation runs its Passes (1..4) as on the CPU.

7. **Surface Edges (#479) has no history and no search.** The edges come from the triangles of a Point Set
   (`SurfaceEdges` in `LbPointSet.h`): each once, corners at the same place of rest counted as one, stored for each corner
   as the higher corners it is joined to. Only a change of the surface makes them again (`revision`).
   - **Which particle is on which corner.** The place that Point Set Sample gives its id: id mod n for n points. Every n births
     are a round, and only one round is joined. So a net does not change when a slot is used again.
   - **On the GPU** a slot's particle number is the newest birth number below the total that falls on the slot, so the engine hands the
     spawn total to the Build kernel. `packSurface` writes the edges behind the rows of the Point Set (row 3 is `n, total >> 16,
     total & 0xffff, 0`). A corner writes the edges to its higher corners. The space is 6 points a particle, enough for a
     closed surface (3 edges a corner on average); more edges are dropped. Event Spawn has no such birth number: the converter
     refuses it.

- **Which particles can be neighbours (#524).** Spatial, Shortest Path and Propagation share one search, so Min Distance and Join Group
  are settings of all three. The rule stands once in Core (`ribbon_topology::mayJoin`) and once in its twin for the kernels
  (`LiberaTopologyMayJoin`, GpuTopologyJoins.lsl), and both the search and the links ask it. A particle that may not join takes no place among
  the nearest ones. The group is a scalar attribute; two are of one group when the numbers are equal (-0 is 0). The kernels find it from
  the constant `Reset`, which these rules do not use otherwise: packet slot, type from bit 16, `LIBERA_RIBBON_JOIN_*` from bit 18, 0 for no
  groups. On compute for CPU particles the record's Seed carries the group, because these rules do not read the Seed.
- **Who does not use them pays nothing (#524).** The rule is not in the kernels of `gpu-topology`. A second module, `gpu-topology-joined`,
  is the same source with GpuTopologyJoins.lsl in the place of GpuTopologyNear.lsl, and has the four kernels that ask for neighbours:
  Neighbors, Relax, Count and Build. Core names it in a work list only for a neighbour rule with a Min Distance or a Join Group
  (`gpu::gpuTopologyJoins`); Seed, Trail and Args stay in `gpu-topology`, and the bindings and constants are the same. Godot and Unity make
  its programs only for an effect that needs them; Unreal compiles it with its other global shaders. The plain kernels compile to the
  code of before (fxc: Neighbors 220, Relax 285, Count 1280, Build 3465 instruction slots); the joined ones have 329, 401, 1398 and 3579.
  On the CPU `neighbourEdges` chooses once between two searches, so the inner loop of a plain topology has only its radius test.

What a ribbon reads of its particles' own attributes (#494, #507, #524) goes one way:

1. The author chooses an attribute by its name; the converter finds its place and refuses a name that the particle does not have.
2. Only particles have such attributes. A Field, a Point Set or a point list is refused with a message that says why.
3. Each number is one scalar: a width is one, a direction is three, a group is one.
4. On the CPU Core reads the rows of the Custom channels from the host by slot (`cpuParticleReadMaterialCustom`); no plugin reads them.
5. On the GPU the kernels read the word from the particle's row by packet slot (`LiberaRibbonParticleBits`, RibbonPointValues.lsl).
6. The types of the GPU are Float, Int, UInt and Bool; the CPU has floats. A Bool is 1 or 0 on both.
7. An attribute that nothing writes is 0 on both, and it is not stored.
8. The values are those of the last step, also when the ribbon is drawn between two steps.
9. The rule stands once in Core and once in the shared shader, never in a plugin.
10. A ribbon that reads none has no buffer for them, and its package says nothing of them.

They differ in when they are read: #494 and #507 change how a strip looks, so the values go with each point and mix between two particles.
#524 decides which strips there are, so it reads the particles before any strip exists, and a group never mixes.

Limits of "the same":

- **Precision.** The neighbour rules (Spatial, Shortest Path, Propagation) compute their distances, the radius test,
  the nearest-first lists (ties: lower spawn index) and the Shortest Path sums in binary32 on the CPU as the kernels
  do (#213: a near-tie of two paths picked different previous particles when the CPU summed in double). Float
  addition is monotonic, so the CPU's Dijkstra and the kernels' relaxation reach the same sums. Left: a GPU's own
  `sqrt`/`dot` may round a distance one ulp differently from the CPU's, and Max Segment / Min Distance still compare
  doubles on the CPU; a value within that rounding of a limit or a tie can still decide differently. Propagated
  colours and Shortest Path alpha are float sums (a few ulps). Nothing else differs.
- **Custom Topology stays on the CPU.** A CPU particle package carries the custom rule as CPU bytecode (LFTP); the
  GPU kernel needs the interpreter packet the compiler only writes for GPU particles. ComputeOnly reports
  `RuleNotOnCompute` and runs the rule on the CPU. Adding the packet changes the package format, so it is not part
  of #88.
- **Topology Points (#103) inside the simulation stay on the CPU.** Point Sets read a topology's strips while the
  CPU particle simulation steps (`LbCpuParticlePointSets.cpp`), where no engine dispatch is possible. The option
  applies to the topologies the engines draw (Ribbon renderer, through the ribbon adapter).

### Limits where ComputeOnly uses the CPU

The CPU path runs when compute cannot give the same result. For the rules without history (all but Trail) this is
decided per update, and the result is the same either way. Trail has its history on the GPU, so it decides once and
only switches to the CPU for good (and restarts its trails) when it has to.

| Reason (`LIBERA_TOPOLOGY_FALLBACK_*`) | When | Lasts |
| --- | --- | --- |
| `NO_COMPUTE` | The engine gave no compute executor (no compute shaders, Godot Compatibility renderer, a custom engine without one). | Until an executor is set |
| `RULE_NOT_ON_COMPUTE` | Custom Topology, Point Order and Surface Edges. | Always |
| `TOO_MANY_PARTICLES` | A neighbour rule (Spatial, Shortest Path, Propagation) with more than `LIBERA_TOPOLOGY_COMPUTE_MAX_NEIGHBOUR_PARTICLES` (8192) live particles, the GPU neighbour limit. | That update |
| `TRAIL_TOO_LARGE` | Trail whose Max Particles x Trail Points is over `LIBERA_TOPOLOGY_COMPUTE_MAX_TRAIL_POINTS` (2^20 history points, 48 MiB). | Always |
| `TRAIL_SLOTS_FULL` | More live and still-drawn dead Trail particles than the slots (twice Max Particles, within the history budget). Trails restart on the CPU. | Until reset |
| `COMPUTE_FAILED` | The executor failed (device lost, out of memory) or returned a malformed readback. Trails restart on the CPU. | Until reset |

The adapter keeps the last reason and counts updates per backend (`libera_ribbon_adapter_topology_status`,
`ribbon_adapter::Geometry::topologyStatus`). Engines log the reason once when it changes.

## Engines carry out the execution

- **The setting.** Unreal: Project Settings > Plugins > Libera Topology > `Topology Backend`
  (`ULiberaTopologySettings`) and the component's `Topology Backend` (Project Default, Parent, ComputeOnly).
  Godot: project setting `libera_fx/runtime/topology_backend` (Parent, ComputeOnly) and the player's
  `topology_backend` (-1 = the project setting). Unity: `LiberaFxTopology.DefaultBackend` (set it from start-up code
  before effects play) and the component's `Topology Backend` (Project Default, Parent, ComputeOnly). Each one fills
  the host option
  (`SpawnableHostOptions::topologyBackend`, C `LiberaSpawnableHostOptions::topologyBackend`) when the host is
  created. Changing it applies to hosts created afterwards.
- **The executor.** Each Ribbon renderer of a CPU particle (or Field) topology gets an executor from its engine when the
  host's option is ComputeOnly and the engine can run compute. The executor owns the GPU buffers of that draw
  (Particles, History, Meta, Points, Segments, Counters, PointRows, and Drawn = Particles again, #277), keeps History and Meta between updates when the
  frame asks (`keepState`), zeroes Counters before the first dispatch, runs the dispatch list
  (`ceil(capacity / 64)` groups each, rule word per dispatch) and reads Counters and the used Points back.
- **Timing: the same frame, no latency.** The executor waits for its readback inside the update, so the strips of
  frame N are drawn in frame N, as on the CPU. The cost is a GPU round trip per Ribbon renderer and update; nothing is a
  frame late. (A one-frame-late, non-blocking mode would change what is drawn, so it is not offered.)
- **Thread.** The update and the executor run on the engine's owner thread (game thread / main thread). Unreal
  (`FLiberaGpuTopologyCompute`) enqueues the RDG passes and waits for the render thread; Godot
  (`TopologyCompute`) uses a local RenderingDevice on the main thread (`submit`/`sync`), so the Compatibility
  renderer has none and reports `NO_COMPUTE`; Unity (`LiberaFxTopologyCompute`) dispatches `LiberaGpuTopology.compute`
  and reads back with `ComputeBuffer.GetData`.
- **Diagnostics.** Unreal and Godot log a warning, Unity a `Debug.LogWarning`, once each time a Ribbon renderer's
  fallback reason changes. Unreal `FLiberaEffectPlay::GetTopologyBackendInUse` / `GetTopologyRibbons`, Godot
  `LiberaFxEffect.get_topology_ribbons()` and Unity `LiberaFxEffect.TopologyBackendInUse` report
  what is used.

## C ABI (extensible)

- `LiberaSpawnableHostOptions::topologyBackend` (the former reserved field; 0 Parent, 1 ComputeOnly; other values are
  invalid). `libera_spawnable_host_topology_backend` reads it back.
- `liberafx/Renderer.h`: the frame (`LiberaTopologyComputeFrame`), constants (the shader's constant block,
  128 bytes, in its order), particle record (48 bytes: the rows without Velocity), dispatch entries, readback, executor (`structSize` first in
  every struct passed in or out) and `libera_ribbon_topology_compute_prepare` / `_complete` / `_abandon`.
- `liberafx/Renderer.h`: `libera_ribbon_adapter_set_topology_compute` (the engine's executor) and
  `libera_ribbon_adapter_topology_status` (backend used, last fallback reason, counts).

## Tests

- `liberafx_topology_compute_parity_tests` (ctest): compiles `GpuTopology.lsl` as C++ through an HLSL shim (as the
  constraint parity test does), plays the frames Core prepares like an engine and compares every update's strips
  with the CPU path for Chain (with Max Segment and long strips), Sequential, Radial, Trail (Min Distance, deaths,
  slot reuse, same time twice, time going back, Max Length with and without Min Distance, world U), Spatial, Shortest Path (both metrics, falloff, Max Distance),
  Propagation (every aggregate, Include Self) and the Filter, Subdivisions and taper; plus the fallbacks.
- `liberafx_topology_order_tests` (ctest): plays the kernels of every rule, and the links of a Custom Topology, with the
  threads in other orders; the strips and their places must be the same, and Shortest Path must link a long line (#634, #650).
- `liberafx_interop_topology_backend_tests` (ctest): three players of `topo/rules.lfxp` through the C ABI
  (Parent, ComputeOnly with the emulated kernels, ComputeOnly without an executor) draw the same geometry for 120
  frames; the statuses and an invalid backend value are checked.
- Engines run the same comparison on a real GPU: a CPU particle topology fixture drawn with Parent and with
  ComputeOnly must give the same strips (`Tests/Engines/topology_compute.py`).

## Progress

- Core, C ABI, parity and interop ctests: done.
- Unreal (D3D12), Godot (Forward+ and Mobile) and Unity: executors, settings and the comparison tests are done; see
  `docs/ENGINE_PARITY_MATRIX.md`.
