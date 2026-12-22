# Portable topology paths

`buildPaths` converts one selected topology relation into open, ordered
snapshot-local node-index paths. Directed acyclic graphs are split at every
branch and merge; every selected edge occurs once, and junction nodes appear
in each incident path. Disconnected components remain separate, isolated
nodes produce no path, and removed edges do not reconnect. Output order is
stable by starting NodeRef and then target NodeRef; input edge order is not
significant. Node order is not a particle identity: indices are only valid for
the exact validated snapshot and its stable NodeRefs.

The caller supplies separate non-overlapping node work, edge work, queue and
output buffers; sizes and failure rules are declared in `LbTopologyPaths.h`.
There are no explicit heap allocations or retained pointers. Sorting selected
edges costs O(E log E), followed by O(V + E) traversal. The entire input view,
including unselected edges, is validated. Input positions and edge weights
are validated, but do not control traversal. Undirected selected
edges, cycles and duplicate selected edges are explicitly diagnosed and
rejected. Other invalid references, non-finite data and insufficient storage
are reported via `Result`. No partial output is valid after failure.

There is no operation budget or cancellation inside `buildPaths` or
`buildRibbon`. Consumers must impose suitable node and edge count limits
before calling them and account for synchronous validation, sorting and
traversal. Rebuilding every frame repeats these costs; avoid unconditional
rebuilds where a safely retained and rebound snapshot is possible. Any
retention must follow the host's scope, lifetime and synchronization rules.

## Ribbon boundary

`buildRibbon` offers a portable, caller-buffer geometry step using
`libera_ribbon_generate` for preflight and emission per path.
Caller-provided width and color
are matched to each snapshot node by stable NodeRef. Finite, float-range
inputs are required. The original `buildRibbon` overload remains a single
strip; the overload with `RibbonMode::Cross` adds a second strip centered on
the same path. At each point its width direction is the cross product of the
same normalized tangent and facing side used by Ribbon. Fixed-up and
camera-facing frames, endpoint/curved tangent smoothing, 180-degree reversal
and parallel-reference fallback are shared with Ribbon. A zero width
collapses both pairs to the center without requiring a direction to be inferred
from the first strip's output. Each node's full width is applied independently
to both strips, so width may vary along one path. Existing overloads do not
apply a width profile or subdivide.

The explicit `RibbonProfileWork` overload prepares each topology path
independently before constructing Single or Cross geometry. It interpolates
per-particle width and color on linear centerline edges, multiplies width by
the nonnegative static FCurve multiplier at normalized per-path arc length,
and optionally adds linear subdivisions. See `ribbon-profile.md`
for curve semantics, bounds, resolution and precision limitations. A
single-key value 1 profile gives subdivision without width modulation.
Junctions restart distance at zero per path, including after merges. UV stretch
and repeat are calculated from each prepared path's float centers, separately
from profile evaluation; they restart at each path. Both Cross strips use the
same prepared widths, colors and UVs.

Subdivision adds samples along straight segments, not a smoothed centerline.
No automatic width-error bound or exact step representation is provided.
The static-profile overload does not use effect time. A separate explicit
wave overload modulates width using normalized path distance and effect time;
see `ribbon-profile.md`.

Each `RibbonPath` is one range for a whole topology path, not one range per
plane. For N points, Single has 2*N vertices and 6*(N-1) indices; Cross has
4*N vertices and 12*(N-1) indices. In Cross the first strip's vertices and
indices precede the second strip's within that path's respective ranges; each
strip uses the same winding and independently copied RGBA and UV values.
Junction points are duplicated for each path and each strip, without joins.
Ranges and counts span both strips, and all indices are global.
When drawing a path's index range against the complete vertex buffer,
use baseVertex zero: indices already include vertexOffset, so do not add
vertexOffset again through baseVertex.
The routine rejects paths longer than 4096 points and adjacent
positions that would collapse at the plane's 1e-6 threshold after float
conversion, instead of silently losing particle attributes or chunking paths.
Stretch UV is normalized independently per path; repeat UV starts at zero
per path. Junctions have separate geometry and no continuous shared UV.
The path builder itself does not apply the plane's cap or collapse.
For the profile overload, `RibbonWork::points` holds the longest original path
and `RibbonProfileWork::preparedPoints` is a separate caller-owned buffer for
the longest subdivided path; both are reused for every path in both passes.
All inputs, scratch, outputs and result/diagnostic references must not overlap.
Curve and sampling inputs are validated even if no selected paths exist.
Preparation validates the bounded key array per path in each pass and samples
the curve per prepared point; consumers must account for that synchronous work.
Prepared output cannot exceed 4096 points per path. Output paths and counts
refer to the subdivided point counts, not original particle counts.
Profile failures set `RibbonDiagnostic::Profile` with the associated
`RibbonProfileDiagnostic`; scratch shortage returns InsufficientWork. On any
failure this overload returns zero counts and leaves output arrays unchanged,
while scratch is unspecified. This two-pass guarantee assumes immutable,
non-overlapping input and scratch, and an unchanged floating-point environment,
for the entire call.

The additional diagnostic overload returns `requiredPreparedPoints` only when
prepared-point scratch is insufficient: it is the requirement for the first
path that did not fit, not the maximum for the snapshot. A retry can reveal
a larger subsequent path or another error. The value is zero for all other
results, including input scratch or output capacity shortages, invalid data,
and paths that exceed the 4096 limit. It does not report geometry capacity.
Existing overloads and their count/diagnostic contracts are unchanged.

For all overloads, both output capacities and the
32-bit aggregate vertex/index limits include both strips. An unsupported mode,
insufficient capacity or overflow fails with zero counts. Legacy overloads
leave work and output unspecified on failure. In particular, the second strip's
positions are checked for float overflow independently.

The routine consumes an explicit, immutable topology snapshot and edges; it
does not create topology or manage particle deaths. Consumers must provide
current per-node styles from the same snapshot and invalidate output when
scope or simulation lifetime changes. A full chain rebuilt purely from live
particle ID order can reconnect across deaths; use a deliberate lifecycle
policy rather than treating that as a break.

Particle ribbons are drawn by the Topology graph's Ribbon renderer
(renderer/Ribbon.h). `buildPaths` and the sequential consumer below are used only
by their native tests today; no engine calls them.

## Incremental sequential topology

`LbTopologySequential.h` supplies an opt-in, renderer-independent event
consumer. `resetSequential` initializes one empty system-lifetime domain.
The host must change domain when IDs can restart and discard old states on
host reset attempt, failure, destruction, or scope retirement. A domain
includes scope, owner, instance, generation and system, with particle zero.
Particle IDs in Spawn events are strictly increasing across all groups for
that domain; they may have gaps, but must never repeat. Each live node has
one group/order key; this is a sequential partition, not multi-membership.

Starting from an empty state, supply all Spawn and Death events in actual
order, including births that die before the next snapshot. A birth appends
to its group's live tail; group order must increase by (order, NodeRef), with
NodeRef breaking equal-order ties. A death drops its incident edges. Once the
tail dies, the next birth starts a disconnected segment, never reconnecting
to an older surviving node. Tail watermarks remain even when a group is
empty, so group storage grows until reset. Group and order cannot change for
a surviving node. A full, NodeRef-sorted final snapshot must match event
identities and keys; its positions are used for rendering. Snapshots alone
cannot detect omitted transient birth/death pairs: the host must provide a
complete stream. This API neither captures that stream nor observes particle
lifetimes, and a host does not record one; using snapshot differences as a substitute is unsafe.

The caller supplies distinct previous, output and final-snapshot memory. On
success the new state references the output arrays and can be shared read-only
by multiple renderers; keep the old arrays unchanged until their readers have
finished. On failure the new state is empty, output arrays are unspecified,
and the previous state remains valid. Passing the same state object for input
and output is rejected without changing it. Capacity is required for peak
intermediate nodes/edges/groups, including transient births; insufficiency
is explicit and never publishes a partial state. Updates do not allocate or
lock. Work is bounded by the caller, with worst-case
O((events + 1) * (nodes + edges + groups)); no operation budget is provided.
History, reconnection, multiple group membership, branching construction,
serialization and automatic CPU/engine integration remain unsupported.
