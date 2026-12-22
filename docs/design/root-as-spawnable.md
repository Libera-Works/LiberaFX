# One rule for life, end and signals: the root as a Spawnable inside (#369)

Status, 2026-12-22: **R0, R1 and R2 are built** (`Core/tests/Host/ScopeRecordTests.cpp`, `Core/Source/Host/LbScopeRecord.h`,
`LbSpawnableHostScope.cpp`); R2 executes fewer instructions than the build before R1
(2 effects of 16 frames: nested groups 0.950, Finish 0.994, CPU particles 0.998, Fireworks 0.973); R4 is not built. §2 and §3 were read at 96509bdef, before R1, and name the fields as they were then; a statement without
a mark was read in the code, [assumed] was not. The author and the game never see any of this: no graph, file or menu changes.

## 1. Why

An effect's root and a Spawnable instance live by two sets of code. Every rule about ending was written twice, and the
two differ (§3). An Effect node already turns a root into a template (`effect-node.md`), so a root can run as an
instance; what is missing is that Core uses one path for both.

**Target.** At run time the root is instance 0 of template 0. Creating, advancing, ending and cleaning up have one path.
The host keeps the **environment** only: clock and fixed step, owner matrix, origin and coordinate basis, cameras,
quality, the base of the random seed, game tags, and the names of the game's inputs and outputs.

## 2. The places

About 245 lines in 14 files of Core name the root's own state (`rootInstance`, `rootAge`, `rootEnding`, …); they
form about 80 places. **E** = environment, stays in the host. **L** = life, becomes the one rule. **D** = duplication,
goes when the root is a record like the others.

| File (lines that name it) | Places | Kind |
| --- | --- | --- |
| `LbSpawnableHostScheduling.cpp` (37) | `tryBeginAutoEnd`, `finishIfQuiescent`, On Destroy, `rootFinished` | L |
| | `notifyOwnerDestroy`: tag 0 is the root, others are looked up | D |
| | `dispatchScheduled`: the root's Delays first, then each instance's | D, but the order must stay |
| | whole-effect Force and its reset | L |
| `LbSpawnableHostApi.cpp` (36) | `stop`, `notifyEndRequest`, "is it over" checks | L |
| | World Fields: root block, then the same block per instance | D |
| | emission window: root end, instance end, the earlier one | L |
| | `rootValue` / `childValue`, debug hooks, owner draw rows | D |
| `LbSpawnableHostInputs.cpp` (34) | live edits and curve overrides kept once for the root and once per template | D |
| | Signals from the game: checks, then pump, scheduled work, automatic end, Owner Destroy | L |
| | seed, time snapshot | E |
| `LbSpawnableHostAdvance.cpp` (30) | next due time, clock, retry after a full queue | E |
| | the deadline of Finish, the end at an exact time | L |
| `LbSpawnableHostExecution.cpp` (26) | `startRoot`, `evaluateParent`, `evaluateFrame` against `prepareInstance`, `evaluate`, the CPU step | D: this is the second advance path |
| | `endInstanceIfIdle` against `tryBeginAutoEnd` | L: the second automatic end |
| `LbSpawnableHostFinish.cpp` (20) | Finish, its time, the GPU bound, `instanceLeadsOn`, dropping what is left | L |
| `LbSpawnableHostInternal.h` (20) | the fields | D |
| `LbSpawnableHostPool.cpp` (16), `…Initialize.cpp` (11) | storage and reset of one more instance | D |
| `…InstanceLoop.cpp` (4), `…GameTags.cpp` (4), `…FixedStep.cpp` (3), `LbCpuParticleHost.cpp` (3), `LbAssetOverrides.cpp` (1) | guards "the effect is over", interpolation of root values | L / D |

`EffectLifecycle` (544 lines) drives the root and `GeneratorPool` (about 1,700) the instances. They are the two halves
of the duplication; `GeneratorPool` stays.

## 3. Where the two rules differ today

| | Root | Instance |
| --- | --- | --- |
| Life Time | none: it starts with an infinite one | its own, if the group has one |
| Ends when idle | the package's switch | only an Effect node's template (`endWhenIdle`) |
| Idle although children run | **yes**, unless one of them still starts something or emits without end; they hear Owner Destroy | **no**: any running child keeps it |
| Its GPU particles | waited for, up to their longest lifetime | not waited for |
| Delayed work of the graph | Delays and delayed routes keep it | only its own waiting Signals are looked at |
| Beginning of the end | Finish State starts, children hear Owner Destroy, Signals are refused | retires; children hear Owner Destroy |
| The end | On Destroy, once | Destroy (natural) of the group's node, once |
| End within a time | `Finish(seconds)` | none |
| Random seed | the instance seed as given | mixed from container and instance id |
| Order in a step | first; its CPU step runs at once | by depth, then template, then age; the CPU steps of one template run together |

## 4. The one rule

Every scope (the root, an instance) has one record: start, Life Time or none, state, end deadline, owner scope.

1. **Running.** It evaluates and emits, and takes Signals.
2. **It begins to end** at the first of: its Life Time is over; it is asked to (Finish at the root; later perhaps for an
   instance); it has *End when idle* and nothing is left (`game-api.md` §6.6, the root's rule, for every scope).
3. **Ending.** Nothing new is emitted, its children hear Owner Destroy, it refuses Signals. What lives goes on.
4. **It is over** when nothing of it is left, or at the deadline. Then its end Signal fires once: On Destroy for the root,
   Destroy (natural) for a group's node.
5. **Stop** and **Force** skip 3 and 4: no end Signal.

### What changes for existing effects

**Stages R1 and R2 (§6): nothing.** Results are equal to the bit, and the differences of §3 are kept as values on the
record (`waitsForChildren`, `waitsForGpu`), not as branches.

**Stage R4** (the user agreed on 2026-12-22, question D of `game-api.md` §5):

| Who notices | Change |
| --- | --- |
| An Effect node whose source holds Spawnable Groups | it ends as the same effect does alone: groups that start nothing more hear Owner Destroy as soon as the rest is idle. Today the node waits for all of them, so it can end later than alone |
| An Effect node whose source has GPU particles | its Destroy (natural) waits for their longest lifetime. Today it fires while they still show |
| An ordinary Spawnable Group | nothing: it has no *End when idle* |

Both make "played inside" equal to "played alone", which is what an Effect node promises. They move the moment of a wired
Destroy, so the release notes name them.

## 5. What must not move

- **Evaluation order.** The root evaluates before every instance, and its scheduled work runs before theirs. As template
  0 at depth 0 it keeps that place without a branch.
- **Seeds.** Instance 0 of template 0 takes the given seed unmixed. This is the one exception, and it is a value given at
  creation.
- **The owner tag.** 0 means the root everywhere, also in the C ABI (zero container id, instance 0). It stays 0.
- **One-step shifts.** A Signal, a Destroy route and an event child run in the same step as today.
- **Cost of a small effect.** A root alone must not go through the loop over depths and templates. The scope record sits
  in the host, so an effect without groups takes one direct call. The measure is `SmallEffectBenchmarks.cpp` and
  `HostPoolBenchmarks.cpp`, before and after, 1 and 8 lanes: no case more than 2 % slower, memory per host not larger.
- **Names and numbers** in the debugger, statistics, live preview and hot reload: the root keeps its zero container id.

## 6. Stages

| | What | Files | Format / ABI |
| --- | --- | --- | --- |
| **R0** | Lock today's behaviour: a fixture that records values, particles, events and their times for root and groups (delays, Owner Destroy, On Destroy, Finish with and without a time, Force, Signals in the ending step), 1/2/8 lanes, with and without a fixed step | `Core/tests/Host`, `Tests` | – |
| **R1** | One scope record. `rootAge`, `rootEnding`, … become fields of the root's record; the guards ask the record | `Core/Source/Host`, `LbCpuParticleHost.cpp` | – |
| **R2** | One advance path: `startRoot`, `evaluateParent`, `evaluateFrame` go through the instance's path; `EffectLifecycle` loses what `GeneratorPool` has | the same, `Core/Source/Vm` | – |
| **R3** | Decide the package: see below | – | – |
| **R4** | One automatic end (§4) and the visible limits: Game I/O nodes, Current Camera and On Destroy inside groups and Effect nodes, each with its own test | Converter, Editor node rules, Core | package fields may be added |

**R4 must also lift two refusals of Global Game I/O** (#290, `global-game-io.md` §3; decided 2026-12-22):

- a global Output Signal **with a value** inside an Effect node (`EffectNodeAssets.ToTemplate`). A sound with a strength
  inside an effect that another effect plays is an ordinary wish;
- an Effect node with globals inside a Spawnable Group (`GlobalGameIoLowering.Lift`).

`Tests/GlobalGameIoTests.cs` expects the first refusal today; R4 turns that into a test that the value arrives, and adds one
for the second.

R1 and R2 are one worker, one after the other: they touch the same functions. If R2 misses the cost limit it is not
landed; R1 stands on its own, and the game API needs only R1.

**R3, recommended: the package keeps its shape.** The loader can build template 0 from today's root fields. Rewriting them
as a template entry would change every sample and every reader in three engines for no new ability. #359 and #360 need the
one rule in Core, not the one layout.

**What R1 did.** `ScopeRecord` holds start, Life Time, owner, ending, end Signal sent, finished, stopped and forced. An
instance's `InstanceInfo` is one; the root's `RootScopeRecord` adds its clock and the times of Finish and the automatic end.

**What R2 did.** `advanceScope` is one frame of any scope: its particles take what arrived, its graph is evaluated, its
particles get the Signals and advance. A `ScopeRef` says where the graph and the particles are kept (the host, or a
template's pool). `endScopeIfIdle` is the one automatic end; `waitsForChildren` and `waitsForGpu` on the record keep the
differences of §3 until R4. `EffectLifecycle` and `GeneratorPool` evaluate through `LbGraphStep.h`. `EffectLifecycle` itself
stays: it is public and in the C ABI, and it holds the root's queue. Still two on purpose: an instance's particles advance
with those of its template (#264), the pump runs after each instance, and the graph of an instance that is over is frozen
while the root's goes on. A root alone takes one direct call.

**Found by R0, fixed after R1.** When the time given to Finish ran out while a group was over but its particles still
lived, the host failed with `Busy` for good: `GeneratorPool::reset` refuses while an instance is expiring. The end now takes
`GeneratorPool::dropAll` (as does Stop, which answered `Busy` and played on), and such a group leaves as a Stop like any other that the time cuts off (`game-api.md` §6.2).

## 7. Tests

R0's records against R1 and R2, byte for byte. The existing `liberafx_finish_tests`, `NestedSpawnableTests`,
`ScopedTerminationTests`, `EffectLifecycleTests`, `InstanceGameIoTests`, `FixedStepTests`, and the finish and effect-node
tests of the three engines. For R4: every bundled effect played alone and through an Effect node ends at the same step.
