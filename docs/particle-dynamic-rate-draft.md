# Dynamic particle rate — implementation draft

Status: **not exposed in the editor or MCP and not runtime-verified**. This
document records the work in progress; it is not user-facing documentation.

The planned CPU `rate` and GPU `spawnRate` inputs use an outer Float. An
unconnected emitter retains its existing setting. A connected rate of zero
does not imply completion: the effect or Spawnable remains alive until its
Life Time or an explicit termination request. A child scope only holds its
ancestor while that child is active; a child template alone does not.

Every LFXP package (container version 1) carries the dynamic-emission
keep-alive flags: one for the root and one per template, set for connected
scopes. CPU rate bindings are part of the CPU payload (version 1, rate source
GUID and component per system), and GPU program metadata (version 1) always
carries `hasSpawnRate` and `dynamicSpawnRate`. These changes have not been
compiled or tested against deployed adapters.

Life Time must stop further particle emission. Graceful particle draining and
Delete Immediate are being designed separately; this draft does not define or
replace those behaviors. In particular, completion and input reads for
retiring GPU scopes still require end-to-end verification and implementation.
Existing CPU/GPU Warmup settings and behavior are not redefined here.

Emission end (implemented statically, not built or run): the native host
reports `SpawnableHost::scopeEmissionEnd` (C ABI
`libera_spawnable_host_scope_emission_end`). Root: natural-end request or
expiry, AutoDestroy end, stop or finish. Child: start + Life Time, or the
root stop/finish time; a root natural end alone does not stop children,
matching CPU. Unity, Unreal and Godot GPU adapters limit continuous births to
`min(now, end) - previous` and neither sample nor validate rate/burst inputs
for a step that starts at or after the end; queued bursts are dropped. A
released child (InvalidHandle while its Stop is queued) counts as ended. CPU
systems likewise skip rate reads while not emitting. This also changes
existing non-dynamic GPU packages: a retiring child or ending root no longer
keeps emitting GPU particles until Stop.

Missing for a GPU drain mode: no adapter can tell when GPU particles have all
expired. That needs an alive-count kernel plus generation-guarded async
readback, then a host completion signal before resources retire. Until then
GPU scopes are still released at Stop/Destroy (effectively Delete Immediate)
and no drain/Delete Immediate choice is exposed. Pool-reuse reset of the
emission end is covered only by inspection.

An unspecified GPU setting retains the existing host fallback: Unity binding
default 64, Unreal and Godot default 100. Do not silently normalize these.

Before exposing the pins: complete termination handling and error parity,
cover source identity/components across groups and reroutes, register and run
the regression suite, validate existing project and binary compatibility, and
verify actual playback in Unity, Unreal and Godot with isolated projects.
