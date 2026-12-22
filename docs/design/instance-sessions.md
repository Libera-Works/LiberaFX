# Portable instance sessions (#49 / #50)

Authoring goal: a development host selects an actual running effect by opaque ID,
queues an edit while evaluation is in progress, and either installs a supported
replacement at the next owner/job boundary or reports failure without damaging
the current effect. This is native infrastructure, not game live editing (see
live-game-sessions.md for that).

## Public API and existing runtime integration

`include/liberafx/engine/Host/LbInstanceSession.h`, `Core/Source/Host/LbInstanceSession.cpp` expose
`InstanceSession`. It does not allocate queue, slot, instance work, or defaults
memory. The caller supplies **exclusive**, default-constructed `InstanceSlot[]`
and `InstanceRequestStorage[]` for the whole session lifetime. Do not share these
arrays between sessions or inspect/mutate them concurrently.

`LifecycleSessionEffect` actually initializes a native `Instance` and drives the
existing `EffectLifecycle`, with borrowed immutable `Program` and correctly
aligned caller work/defaults. It deliberately accepts only pure numerical
bytecode (built-in opcodes 1-39, no enum, logical or Game I/O metadata); custom
callbacks, logical events and child routing return `UnsupportedBinary`, not
partial/successful playback. Pass packages to `SpawnableSessionEffect` instead.
Neither facade transfers ownership of backing allocations to Core. Writable
buffers must not alias immutable program/bytecode/bindings or other resources.
Resources must not wrap storage in use by another session.

`SpawnableSessionEffect` adopts the existing prepared `SpawnableHost`, not a
second disconnected interpreter. Construct the host on its owner thread and do
not advance it before adoption. Session creation starts it at time zero. It keeps
the existing root/child, Owner Destroy, scheduled routes, deferred signal and
natural draining behavior. Package construction still uses the existing host's
setup allocations; this wrapper does **not** make SpawnableHost a caller-memory
allocator or allow worker-side engine creation.

For adapter-specific IO, drain events/read children/set properties inside
`session.access(id, callback, context)`. The callback receives the actual
`SessionEffect&`; verify it against the caller's known resource, then access that
resource's caller-owned host. Access holds the same owner gate as evaluation and
destruction. No raw resource access outside this boundary while adopted.
The reference and completion `returnedEffect` are **local borrowed memory/release
receipts**, never instance identifiers and never transport fields.

## Identity and thread contract

* The host supplies a nonzero, freshly generated 128-bit `SessionId` nonce unique
  across processes/connections/reconnections. Core has no OS/random API and cannot
  establish global nonce uniqueness itself. A monotonic, non-wrapping local
  incarnation additionally prevents collisions between managers in one module,
  even with the same nonce. Generation/sequence/incarnation exhaustion never
  wraps into a reusable valid identifier.
* `InstanceId` contains nonce, incarnation, slot and generation; `RequestId`
  contains nonce, incarnation and sequence. No pointer is encoded. Validate all
  fields through the session. Reused slots advance generation, retired generations
  fail, and foreign connections/managers fail. These IDs are not authentication
  credentials. The host must authenticate/authorize development updates and must
  not use these records as packed ABI or wire overlays. Serialize named integer
  fields explicitly with a defined endian/schema.
* Multiple workers may call **only** `submit` and `takeCompletion`. Short queue
  metadata sections use a standard C++ mutex. There is no lock-free, wait-free,
  real-time, or fairness guarantee.
* One designated owner (game/main thread for engines) calls `process`, `advance`,
  `read`, `access`, `close`. An atomic owner gate returns `Busy` on overlap or
  reentry. It serializes calls; it does not identify or dispatch to a game thread.
  Evaluation and custom cleanup must finish synchronously before leaving the
  boundary. Independent raw `Instance::updateAsync` jobs on these resources are
  prohibited. The InstanceSession kernel does not allocate or call an SDK
  from worker submission/completion polling.
* No SDK, OS, network, graphics, or editor dependency is introduced into Core.

## Requests, ordering, queue limits, and ownership

1. Prepare a resource with exclusive backing storage, then `submit(Create)`.
   An enqueue rejection retains caller ownership and issues no ticket. On
   acceptance, the resource is exclusively claimed, including across sessions
   that submit the **same resource object**. Distinct resource wrappers must not
   alias the same underlying host. The request reserves its completion cell.
2. `Ok` from submit means **accepted, not created/destroyed/applied**.
   The owner processes in accepted sequence order (mutex acquisition order for
   racing producers). Target validity is checked again at execution. The
   instance becomes usable only after successful Create completion.
3. Every accepted request, including failure, has one completion, taken by ticket
   exactly once. Pending is `NotReady`; unknown/consumed/foreign is `InvalidHandle`.
   Unconsumed completions occupy capacity: no overwrite or dropped result.
4. `Finish` asks the existing lifecycle to drain. Its completion acknowledges
   the request, **not final destruction**. Continue advancing until `finished`.
   Neither natural expiry nor session shutdown calls force-stop automatically.
   The slot/program/buffers remain alive even after natural finish.
5. `Destroy` is an explicit forced stop, ordered with other requests. Only after
   successful stop does Core release its native state and invalidate the slot.
   A failed stop retains the slot/resource and reports the error; drain adapter
   events at an owner boundary and explicitly retry where the host permits it.
6. Only a **consumed** completion with `returnedEffect` returns exclusive access
   to that resource. This applies to failed Create/Replace, successful Destroy,
   or the old side of successful Replace. Core native cleanup has finished
   before publication. Caller buffers/program/host may then be freed. A failed
   Create may have initialized part of a package: dispose that returned host;
   do not assume start side effects were rolled back.
7. `close` disables new work except Destroy. `NotReady` means active slots or
   outstanding requests/completions remain; service these and consume results,
   then close again. `Busy` does not change acceptance. There is no implicit
   shutdown wait or forced cancellation. Quiesce/join producer threads before
   destroying the session. Successful close is required before destruction;
   debug builds assert this requirement.

The work unit remains one effect; there is no per-node allocation or scheduling.
Session capacities are chosen by the caller and never grow.

## Transactional replacement

`PreserveState` always returns `UnsupportedBinary`. No custom state, age,
parameter override, random sequence, children, scheduled event, render object or
game IO migration is guessed.

Explicit `Restart` is implemented only when **both** resources declare safe,
side-effect-free staging. The shipped concrete implementation permits only
pure numerical `LifecycleSessionEffect` graphs. It checks candidate writable ranges
against **all active session resources**, not just the target; overlapping work
or defaults returns `InvalidArgument` before initialization. All backing storage
must also respect the caller's global non-aliasing contract.

The candidate initializes and evaluates at age zero in separate memory before
commit. If this fails, only candidate state is cleaned up; old values, lifetime,
work/defaults and identity are untouched. On success the same instance ID
addresses the new graph, with fresh age/lifetime/defaults; the old native state
is released without a natural Destroy or forced-stop signal. Then its release
receipt is published. There are no public cached node binding tokens in this
session API: reads resolve node UUIDs against the current graph.
The host must restart that effect's elapsed clock at zero after a successful
Restart acknowledgement. Requests ordered after Replace address the new graph;
there is no separate optimistic graph-revision token or automatic game-clock
conversion in this API.
The host must coordinate ticket delivery back to its owner. Do not advance with
the previous elapsed value between applying a Restart and observing its result;
pause the target while that result is outstanding, then reset elapsed only on
success (on failure continue the prior clock). Process returning a count is not
a replacement acknowledgement.

`SpawnableSessionEffect` rejects all replacement, including Restart, before
touching either host. Migrating active children, reserved events and engine
render objects is **unsupported**. Host-provided SessionEffect implementations
must leave `restartable()` false unless start/release have no externally visible
side effects and staging memory is accurately reported. They must report errors
instead of substituting placeholder resources.

## Status (2026-12-22)

Only the C++ kernel above remains (`LbInstanceSession.h`, `LbInstanceSession.cpp`;
Unreal compiles it through `LbUnrealInstanceSession.cpp`). The earlier additive C
session ABI (`libera_session_*` create/submit/process), the allocating host service
(`LbProgramSession`) and the Unity and Unreal session facades were removed. Live Game
uses its own Core session instead (live-game-sessions.md); the only session call left
in the C interface is `libera_session_validate_live_restart` (`liberafx/Live.h`), a
package check. No engine drives `InstanceSession` today. Its tests are
`Core/tests/Host/InstanceSessionTests.cpp` (ctest `liberafx_instance_session_tests`):
work-buffer creation, failed and successful restart, alias rejection, unsupported
preserve-state, natural expiry, stale generations and foreign nonces, duplicate
resource claims, completion backpressure, shutdown refusal, evaluation/destroy
overlap, bounded multi-producer churn and a synthetic `SpawnableHost` adoption.
