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
and optionally adds linear subdivisions. See `RIBBON-PROFILE-PREPARATION.txt`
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
see `RIBBON-PROFILE-PREPARATION.txt`.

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

The internal CPU owner and its synchronous queue now pass Single or Cross
geometry as a shared indexed packet, but are not an engine renderer. No engine
integration, GPU
implementation, branch join mesh, closed-loop geometry, distance attributes,
or authoring UI is provided here. No CPU/GPU parity is claimed.
The focused source checks for Cross are present but have not been built or
executed for this change; rendered pixels and authoring workflows are likewise
unverified.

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
lifetimes automatically; using snapshot differences as a substitute is unsafe.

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

`LbCpuTopologyEvents.h` converts a caller-supplied CPU lifecycle journal to
that sequential event representation. It uses group 0, spawn ID order and
the caller's exact topology snapshot identity; the journal itself does not
identify its system or scope. Birth positions are in simulation space. The
converter does not verify journal provenance or completeness and does not
drain the world. The owner must acquire a complete ordered journal at the
proper job boundary, retain drained records until the matching sequential
state and snapshot have committed, and discard them on scope reset/failure.
Failure of conversion leaves the output untouched. This conversion is a C++
bridge only. The lifecycle journal capture/commit C ABI and explicit Unity
managed bindings expose the complete journal and matching nodes, but do not
expose this converter, sequential builder, or any render adapter.

The C++ host has an opt-in `SpawnableHostOptions::cpuTopologyJournal`, with
explicit per-system event capacity, enabled for every simulation world before
its first tick. Prepared worlds retain their journal reservation across reuse.
Each scope/system must have exactly one coordinator, which calls
`captureCpuTopologyJournal` at a serialized owner/job boundary and builds one
immutable topology snapshot for all Draws. Short capture buffers do not drain.
The host permits only one outstanding capture transaction; simulation and
other captures return Busy until the coordinator builds the sequential state
and acknowledges that capture's token with `commitCpuTopologyJournal`.
The coordinator retains the drained batch and matching nodes during capacity
retries. `abortCpuTopologyJournal` marks the entire host NotReady after an
unrecoverable update; a new host lifetime is needed to reconstruct history.
If the host has already latched a failure, commit/abort report that failure
and discard the outstanding token instead of leaving execution Busy.
An outstanding capture may instead be discarded by stop or pool reset, which
invalidates the associated scope/generation. Forced termination of a child
while any capture is outstanding permanently invalidates the entire host
(NotReady), even when the child is unrelated to that capture; the discarded
capture could belong to a different surviving scope.
With journal capture enabled, a failed force request also latches its result
host-wide, including InvalidHandle for an unknown child container.
A fixed-size per-host stream table rejects a second capture of the same
scope/system within an epoch; exceeding its configured capacity returns
InsufficientWork without draining or latching. Retry in a later epoch before
the journal overflows. Draws must share the coordinator's
immutable result rather than drain again.
For C++ only, optional `cpuTopologyRequireCoordinator` adds a lifetime
registry reserved at host creation by `cpuTopologyMaxCoordinators`; it
requires the journal. `claimCpuTopologyCoordinator` creates one bearer token
for a live scope/system, and duplicate claims are rejected across epochs.
An unused reservation can be explicitly abandoned and reclaimed with a new,
distinct token while the journal retains the entire history. Preflight
failures, including short capture buffers and Busy, do not consume history.
Once capture passes preflight and starts snapshot/drain, the reservation is
permanently bound to that scope/system lifetime, even for an empty capture
or after commit. A partial failure latches the host error.
The host cannot authenticate copies of the token: pass it only to trusted
consumers of the same coordinator. In this mode the legacy unowned capture,
commit, abort and validate calls are rejected; use the token overloads.
Wrong-owner attempts do not consume or cancel a valid capture. Claim is Busy
while any capture is outstanding. Zero coordinator capacity is valid but
claims return InsufficientWork without latching. A full table can be retried
after an unused reservation is released or a scope retires; serial
overflow is a host-wide failure. Slots are reclaimed lazily after scope
retirement. Child instance IDs do not repeat within a host generation;
pool reset invalidates that generation before resetting child IDs, even if a
later reset step fails. A Busy, unsupported or generation-exhausted reset
returns before mutation; discard caller state on every reset attempt anyway.
Token generation and serial are checked together. Every pool slot
reserves its own table for its lifetime.
Abandon of a reservation that started capture permanently latches NotReady
host-wide, including when another scope has a pending capture. Abandon of an
unused reservation instead leaves any other pending capture undisturbed.
Unclaimed, already released and retired tokens return InvalidHandle, unless a
latched host failure takes precedence. Stop and force clear pending capture
identity and remove retired coordinators; child force with a pending capture
still invalidates the whole host as described above. A bearer token alone
cannot detect silent caller destruction; callers must abandon explicitly
before dropping a live coordinator. The C++ Ribbon owner now owns a strict
coordinator via host/pool factories and releases it on teardown; its unmanaged
source factory is for test doubles only. See `CPU-RIBBON-OWNER.txt` for
thread, lifetime, reset and packet rules. Reset/stop/retirement still invalidate
old work independently. This C++ registry is opt-in; legacy journal mode
still requires caller-enforced lifetime uniqueness. C ABI, Unity and other
engine adapters are not connected to the strict owner, so enabling it does not
by itself implement Ribbon drawing.
Each Draw validates the captured epoch via
`validateCpuTopologyJournal` immediately before submission; Busy or any other
non-Ok result must not submit old geometry. Epochs invalidate conservatively
on host operations that can advance or retire scopes, even when a sibling is
unaffected. Calls must be serialized; no render thread can safely validate
concurrently with an owner operation.

In legacy journal mode, natural child retirement may discard unread history.
Strict coordinator mode instead holds natural retirement while committed
events remain undrained; see `CPU-RIBBON-OWNER.txt` for capacity and the
unresolved Destroy timing and ordering limitations. Stop, force, or reset may
discard unread journals in either mode. Once retired, the scope is terminal
InvalidHandle and its old geometry must be destroyed (a previously latched
host failure takes precedence).
Failed pool reset invalidates the old host generation before
reset starts; reissued particle IDs cannot revive old identities. Overflow or
failed simulation latches host failure; every consumer's validation fails.
Queue backpressure during a pending pump is NotReady, not a current snapshot.
No history is retained after actual scope retirement. A strict-mode scope
waiting for its journal to drain remains live and consumes bounded capacity.
Per-system capacity applies separately to the root
and to every concurrently allocated child world; memory budgeting must account
for all systems and prepared pool slots as well as the per-host stream table.
The host, C ABI, managed bindings and their focused tests have only been
inspected statically, not compiled or executed. The managed binding requires
a matching plugin with the new entry points; it never falls back to snapshots.
Host tests cover batch and scalar paths and child first-step journal overflow,
but do not inject a separate non-overflow child simulation failure, pool-reset
failure, or a host failure while a capture token is outstanding.

`cpuTopologySnapshot` remains an independent legacy snapshot, not a
journal-consistency or retirement acknowledgement API. A renderer still needs
width/color and material inputs matched by stable NodeRef to the same epoch.
The C ABI and Unity binding preserve the host transaction, epoch and failure
contract; their caller owns separate 8-byte-aligned buffers, and Unity's
`ulong[]` scratch is pinned only during each call. Callers must still build
and share sequential state, validate it at submission and clean it up. Actual
Unity, Unreal and Godot renderer integration remains unimplemented.
The C capture implementation constructs and destroys temporary objects for
the full caller-provided event/node capacities, O(eventCapacity + nodeCapacity).
There is no non-draining host journal count API to pre-size them without
changing the transaction semantics. Unity can construct version-1 options
with `CpuTopologyJournalOptions.Create`.

The current CPU render descriptors have no renderer-kind discriminator:
metadata versions 1–6 describe Sprite rendering, and editor compilation
rejects other CPU renderer nodes. Before adding a new renderer descriptor,
define and validate an explicit versioned discriminator in the compiler and
all three engine parsers, including Unreal's editor resource extraction. Old
adapters must reject a newer descriptor instead of interpreting it as Sprite.
Do not enable a node, metadata, or MCP operation until journal ownership,
scope identity, material/style synchronization, renderer submission, cleanup
and equivalent Unity/Unreal/Godot behavior are implemented and verified.
After topology, the first GPU Particle release still requires a substantial
CPU-aligned UI/UX revision, multiple renderer authoring, progressive
disclosure, and MCP authoring. GPU UI is not considered complete; Field
integration is a later, separate concern.

Existing integration points (source inspection only): Unity creates CPU
render instances per Draw in `LiberaFxRenderScope`, updates them on the
owning scope and disposes them there; `LiberaFxRenderSubmission` registers
camera callbacks and submits meshes. Godot keeps root and child CPU
renderables separately and synchronizes their RenderingServer RIDs and bounds.
Unreal keeps per-instance CPU batches and updates its native primitives;
its Ribbon has a separate native primitive. None currently consumes
this topology. A ribbon adapter needs genuine indexed strip geometry and
correct per-scope resource ownership; Sprite instance batches are not a
substitute. Unreal editor resource extraction and the runtime parser both
accept only CPU render metadata version 1 (`cpuParticleVersion: 1`).

## MCP and authoring completion gate

The incremental API and portable ribbon geometry are internal C++ building
blocks, not MCP tools or usable authoring features. There is no supported
MCP operation to create, edit, compile, preview, or inspect a CPU Ribbon
effect using them. Do not advertise catalog entries, tool descriptions,
skills, or engine support as available solely because these APIs exist.
The existing CPU compiler's unsupported-renderer rejection must remain until
the complete authoring-to-rendering path is implemented.

Before claiming the authoring feature complete, update the relevant MCP
tools, node metadata and AI skills together: discovery must accurately report
the implemented types, inputs, defaults, limits, lifecycle, diagnostics and
engine support. Preserve authenticated access and undoable graph edits.
In an isolated project, verify representative MCP discovery, creation,
connection, editing, compilation, preview delivery and result inspection;
also verify unsupported or invalid requests fail visibly. MCP responses alone
are not evidence of usable UI or rendered pixels. Actual engine execution,
authoring usability and all three adapters require separate verification.
None of these MCP or engine checks has been performed for this API.

## MCP・オーサリングの引継ぎ

増分 API と帯メッシュは内部部品であり、MCP から CPU Ribbon を作成・
編集・コンパイル・プレビューできる機能ではない。完成時には MCP ツール、
ノードの型・入出力・既定値・制約・対応状況、AI スキルを更新し、隔離
プロジェクトで発見から結果確認までの代表操作と失敗時の診断を検証する。
認証と Undo を維持し、MCP 応答を UI 操作性や描画結果の確認と同一視しない。
現時点では MCP 操作および各エンジンでの確認は未実施。
