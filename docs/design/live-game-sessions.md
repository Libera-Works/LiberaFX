Live game component sessions (#49/#50, Core since #139)
=====================================================

Terms: Live Preview shows the effect being edited in the engine editor's preview
and changes the running preview instance in place. Live Game sends the effect to
a running development game; this file describes it. Both are "edit, send, look";
only the destination differs.

This is NOT the numerical program session facade or an editor preview.
Core owns the session and the protocol: liberafx/engine/Live/LbLiveGame.h
(host::LiveGameSession, host::LiveGameEndpoint) and its C view
liberafx/Live.h (libera_live_game_*, an engine callback table).
Slots, generations, the bounded request queue, completions, byte budgets, the
restart validator, debug-draw transfer and the spool protocol are Core's. An
engine only implements host::LiveGameEngine (create a playback from bytes, show
it on commit) and host::LiveGamePlayback (natural end, finished, render count,
clear debug draw):
  - Unity LiberaFxLiveGameSession (C ABI) owns real LiberaFxEffect GameObjects.
  - Unreal FLiberaLiveGameSession owns real ULiberaSpawnableComponents on dedicated game
    actors, attached to the supplied game owner when it has a scene root.
  - Godot LiberaLiveGameEndpoint owns LiberaFxEffect nodes under hidden Node3D holders.
Gameplay must opt in and route instances through this service to expose them.
Existing unregistered components and production games are not enumerated or modified.

Development transport and trust boundary
---------------------------------------
LiberaFxLiveGameEndpoint / ULiberaLiveGameEndpointComponent / LiberaLiveGameEndpoint
(Godot) are opt-in, local-only
isolated spool transports, deliberately SEPARATE from the preview TLS protocol.
They do not listen on a network port, scan projects, broadcast discovery, read
credentials, or introduce a password/token. Shipping UE, non-development
Unity players and Godot release builds reject sessions: Unity leaves the assembly LiberaFx.Unity.Live out of such players,
and Godot's library for release exports has the node without anything behind it. Explicitly provision a private same-user session
root in isolated artifacts; NEVER use a project, upload folder, or shared folder.

Core/tools/New-LiveGameSessionRoot.py creates a NEW directory: on Windows
with protected current-user-only inherited ACLs using the existing OS identity,
on Unix with mode 0700; there the integrator must provide private ancestors. The
runtime requires an existing absolute root; ACL provisioning is a deployment
precondition, not an assertion that arbitrary user-supplied folders are safe.
This isolation is NOT a replacement for authenticated TLS for remote clients.
Remote/multi-user transport is unsupported. No new remote endpoint is exposed.

Each connection creates a fresh unity-/unreal-/godot-<nonce> subdirectory and an
endpoint.json descriptor containing process, engine, opaque session identity,
protocol=1 and supportedUpdate=restart-root-render-v1-v2. A local tool explicitly
selects that descriptor. Only fixed request.json/response.json are exchanged.
Commands contain compiled bytes, never a path for the engine to read. Responses
include correlated sequence, failure, selected target, and current live list.
Only one tool/one outstanding spool command is supported; requests must be
published by atomic rename. On Windows another program, such as a virus scanner, can
have a new file open for a moment: the endpoint then takes the command in a later
frame, once it can also delete it, and the clients read the answer again until
their deadline. An answer that cannot replace the old one waits in the endpoint, for
at most 10 seconds and not past the end of the session; until it is out, no new
command is taken. Replayed sequences and other-session IDs fail.
No transport identifier is a pointer. A session identity is NOT a credential.

python Core/tools/Invoke-LiveGameSession.py --endpoint-directory <selected-absolute-directory>
  --operation list
  --operation create --compiled-package <absolute-converter-output.lfxp> --label ...
  --operation replace --target <exact-target-from-list> --compiled-package <...lfxp>
  --operation end --target <...>
  --operation destroy --target <...>

The client always requests explicit restart for replacement, waits at most
15 seconds by default, and reports non-Ok as failure. A timeout does NOT prove
the operation failed; list before retrying create. It never automatically
retries mutations. The helper is optional. The editor has a Live Game Instances panel
(a dockable panel, Window → Live Game Instances; MainViewModel.LiveGame.cs
creates it) with explicit folder selection, development-editing consent,
process/session display, live list and target selection, refresh, explicit
"Apply active graph — Restart", disconnect and cancellation. It is separate from
preview/resource dispatch.
The existing converter command is:
  LiberaFxConverter convert <explicit-source.lfxproj> <isolated-output.lfxp>
    --groups <explicit-library-directory>
Use --embedded-groups only when deliberately freezing the saved group revision.
Portable resource-map exports are a separate contract; not silently loaded here.
All engine assets must already be explicitly bound in the endpoint's bindings.

Editor conversion and UI safety
------------------------------
The UI captures the FULL active document (including nested edits) on Avalonia's
UI thread when Apply is invoked, along with the explicitly selected session/
target and configured group library. It resolves latest groups and uses the
same SpawnableGroupPackage compiler and binary serializer as .lfxp conversion.
It does not save/export source files, modify history or send parameter-only
patches. Unsupported lifecycle/children/GPU/game-I/O/state migrations are
rejected before publication where possible; actual engine preflight can also
reject an update. Both failures are visible without replacing old playback.
Portable resource mapping without an engine binding context remains an explicit
compiler rejection; it is not silently discarded or sent through PreviewHost.

The client touches only fixed protocol files under the explicitly selected
endpoint directory; it rejects links, UNC paths and network drives. It performs
no search of projects or endpoint directories and opens no network transport.
One process-scoped asynchronous command lease uses editor.lock in that private
spool, while command publication uses atomic rename. It verifies descriptor
identity before every command, correlates responses and bounds protocol bytes.
No automatic mutation retries. A finite ten-second operation deadline applies
by default, with explicit cancellation. If cancellation/disconnect/timeout
occurs AFTER publication, the UI says the outcome is UNKNOWN and disables
Apply until an acknowledged list refresh reconciles game state. Cancellation
does not falsely claim rollback of a command the game may already have applied.
Disconnect/closing this window never sends destroy or stops game playback.

Focused actual UI/isolated-loopback check (does not launch either engine): the
.NET suite switch --live-game-editor-ui <artifacts directory> (run-dotnet-suites.py
runs it). This invokes real Avalonia button automation/commands, an injected explicit
folder picker, live list/selection, edits/re-wires an active graph, and verifies
the compiled package reaches ONLY the selected spool target. It checks local
unsupported graph rejection, game-side rejection retaining old bytes, published
cancellation/unknown outcome, required reconciliation, finite timeout,
disconnect without destroy and remote-share rejection before network access.
The loopback game is an explicitly labelled transport contract double, not a
numerical facade or evidence replacing the actual Unity/Unreal component tests.
This workflow does not repurpose the resource UI or Preview dispatch.

Worker and owner contract
-------------------------
Construct on the initialized Unity main thread / Unreal game thread. Give
workers a stable, caller-owned session reference while producers are running.
SubmitCreate/Replace copy caller-stable bytes before returning; SubmitDestroy,
SubmitFinish and TakeCompletion are also worker-safe. Submission Ok is
acceptance ONLY. Owner Process is the sole SDK creation/destruction boundary.
The endpoint pumps Process every game frame; direct users must do likewise.
The session facade itself must outlive/join its producers, as any C++ service.

Per-session enqueue order determines operations on the same instance. Bounded
request capacity includes pending, processing AND unconsumed completions.
Payload byte limits include queued and active package payloads (not all SDK/GPU
allocation). At most 16 MiB/package, <=256 instances, <=1024 request cells;
default is 32 instances, 64 requests, 64 MiB retained package payloads.
Components retain the existing host's per-template/render limits too.
IDs become usable only in a successful Create completion. Replacement keeps the
logical ID. Destroy retires its generation before slot reuse. Generation wrap
exhausts the slot. Fresh session nonces prevent cross-connection/process reuse.
SDK operations are rejected off owner thread and owner reentry returns Busy.
Workers never instantiate/destroy GameObjects, UObjects, meshes or materials.

Finish delegates to the actual component's existing lifecycle (including
children and scheduled operations); normal lifetime is never changed to forced
termination by Close. Destroy is explicit forced owner destruction. Component
evaluation/ticking is engine-owner-thread work; the session does not run a
second numerical/evaluation copy or race a job with SDK destruction.
Close stops new creates/replaces/finish requests but keeps accepting
Destroy, processes already accepted work, and returns NotReady until live
instances AND all completions are drained. It never force-stops on its own.

On owner teardown explicitly call ShutdownAndForceDestroy on the owner thread:
queued operations become consumable NotReady failures, new work is rejected,
and real instances are forcibly released. The endpoint does this on disable /
EndPlay. Hold the session reference long enough to consume receipts, and join
producers before releasing the facade. A component returned by Resolve is an
owner-thread diagnostic borrow, never transport data or independent ownership.

Transactional supported graph updates
-------------------------------------
Creation can use packages already supported by the actual component. Broad
package/state migration is intentionally rejected. Replacement requires BOTH
old and candidate packages to satisfy the shared portable validator:
  - manually ended root-only pure numerical program and root render bindings;
  - no templates/children, lifecycle start/destroy signals, deferred signals,
    signal/destroy routes, game I/O, GPU containers or GPU programs;
  - explicit Restart (time/defaults/lifetime/output state reset), no PreserveState.

This supports adding/removing arithmetic nodes and rewiring renderer inputs,
not merely tweaking a numerical facade. The compiler fixtures add Float + Add
and rewire the SAME existing position/ModelDraw graph from 1 to 3.
Malformed bytecode, unsupported policies/packages and missing assets fail
without changing the old component, elapsed state, renderers or handle.
Candidates use independent host work/defaults and exclusively owned transient
assets. Unity stages under an inactive owner, Unreal on a hidden game actor and
Godot under a hidden holder, so candidate render resources cannot flash during
failed preflight.
Only successful actual component initialization commits; old component/render
owners are then retired and the candidate made visible. No broad state,
children, pending signal, host object or GPU migration is silently attempted.
Restart of components mutated independently outside the session contract is
unsupported: do not independently destroy/reconfigure diagnostic borrows.

Asset overrides (#141: tune while playing)
------------------------------------------
A second operation on the same link. The editor's "Transfer open asset" exports
the WHOLE open asset for the endpoint's engine (Name.<engine>.lfxp) and sends
  {"operation":"asset-override","packageBase64":...,"label":<document name>}
The endpoint replies synchronously (no queued request). Every response carries
"overrides":[{"asset","label","bytes","revision"}], and an accepted transfer
also names "asset". "asset-revoke" (with "asset": the GUID text) and
"asset-revoke-all" remove overrides. The debug lease guards all three, like the
other mutations. The descriptor advertises "assetOverride":"asset-override-v1".

Identity: a project gets an asset id on its first save, or on its first export
before that; Save As gives the copy a new one. Exports write it after the
package (header flag bit 0, 16 big-endian GUID bytes; liberafx::kLbPackageHeaderAssetId).
Packages without the flag are unchanged. Live Game "spawn test instance"
packages carry no identity, so an override never replaces them.

Ownership and lifetime: Core's process-wide host::processAssetOverrides()
(liberafx/engine/Host/LbAssetOverrides.h; C ABI libera_asset_override_*). One entry per
asset; a new transfer of the same asset replaces it. Entries live until the
process exits or a revoke. An editor disconnect or crash and endpoint close or
shutdown keep them. Limits: 64 overrides, 16 MiB per package, 256 MiB in all,
labels cut to 128 bytes.

Checks before accepting (refusals change nothing):
  - the package loads like any .lfxp, and describeRender / readGpuPayload
    accept every scope;
  - it carries an asset identity;
  - its target engine is empty or the endpoint's engine;
  - the engine has every engine asset it references (LiveGameEngine::hasAsset,
    called outside Core's locks). Assets are never transferred.

Running instances are never touched: engines ask for an override only when they
create a host from an asset. Nothing is migrated or restarted.

Engine glue (development builds only; shipping builds skip it):
  1. Before creating a host (and where prewarming or pooling) from an asset's
     bytes: find(bytes, count) (C ABI libera_asset_override_copy_for_package;
     LIBERA_NODE_NOT_FOUND = none). Play the override's bytes when there is one.
  2. hasAsset(kind, identity): resolve it the way the renderer does (C ABI: the
     hasAsset callback appended to LiberaLiveGameEngine; older tables accept
     everything).
  3. Show an "override active" marker while size() != 0; revision() changes
     with every transfer or revoke.
  - Unreal: LiberaPlayedPackage() in ULiberaSpawnableComponent::CreateHost,
    Prewarm and PrewarmFluids; FLiberaLiveGameSession::FImpl::hasAsset
    (bindings, loaded assets' resource overrides, then the path); an on-screen
    line plus a log line on each change (LiberaAssetOverride.cpp).
  - Godot (debug builds: OS.is_debug_build): playedPackage() in
    LiberaFxEffect.play, prewarm and LiberaFxFluidPool.prewarm;
    the endpoint's hasAsset (its resource_bindings, any scene LiberaFxEffect's
    bindings, then a res:// resource of the kind; a played override binds the
    res:// resources it names); a scene-root marker node with an on-screen line
    and a print on each change (src/Live/LiberaFxGodotAssetOverride.cpp).
  - Unity (C ABI): LiberaFxAssetOverride.PlayedPackage() in
    LiberaFxEffect.Play, Prewarm and LiberaFxFluidPool.Prewarm.
    A transferred package may name engine assets the asset's import never
    resolved; Play adds them from the same resolver hasAsset uses. hasAsset
    (appended to the session's engine table) is LiberaFxAssetOverride.GameHasAsset:
    the endpoint's bindings, every loaded effect asset's resolved bindings and
    resource overrides, every loaded binding asset, then (editor only) the
    identity as the importer resolves it. Marker: an on-screen label plus a log
    line per revision, started by the endpoint and kept across scenes.

Verification
------------
  - Core: liberafx_live_game_tests (session rules, spool over a temp folder:
    replay, bad base64, unknown operation, bad target, malformed JSON, debug lease)
    and liberafx_interop_live_game_tests (the C ABI with callbacks as the engine).
  - Asset overrides: liberafx_asset_override_tests (identity, registry checks and
    limits, the spool operations), liberafx_interop_asset_override_tests (C ABI),
    the minimal adapter's AssetOverride log, .NET --live-game-asset-override (the
    window's Transfer/Revoke against Core's endpoint), Unreal
    "Libera.Runtime.LiveGame.AssetOverride", Godot
    Tests/live_game_asset_override_smoke.gd and Unity
    LiberaFxAssetOverrideVerification.RunBatch / RunPlayModeBatch (the real
    spool endpoint; Play Mode also checks the marker).
  - Compiler subset: liberafx_live_package_tests with the compiler fixtures.
  - Unreal: Automation "Libera.Runtime.LiveGame.ComponentSession" (real Game UWorld,
    component and renderer transforms, replacement actor destruction, rollback,
    concurrent worker queues, stale generations, shutdown; no pixel assertion).
  - Unity: LiberaFxLiveGameVerification.RunBatch and RunPlayModeBatch (real Play
    Mode, camera pixels change after a tool-spool update), and
    LiberaFxSourceBatchAcceptanceVerification.RunDebugDrawPayloadBatch.
  - Godot: Tests/live_game_smoke.gd (create, malformed and unsupported
    replacements keep the playback, replays refused, second transfer, destroy).
  - Editor: .NET --live-game-editor-ui drives
    the Live Game window against an isolated loopback spool (no engine).
The skill .agents/skills/liberafx-local-test-suites has the engine commands.

Usability review task after successful engine builds:
  In the dedicated game project, identify one opted-in playing instance, add
  arithmetic to its position graph, apply the new compiled graph, and verify
  that only the selected real instance moves. Try an unsupported lifecycle
  edit and verify visible failure while the old playback continues. Evaluate
  selection/feedback effort before reading implementation details.
