# CPU topology core

This is a renderer-independent, caller-buffer C++ API, not an automatically
executed particle feature. It does not own particles, schedule jobs, serialize
definitions, or connect to a renderer, GPU, editor, or material system.
For paths, ribbon geometry, and CPU particle style alignment, see
`docs/design/topology-paths.md`.

Who uses what (2026-12-22, #372):

- `buildRibbon`, `buildPaths`, `resetSequential` and `updateSequential` are the CPU reference of the GPU verification
  (`LbGpuVerificationTopology.h`): the C calls `libera_gpu_verification_topology_prepare` and
  `libera_gpu_verification_ribbon_copy` that Unity uses, and the same class in the Unreal and Godot plugins.
- The other builders and queries of `LbTopology.h` are called only by tests. What an effect draws comes from the Topology graph's own code
  (`Core/Source/Renderer/Ribbon/LbRibbonTopology*.cpp` and the GpuTopology shaders).

## Identity

A host does not hand out topology nodes. Read the live particles with `SpawnableHost::cpuParticleRead`
(C: `libera_spawnable_host_scoped_cpu_particle_read` in `Particles.h`); the particle ID is the spawn
order within one system lifetime, not across systems, and restarts at 1 when a pool hands the host out again
(`debugGeneration()` changes with it). A caller that builds a `Node` puts that generation in `NodeRef::scope`, the
instance's container and ID in `owner` and `instance`, and the system's ID in `system`. GPU slot indices are not
particle IDs.

The snapshot (`cpuTopologySnapshot`), the lifecycle journal with its coordinators and `liberafx/Topology.h` were
removed in #372: no engine drew from them, and every host paid for them.

## Particle ribbons

Particle Trail and Chain ribbons are drawn by the Topology graph's Ribbon renderer
through `libera_ribbon_topology_*` (see `Renderer.h`). The former private
CPU Ribbon owner, playback, queue and consumer APIs were removed in #82 W3-2.

## Sequential updates

`updateSequential` requires the complete ordered birth/death history, including births and deaths between two sets of
nodes. Differences of particle reads and the Property/Signal event queue do not provide it. Within a step the deaths
of the update come before the births of the spawn phase, and births are in ID order.

Node and edge arrays form one immutable snapshot; the caller owns their storage
and serializes mutation versus readers. Builders use caller-owned scratch and
do not intentionally allocate. Edge indices are snapshot-local and each edge
also stores both endpoint references. `validate` detects reuse of an index for
a different identity. `rebindSurvivors` copies edges between still-live
identities and drops edges incident to missing members, without reconnecting.
It does not check the actual simulation: the host must supply an accurate live
snapshot and must not consume an old snapshot as though it were current.
On the next simulation step, the old snapshot is historical. Capture new live
nodes and rebind/rebuild before consuming; discard snapshots on host release,
reset attempt/failure or scope retirement.

## Implemented subset

- One ordering/group key per node, deterministic sequential builder, explicit
  edges, and directed nearest-K radius edges via a rebuilt uniform grid.
- Group members, unique incoming/outgoing/either neighbors, Euclidean distance,
  bounded multi-source hop or nonnegative weighted graph distances, scalar
  linear/smoothstep/constant falloff, scalar blends, neighbor aggregates and
  bounded synchronous whole-snapshot scalar neighbor propagation.
- Builders report zero written on failure; their output memory is unspecified.
  Graph-distance output is unspecified on failure. Spatial candidate checks
  and graph selection/edge inspections use explicit budgets. Search budgets do
  not include input validation, sorting or spatial cell lookups. A nearest-K
  limit selects K; it is not an overflow diagnostic.
- Explicit builder, neighbors and scalar neighbor aggregation use caller-owned
  index scratch and sorting rather than quadratic duplicate scans. Propagation
  uses the same sorted reduction without revalidating the view per node.
  Explicit builder requires one index per input edge; neighbor queries/aggregates need
  one per matching edge (plus self for the aggregate). Insufficient scratch
  is an explicit error. These calls have no time budget; validation and sorting
  still cost O(V + E log E). Spatial and distance budgets likewise exclude
  validation and sorting and are not whole-call wall-time limits.
- `group` is an ordering/query key, not a complete multiple-membership model.
  Edge relation IDs are caller-defined. Unreachable distance is distinct from
  zero; equal-distance sources and nearest neighbors use NodeRef order.
  Coordinates and distances use caller-supplied space and units.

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
## Scalar attribute propagation (standalone CPU operation)

Authoring intent: spread a scalar such as heat or intensity by one neighborhood
step, without particles later in snapshot order reading already updated values.
`propagateNeighbors` is the Core operation for this intent. The private
experimental CPU Sprite alpha profile described above calls it on captured
Chain data; this is not a general authored attribute, editor node or GPU
implementation. No production authoring workflow or GPU capability is claimed.

The caller supplies immutable View and scalar input arrays, separate scalar
output, index scratch, explicit options and a per-call search budget. For every
snapshot index i:

1. Select neighbors relative to i using Direction and optional relation ID.
   Incoming reads predecessors; Outgoing reads successors. Undirected edges
   are traversable in both directions for every Direction.
2. Optionally add i itself, then sort by snapshot index and deduplicate.
   Parallel edges (same/different relations, opposite directed edges, mixed
   directed/undirected edges) never multiply a selected neighbor. Edge weights
   are ignored, though validate still requires finite nonnegative weights.
   Self edges in View remain InvalidHandle, even when filtered out or when
   includeSelf is true. includeSelf adds the current input exactly once.
3. Reduce selected INPUT scalars using Sum, Average, Minimum or Maximum, in
   ascending snapshot index / NodeRef order. No read uses output. Average uses
   checked sum divided by unique count; it can report ArithmeticOverflow even
   when a mathematically rearranged average would be finite. There is no
   compensated-sum or arbitrary-precision promise. Finite negative scalars
   are valid.
4. An empty set follows the required EmptyNeighbors policy, for all reductions:
   Error -> InvalidArgument, KeepInput -> values[i], Zero -> explicit scalar 0.
   No silent identity value for Sum/Minimum/Maximum or implicit empty average.

This is one unweighted pass, not blending with a rate, recursive diffusion,
multi-hop reachability, iteration to convergence or event propagation. The
caller can alternate two owned scalar arrays for successive passes, accepting
each only on Ok and supplying a fresh explicit budget. Do not copy partial
results back into the input or read a buffer while a pass is writing it.

### Storage, validation and failure

- valueCount and output capacity must each be >= nodeCount; shorter buffers
  return InsufficientWork before any output/scratch write. Extra scalar input
  and output capacity are ignored (including nonfinite input suffixes).
- Scratch capacity is the maximum number of matching incident EDGES for any
  one node, plus one if includeSelf, before deduplication. Reused for each node,
  not multiplied by nodeCount. Providing edgeCount + includeSelf entries is a
  conservative bound if that addition is representable; compute it with
  checked arithmetic. Short scratch returns InsufficientWork during processing;
  it can fail even when the final unique neighborhood would fit.
- All nonempty active spans need nonnull pointers. The checked spans are the
  node and edge arrays, first nodeCount input/output scalars, and the ENTIRE
  declared scratchCount index range. All must be pairwise disjoint; exact and
  partial aliasing, including in-place input/output, return InvalidArgument.
  Byte-length/address overflow also returns InvalidArgument. Buffers must be
  valid objects of the declared size/type; range checking cannot validate
  arbitrary pointers. written is a separate caller-owned scalar and must not
  alias any span. No storage is retained and no dynamic storage is allocated.
- Preflight order: validate option enums, check scalar capacities, check
  pointers/ranges/overlap BEFORE dereferencing the View, validate the whole View,
  then check ALL nodeCount input scalars for finiteness. NonFinite is returned
  even for an isolated node or a
  scalar excluded by filtering/Zero policy. Invalid/stale edges are rejected
  even if a relation filter would exclude them. This stage writes neither
  output nor scratch. As with other APIs, written is set to zero at entry.
- Processing can fail on budget exhaustion, scratch shortage, Error policy,
  or accumulation overflow. On ANY failure written=0; output may contain an
  already-written prefix, scratch is unspecified, and the WHOLE output must be
  discarded. There is no transactional rollback or resumable prefix.
  Success writes exactly nodeCount outputs and sets written=nodeCount.
  Output beyond nodeCount and scratch beyond scratchCount are untouched.
- Empty View with valid options accepts null/zero buffers and zero budget,
  returns Ok and written=0, including Error/includeSelf. An isolated node with
  includeSelf needs one scratch entry and returns its own finite input.

### Cost and search bound

Every node begun consumes one budget unit and every logically inspected edge consumes
one, BEFORE relation/incidence filtering. A complete pass therefore consumes
exactly V*(E+1) units, including isolated nodes and filters matching no edges.
The implementation decrements a remaining counter rather than multiplying
counts, avoiding budget arithmetic overflow. Zero budget on a nonempty valid
snapshot returns InstructionBudgetExceeded; exactly sufficient budget succeeds
if other contracts hold. Insufficient scratch may stop a node before all its
edges are inspected. Competing failures are not a retry/continuation protocol.

The search budget is NOT a wall-time or whole-call instruction bound. One
O(V+E) View validation and O(V) scalar validation are outside it, as are sorting
and reduction. Total worst-case work is
O(V+E + V*E + sum(k_i * log(k_i+1))), with k_i the pre-dedup candidate count
including self; caller scratch is O(max k_i). When V and E are each at least 16,
budget > E, and the original edge array is nondecreasing by BOTH source and
target indices, an O(E) check selects an ordered scan. It merges the two incident
edge ranges in original edge order, charges skipped edge spans without visiting
each edge, and retains the same scratch checks and sorted reduction. This
includes directed, undirected, parallel and filtered edges. Its actual work is
O(V+E + sum(k_i * log(k_i+1))), with no additional scratch or allocation.
Small snapshots, low budgets and any nonmonotone endpoint column fall back to
the original per-node scan. No edge order is required of callers. This is not
a general adjacency index; unqualified inputs retain the original worst case.
The threshold is a heuristic, not a measured performance guarantee. Callers
must bound snapshot sizes, scratch capacity AND search budget.

Focused source coverage in TopologyTests.cpp includes a two-pass chain proving
snapshot rather than in-place cascading behavior; all four reductions; relation
and direction handling; undirected and parallel edges; self inclusion; isolated
nodes/empty View; explicit empty policies; deterministic, cancellation-sensitive
edge reordering; exact/short budgets; guarded scratch/output capacities; null,
nonfinite, stale and invalid input; partial output failures; overlap and byte
range overflow; and finite Sum/Average overflow. These changes have only been
inspected statically: builds, test execution and engine startup were prohibited.
Ordered-scan source coverage also compares against an independent per-edge
reference across directions, filters, reductions, self/empty policies, budget
and scratch boundaries, overflow, and an unordered fallback.
Runtime correctness remains to be established by the user's build and focused
test execution. No engine/UI or GPU acceptance criterion is closed by this work.

Not implemented: automatic topology scheduling, standalone enforced scope
allocation, definition serialization and capability metadata, multiple group
membership, event/attribute adapters, incremental spatial updates, reconnect or
history policies, general path/strong-component queries, geodesic distance, vector or
color operations, weighted propagation, and multi-pass/convergence scheduling.
Neither renderer consumption nor actual authoring workflow is established by
this API.
