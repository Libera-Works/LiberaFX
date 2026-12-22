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
- The other builders and queries of `LbTopology.h`, the whole-system snapshot and the lifecycle journal
  (`liberafx/Topology.h`) are called only by tests. What an effect draws comes from the Topology graph's own code
  (`Core/Source/Renderer/Ribbon/LbRibbonTopology*.cpp` and the GpuTopology shaders).

## Snapshot and identity

`SpawnableHost::cpuTopologySnapshot` is an explicit, whole-system snapshot
into caller-owned `topology::Node` storage. Supply a `SpawnableDebugTarget`
with the current `debugGeneration()` and desired effect or instance scope at an
owner/job boundary. `debugTarget()` can supply this while its stricter debugger
lifecycle rules permit it; otherwise construct the target from those two public
values. Snapshot access follows the existing CPU read scope rules.
Use `cpuParticleCount` to size the buffer; insufficient capacity is an error,
not truncation. No host memory is retained and no topology is built per frame.
Nodes are sorted by NodeRef, with simulation-space position, group 0 and order
equal to the CPU particle spawn ID (not the pool slot). Callers may change
group/order in their copy before building. Zero capacity and a null pointer
are accepted for an empty system. On error written is zero; output is
unspecified.

`SpawnableHost::debugGeneration()` supplies scope within one runtime
module/process lifetime: creation and successful host-pool reset allocate a
new value from `nextHostGeneration`, which reports overflow rather than
wrapping. `SpawnableDebugTarget` also contains the effect/instance scope. For
instance scopes, the API maps its container UUID and `GeneratorInstanceId` to
`owner` and `instance`; the effect scope uses zero owner/instance. Generation
is 1 within this host-owned world lifetime. Child CPU worlds can be recycled
while the host generation stays unchanged; a new child instance ID separates
them. A stale host generation or absent scope/system returns InvalidHandle.
An existing world can be read before start, after finish, or while a child
retires, just like `cpuParticleRead`; stop/force may clear root particles or
remove child worlds. The snapshot does not invent a stopped-state failure.

Standalone `CpuParticleWorld::topologySnapshot` accepts an identity prefix;
the caller must guarantee a nonzero scope/generation and must change identity
whenever particle IDs can restart. Pool reuse resets `nextId` to 1. Debug
generations alone are not suitable for persisted or cross-process/module
identity. Do not mix separately allocated scope domains without a collision-free
host policy.

The opt-in snapshot is also exposed by
`libera_spawnable_host_cpu_topology_snapshot` and Unity
`NativeSpawnableHostBase.CpuTopologySnapshot`. Both require the current host
generation and separate caller-owned output and scratch. The C ABI uses
8-byte-aligned raw scratch of at least 104 bytes per output-capacity entry;
Unity pins a caller-owned `ulong[]` for the duration and checks alignment
in native code. These are whole-system reads, not paginated 256-node batches.
Capacity failure is explicit; failed reads return zero written and do not alter
the output array. The ABI validates the host before constructing temporary
nodes and constructs only the live count, under one registry/owner guard.
Callers must also exclude direct concurrent native host access. Scratch still
requires capacity-sized storage. See the C header and managed method for full contracts.
The Unity binding needs a matching native plugin with the new entry point;
an older plugin is not silently substituted with legacy particle reads.
Unity's LiberaFxTopologyInteropVerification exercises it through the native
plugin. This snapshot alone does not connect a renderer, GPU backend or authoring UI.

With host journal capture enabled, pool reset invalidates the old host
generation before resetting simulation state, including on failure. Without
capture, the legacy reset path publishes a new generation only on success.
A failed reset may have mutated state; pool release quarantines that host.
Discard snapshots on every reset attempt/failure regardless of capture mode.

CPU IDs provide spawn order only within one system lifetime, not across
systems. GPU slot indices cannot serve as particle IDs: a separate stable
generation/identity scheme is needed before GPU integration.

## Particle ribbons

Particle Trail and Chain ribbons are drawn by the Topology graph's Ribbon renderer
through `libera_ribbon_topology_*` (see `Renderer.h`). The former private
CPU Ribbon owner, playback, queue and consumer APIs were removed in #82 W3-2.

## Sequential lifecycle producer and C++ host boundary

`updateSequential` requires the complete ordered birth/death history, including
births and deaths between snapshots. Neither CPU particle snapshots nor the
existing Property/Signal event queue provide that history. The standalone
`CpuParticleWorld` now offers an opt-in bounded per-system lifecycle journal;
see `LbCpuParticles.h` for its serialized ownership, capacity and failure
contract. The C++ SpawnableHost opt-in capture boundary also has C ABI and
explicit Unity managed bindings. Other engine adapters, renderers and MCP do
not consume the journal. The independent legacy snapshot interop is not a journal.
Do not feed snapshot differences to `updateSequential` as a complete stream.

`SpawnableHostOptions::cpuTopologyJournal` enables bounded per-system capture
before the first tick of root and child worlds. Prepared worlds retain their
reservation across reuse. One coordinator per scope/system captures events
and a matching snapshot with `captureCpuTopologyJournal`; short buffers do not
drain. Only one capture may be outstanding per host; simulation is Busy until
`commitCpuTopologyJournal` acknowledges the exact token. Keep the captured
batch for sequential-update capacity retries. `abortCpuTopologyJournal`
invalidates the entire host stream, requiring a new host lifetime.
If failure is already latched, commit/abort discard the pending token and
return that failure. While a capture is outstanding, force-terminating any
child, even an unrelated one, cancels the token and permanently invalidates
the whole host topology as NotReady.
In journal-enabled hosts, a failed force request latches its result globally,
including InvalidHandle for an unknown child container.
Each scope/system may be captured only once per epoch; duplicate drains are
rejected even after commit. A fixed-length per-host stream table is reserved
using `cpuTopologyMaxStreamsPerEpoch`. Exceeding that distinct-stream budget
returns InsufficientWork before consuming history, without failing other
streams. Retry in a later epoch; meanwhile the journal can still overflow.

The optional C++-only `cpuTopologyRequireCoordinator` mode additionally
reserves `cpuTopologyMaxCoordinators` lifetime slots per host and enforces a
single claimed bearer identity per live scope/system across epochs. An unused
reservation can be abandoned and claimed again with a distinct identity;
short-buffer and other preflight failures do not consume the journal. It
requires the journal and rejects the legacy unowned transaction overloads.
Wrong identities do not affect a valid pending capture; claim during any
capture is Busy. A full table returns retryable InsufficientWork without
changing history; serial exhaustion latches host-wide failure. Retired
scope slots are reclaimed lazily; host generation changes before pool reset
can reuse instance IDs, including if a subsequent reset step fails. A Busy,
unsupported or generation-exhausted reset returns before mutation; callers
must discard their state on every attempt. Once capture starts snapshot/drain,
abandon latches NotReady for the whole host and cancels any outstanding
capture, even after an empty capture or commit. Before capture starts, abandon
only releases the reservation and does not disturb another pending capture.
Unclaimed/released/retired tokens return InvalidHandle unless a host failure
has already been latched. Stop/force clear pending capture identity and prune
retired coordinator identities. An unannounced lost bearer is not
detectable: its owner must abandon before dropping it. The strict registry
is not connected to the C ABI or engine adapters; legacy journal mode still depends on callers to
enforce lifetime uniqueness.
For memory and transaction details see `docs/design/topology-paths.md` and
`LbSpawnableHost.h`. This is not a renderer or authoring feature.

Each consumer must call `validateCpuTopologyJournal` for the capture's epoch
at a serialized owner/job boundary immediately before submission; Busy and
all other non-Ok results prohibit old-geometry submission. Epoch invalidation
is conservative, including operations on sibling scopes. In legacy journal
mode natural retirement may discard unread history; strict coordinator mode
holds natural retirement until committed events are drained.
Stop, force and reset may discard unread history in either mode. Invalidate
geometry rather than trying to drain an already retired scope.
The C ABI uses versioned options and 8-byte-aligned caller-owned output and
scratch, with 40 bytes per lifecycle event and 104 bytes per snapshot node.
Unity uses `ulong[]` scratch, pins buffers only during the call, and exposes
canonical UUID conversion via `NativeSignal.ToCanonicalBytes()`. A matching
new native plugin is required; an older plugin is not silently substituted.
No C ABI or managed sequential builder is provided, so a coordinator must
implement or bridge that update before committing a capture. See
`docs/design/topology-paths.md`, `liberafx/Topology.h` and `LbSpawnableHost.h` for full
transaction, scope, failure and ownership rules. None of these APIs submit rendering.

The standalone journal reserves world-owned bounded storage when enabled; it
commits only after a successful whole-world `advance`, including warmup, and
drains into caller storage. With capture disabled there is no journal
allocation or event copying, but lifecycle sites still perform an enable check.
Within an update phase, death order is unspecified and may differ between
scalar and batch paths; phase/substep order, birth order, and each particle's
birth-before-death relationship are preserved. Update deaths precede births
in the following spawn phase. It does not consume Property/Signal queues.
Overflow or a partially failed simulation operation
must latch an explicit invalid-stream status, prevent further successful
reads, and require a new lifetime/subscription; retrying a snapshot cannot
recover missing transient events. Simulation state itself is not rolled back;
do not treat a snapshot after a failed advance as a valid replacement history.
Overflow returns InsufficientWork and stops future advances until reset; the
same result can originate from simulation failure and does not identify which
occurred. `clear()` changes the latched status to NotReady and also stops
future advances; it can therefore replace the original failure reason.
Host journal validation rejects pending-pump queue backpressure with NotReady;
it must not be interpreted as a current snapshot. Host simulation failure or
overflow invalidates every consumer. Implementation and focused tests have
only been inspected statically, not compiled or executed. Before claiming
engine or authoring support, verify scalar and batched execution,
speculative fallback, same-step birth/death, warmup and multiple substeps,
overflow and partial failures, QueueRejected retries, child retirement,
stop/force, pool reset and isolation from Property/Signal delivery.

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

### Particle Path Position (birth-order Break segments; UNRELEASED)

Status: author node hidden (GraphNodeDefinition.ParticlePathPositionAvailable
= false, generator INTERNAL_KINDS) and absent from public docs until the Break
semantics pass independent review. The Spawn stage is rejected.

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

Contract (`PathIndex`, LbCpuParticlesInternal.h). Source of truth: the
lifecycle journal fed through convertCpuTopologyEvents (group 0, order = spawn
ID) into topology::updateSequential, i.e. Death Policy = Break:
- Birth: an edge tail -> new exists only if the previous Birth (the tail) is
  still alive; a dead tail (tombstone) makes the new particle a segment head.
- Death: removes both incident edges; neighbors are NEVER reconnected.
- Runtime model: noteBirth(slot, id) runs at exactly the three journal Birth
  sites (tick spawn loop, spawnBatches replay and batch success), including a
  particle that dies in its birth step, and stores predecessor[slot] = the
  previous Birth's ID. Equivalence: IDs are never reused within a lifetime and
  the dead never revive, so the Sequential edge pred(X) -> X exists iff
  pred(X) is alive now; then pred(X), being the last Birth before X, is the
  immediately older live particle. Capture sorts active slots by spawn ID and
  starts a segment wherever predecessor[slot] != ID of the previous element.
  Slot reuse is covered because identity is the spawn ID. resetForPoolReuse
  restarts IDs and therefore clears lineage. CpuParticleWorld::clear()
  deactivates without journal deaths (the journal is invalidated); later
  births see a dead predecessor and start new segments.
- Overflow: while a journal is enabled, an overflow/non-finite record fails
  the next advance, so a successful owner and the path never diverge. Without
  a journal the path still applies Break (noteBirth does not depend on it).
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
