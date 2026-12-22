# CPU topology core

`LbTopology.h` declares nodes, edges and their checks. It is a renderer-independent, caller-buffer C++ API, not an
automatically executed particle feature. It does not own particles, schedule jobs, serialize definitions, or connect
to a renderer, GPU, editor, or material system.
For paths, ribbon geometry, and CPU particle style alignment, see
`docs/design/topology-paths.md`.

Who uses what (2026-12-22, #372):

- `buildRibbon`, `buildPaths`, `resetSequential` and `updateSequential` are the CPU reference of the GPU verification
  (`LbGpuVerificationTopology.h`): the C calls `libera_gpu_verification_topology_prepare` and
  `libera_gpu_verification_ribbon_copy` that Unity uses, and the same class in the Unreal and Godot plugins.
- What an effect draws comes from the Topology graph's own code
  (`Core/Source/Renderer/Ribbon/LbRibbonTopology*.cpp` and the GpuTopology shaders).

## Identity

A host does not hand out topology nodes. Read the live particles with `SpawnableHost::cpuParticleRead`
(C: `libera_spawnable_host_scoped_cpu_particle_read` in `Particles.h`); the particle ID is the spawn
order within one system lifetime, not across systems, and restarts at 1 when a pool hands the host out again
(`debugGeneration()` changes with it). A caller that builds a `Node` puts that generation in `NodeRef::scope`, the
instance's container and ID in `owner` and `instance`, and the system's ID in `system`. GPU slot indices are not
particle IDs.

The snapshot (`cpuTopologySnapshot`), the lifecycle journal with its coordinators and `liberafx/Topology.h` were
removed in #372: no engine drew from them, and every host paid for them. So were the builders and queries of
`LbTopology.h` (sequential, explicit and spatial edges, neighbours, distances, propagation): only tests called them.
The Topology graph has a layer for each of these rules.

## Particle ribbons

Particle Trail and Chain ribbons are drawn by the Topology graph's Ribbon renderer
through `libera_ribbon_topology_*` (see `Renderer.h`). The former private
CPU Ribbon owner, playback, queue and consumer APIs were removed in #82 W3-2.

## Sequential updates

`updateSequential` requires the complete ordered birth/death history, including births and deaths between two sets of
nodes. Differences of particle reads and the Property/Signal event queue do not provide it. Within a step the deaths
of the update come before the births of the spawn phase, and births are in ID order.

## Nodes and edges

Node and edge arrays form one immutable snapshot; the caller owns their storage and serializes mutation versus
readers. Nodes are sorted by `NodeRef`. Edge indices are snapshot-local and each edge also stores both endpoint
references: `validate` rejects an index that now names another particle, self edges, and weights that are negative or
not finite. `group` and `order` are the keys of the sequential update. Coordinates use caller-supplied space and units.

## CPU graph Nearby Particles (authoring query)

`CpuParticleNeighbors` is the first author-facing CPU-graph spatial query. It is
not built on `LbTopology` snapshots: it queries the owning CPU Particle system's
own start-of-step snapshot (`NeighborIndex`, CpuParticles internal), the same
point where Read Particle By ID captures. The compiler lowers each connected
output to hidden runtime nodes `CpuParticleNeighborScalar` (op 0x67, Float kinds
0 count, 2 nearestId, 3 nearestDistance), `CpuParticleNeighborBool` (op 0x69,
Bool kinds 1 found, 4 complete, written as 0/1) and `CpuParticleNeighborVec3`
(op 0x68, kind 5 center) with stable SHA-256 IDs. Each op rejects other kinds.

- Contract: others strictly within radius of the querying particle's live
  position, self ID excluded; nearest ties choose the lower particle ID; empty
  result gives nearestId 0, nearestDistance = radius and center = position.
  Radius must be finite, > 0 and <= 1e15; limit an integer 1..65536; other
  values, non-finite query positions or non-finite live positions at capture
  are explicit errors (InvalidArgument / NonFinite), never clamped.
- Budget: each visited cell and candidate costs one unit. Exhaustion sets
  complete = false and the result covers only examined candidates.
- Memory: reserved once at system creation, only when the ops are bound;
  capture and up to four lazily built power-of-two hash-grid levels per step do
  not allocate. Additional radii reuse the nearest coarser level (exact, one
  cell ring) or a finer one with a wider ring. An exact per-step cache answers
  repeated identical queries (multiple outputs of one node) once.
- Unused systems pay nothing. A stage containing the ops leaves the batch plan.
- Not yet: GPU parity, relation/identity edges into `LbTopology`, Field input,
  nearest-K lists, debug visualization and samples.

### Read Particle By ID lowering (Found is Bool)

`CpuParticleReadById` reads the same step-start snapshot. Each connected output
becomes a hidden runtime read with ID SHA-256("LiberaFx.Cpu.ReadById.v1:
{node}:{port}"). Found lowers to `CpuParticleReadByIdBool` (op 0x6A, attr 0
only, Bool 0/1) so it can drive Bool inputs; life, age and custom use
`CpuParticleReadByIdScalar` (0x1A), size 0x1B, position/velocity 0x1C, color
0x1D. Custom-node inputs are 4-lane records: id = inputs[0], attr = inputs[4],
slot = inputs[8].

- 0x6A: a non-finite, non-positive or absent ID reads false (Ok, like 0x1A);
  attr other than exactly 0 (or non-finite) is InvalidArgument.
- 0x1A..0x1D keep their type IDs, opcodes and fallbacks (all lanes 0 for an
  absent or invalid ID). Their handler previously read attr/slot from lanes 1/2
  of the id record (always 0), so every read returned the found flag in lane 0;
  it now reads inputs[4]/inputs[8], matching the bytes the compiler has always
  emitted. No bytecode change: old packages read the requested attribute.
- Packages using Found now contain 0x6A instead of 0x1A attr 0; runtimes
  without 0x6A reject them as an unknown custom node. Direct 0x1A attr 0 use
  (Float found) is still accepted.

### Particle Path Position (birth-order Break segments)

The node is available in Update; the Spawn stage is rejected.

Authoring intent: place particles along the segment they form in birth order,
e.g. taper a spark trail or grade dust along its length, and walk to the
adjacent particle. Author node `CpuParticlePathPosition` (typeId ...06d, no
inputs) has outputs found (Bool "On Path"), index, count ("Segment Count"),
normalized, distance ("Distance Along Segment"), length ("Segment Length"),
previousId, nextId, segmentId. The compiler lowers each connected output to a
hidden runtime read with ID SHA-256("LiberaFx.Cpu.Path.v1:{node}:{port}")
first 16 bytes: `CpuParticlePathBool` (op 0x6C, kind 0 found) or
`CpuParticlePathScalar` (op 0x6B, kinds 1 index, 2 count, 3 normalized,
4 distance, 5 length, 6 previousId, 7 nextId, 8 segmentId). Each op takes one
input (kind = inputs[0]); any other kind for that op, a fractional or
non-finite kind is InvalidArgument with output 0.

Contract (`PathIndex`, LbCpuParticlesInternal.h). Reference: the
births and deaths in order (group 0, order = spawn ID) through
topology::updateSequential, i.e. Death Policy = Break:
- Birth: an edge tail -> new exists only if the previous Birth (the tail) is
  still alive; a dead tail (tombstone) makes the new particle a segment head.
- Death: removes both incident edges; neighbors are NEVER reconnected.
- Runtime model: noteBirth(slot, id) runs at exactly the three Birth
  sites (tick spawn loop, spawnBatches replay and batch success), including a
  particle that dies in its birth step, and stores predecessor[slot] = the
  previous Birth's ID. Equivalence: IDs are never reused within a lifetime and
  the dead never revive, so the Sequential edge pred(X) -> X exists iff
  pred(X) is alive now; then pred(X), being the last Birth before X, is the
  immediately older live particle. Capture sorts active slots by spawn ID and
  starts a segment wherever predecessor[slot] != ID of the previous element.
  Slot reuse is covered because identity is the spawn ID. resetForPoolReuse
  restarts IDs and therefore clears lineage. CpuParticleWorld::clear()
  deactivates every slot; later
  births see a dead predecessor and start new segments.
- Capture happens at step start, after the Read By ID snapshot and Nearby
  index. A particle spawned during the step (or a slot reused with a new ID) is
  off the path until the next capture. Spawn could therefore only ever read
  absence: the compiler rejects the node in CpuParticleSpawn and initialize
  returns UnsupportedBinary if 0x6B/0x6C is bound in stage 0. In Update the
  birth-step evaluation (stepDelta 0) reports On Path false.
- Segment-local values: index = rank - segment head; count = segment size;
  normalized = index / (count - 1), 0 when count is 1; distance = Euclidean
  start-of-step simulation-space length from the segment head; length =
  segment total; previous/next = neighbors in the same segment (0 at an end);
  segmentId = head spawn ID. Off the path: found false,
  index/normalized/distance -1, count/length/IDs 0.
- Non-finite position or arc length: capture returns NonFinite, no slot is on
  the path, and the tick fails like the Nearby capture.
- Memory: order/rank/segment begin/end (uint32), captured ID and predecessor
  (uint64), distance (double) per slot = 40 bytes, included in the 512 MiB
  system budget and reserved once at initialize only when 0x6B/0x6C are bound
  (noteBirth is a bounds-checked no-op otherwise). Capture is O(N log N) per
  step without allocation; a query is O(1). Stages using the node are not
  batched.

Not yet: Reconnect/other death policies, per-group paths (topology group
keys), distance or lifetime break rules, weighted or graph-distance queries,
Spline/Path sampling of arbitrary edges, GPU Particle stages. Verification:
focused test source only, not built, run or observed in any engine:
- Core/tests pathPositionTests: part-level journal -> updateSequential
  equivalence, owner rejections, overflow, NonFinite, invoke kinds.
- Core/tests pathPositionWorldTests: hand-built typed stage programs in a
  real CpuParticleWorld (scalar and batching-enabled creation). Spawn sets
  life from the particle ID, so a zero-life transient, same-step slot reuse,
  tail tombstones and middle deaths come from real ages; Update writes every
  kind to custom slots read through readMaterialCustom. Each step compares
  the observed values with the Sequential owner fed by the drained journal
  and topologySnapshot at the previous boundary, then repeats after a pool
  reset with a new generation. Also: Spawn-stage binding rejected by create,
  no reservation without the node. Path positions stay at the origin there,
  so non-zero distances are covered only by the part-level test.
- Tests VerifyParticlePathPosition: compiler lowering and Spawn rejection.
  No converter-produced package containing the node is executed yet.
