# One rule for life, end and signals: the root as a Spawnable inside (#369)

Status, 2026-12-22: **R0, R1 and R2 are built** (`Core/tests/Host/ScopeRecordTests.cpp`, `Core/Source/Host/LbScopeRecord.h`,
`LbSpawnableHostScope.cpp`); R2 executes fewer instructions than the build before R1
(2 effects of 16 frames: nested groups 0.950, Finish 0.994, CPU particles 0.998, Fireworks 0.973). R3 is decided: the package keeps its shape.
Of R4 the one automatic end is built (0.955, 0.998, 1.002, 0.981 of the build before R1), and On Destroy in every scope. §2 and §3 were read at 96509bdef, before R1, and name the fields as they were then; a statement without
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
| Life Time | none: it starts with an infinite one (its own since R4, if the effect has one) | its own, if the group has one |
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
| An Effect node whose source has GPU particles | its Destroy (natural) waits for their longest lifetime. Before, it fired while they still showed |
| An Effect node whose source has GPU work without a known end (a fluid, a system that spawns itself) | it plays until its owner ends, as the effect alone plays until it is stopped. Before, the node ended after its first step and the fluid was gone |
| An Effect node that is idle from its first moment | it lasts one step, as alone |
| Anything that reads an Effect node after it has begun to end | the node's graph runs on until the node is over, as the root's does; its values and the live inputs of its groups no longer freeze. Signals no longer reach it |
| An ordinary Spawnable Group | nothing: it has no *End when idle* |

All of them make "played inside" equal to "played alone", which is what an Effect node promises. They move the moment of a
wired Destroy, so the release notes name them.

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

**R4 also lifts two refusals of Global Game I/O** (#290; decided 2026-12-22): a global Output Signal **with a value** inside
an Effect node (a sound with a strength in an effect that another effect plays is an ordinary wish), and an Effect node with
globals inside a Spawnable Group. Both are gone from the converter; the value itself needs §8.5 in Core.

R1 and R2 are one worker, one after the other: they touch the same functions. If R2 misses the cost limit it is not
landed; R1 stands on its own, and the game API needs only R1.

**R3, decided: the package keeps its shape and its format version.** The loader builds template 0 from today's root fields. Rewriting them
as a template entry would change every sample and every reader in three engines for no new ability. #359 and #360 need the
one rule in Core, not the one layout.

**What R1 did.** `ScopeRecord` holds start, Life Time, owner, ending, end Signal sent, finished, stopped and forced. An
instance's `InstanceInfo` is one; the root's `RootScopeRecord` adds its clock and the times of Finish and the automatic end.

**What R2 did.** `advanceScope` is one frame of any scope: its particles take what arrived, its graph is evaluated, its
particles get the Signals and advance. A `ScopeRef` says where the graph and the particles are kept (the host, or a
template's pool). `endScopeIfDone` is the one automatic end; until R4 two values on the record kept the differences of §3. `EffectLifecycle` and `GeneratorPool` evaluate through `LbGraphStep.h`. `EffectLifecycle` itself
stays: it is public and in the C ABI, and it holds the root's queue. Still two on purpose: an instance's particles advance
with those of its template (#264), the pump runs after each instance, and the graph of an instance that is over is frozen
while the root's goes on. A root alone takes one direct call.

**What R4 did for the automatic end.**

- *When it is asked.* At the end of a step, for the instances with *End when idle*, the innermost first, then for the root;
  again while something ended, because an owner may be idle now. A package without such a template skips the search.
- *What keeps a scope.* `childrenKeep`: an instance inside it, at any depth, that emits without an end or whose Destroy or
  output Signal is wired, and a delayed route inside it. All other instances hear Owner Destroy when it begins to end.
- *Between the beginning and the end.* The record is `ending` and no longer hears Signals (`GeneratorPool::closeSignals`).
  Its graph runs on. It is over when its particles, its waiting Signals and its groups are gone and the longest lifetime of its GPU
  particles has passed since it emitted last. Then Destroy (natural) fires (`finishRetiredInstance`).
- *The package.* Header flag 2048: per template one byte that says what follows; bit 1 is the GPU lifetime, the same four
  values as the root's. Only templates of Effect nodes with *End when idle* have it, so other packages keep their bytes.

**On Destroy in every scope (R4).** The template names its node (header flag 2048, bit 2). When `finishRetiredInstance` finds
that nothing of an instance is left, its graph hears On Destroy (`GeneratorPool::runAfterEnd`) before Destroy (natural) of the
group's node, at the present time but with the values of its end, which the Destroy routes read. The instance is then
looked at again: groups that On Destroy started hear Owner Destroy at once, as at the root, and they and Delays are
waited for; while one waits, the graph runs on. Stop, Force, and the time given to Finish drop the instance without it.
Not in a Graph Group: there it could not say which scope it means.

**A Signal for an instance that is over (R4).** While its groups or particles are left, a group in it can still send it a
Signal: from Owner Destroy, On Destroy, a Delay, or as the output of an Effect node. The instance then acts as the root does
while it ends (`runInstanceSignal`): its graph runs on from there, and what the Signal starts is waited for. After its Destroy
nothing hears the Signal, and it is dropped. Neither is an error; before, `advance` failed with NotReady from then on. The same
happened to a Signal of the group's own graph (Delay, Owner Destroy, a group in it) that enters the group's own particles.
Tests: `liberafx_late_signal_tests`, `--inner-on-destroy`, `--inner-particle-signal`.

**Found by R0, fixed after R1.** When the time given to Finish ran out while a group was over but its particles still
lived, the host failed with `Busy` for good: `GeneratorPool::reset` refuses while an instance is expiring. The end now takes
`GeneratorPool::dropAll` (as does Stop, which answered `Busy` and played on), and such a group leaves as a Stop like any other that the time cuts off (`game-api.md` §6.2).

**A Signal inside an instance (R4).** `deliverSignal` and `enterSignal` (`LbSpawnableHostSignals.cpp`) name the instance as the
running scope while its graph runs a Signal of the owner: its spawns, its Signals to inner groups and to its particles are
its own. A group with neither inside keeps the direct way into the pool. Tests: `liberafx_inner_signal_tests`,
`--inner-particle-signal`.

**The value of that Signal (R4).** Before the Signal enters the running instances of its owner, the live inputs that read a
Signal's value are read again and given to them, as `NamedIo::writeSignalValue` does at the root: input, evaluated value and
what the instance works out from it. `findSignalValueInputs` finds these inputs once, when the host is made; a template
without any pays nothing, and the package has no field for it. What the owner's graph works out from the value counts too.
**Limit:** an input that a node with a state reads (one that only computes at an evaluation) has the value from the next
step on, as before.

**A value that goes up (R4).** Header flag 8192 and `SpawnablePackageValueRoute`: a node of a group, a node of its parent
scope that nothing there computes, and maybe a Signal. Several levels are several routes. (`LbSpawnableHostValueRoutes.cpp`)
- **With a Signal** the pool reads the value when the instance fires and keeps it with the queued Signal, so two instances
  that fire in one step each send their own. Just before the Signal runs in the parent, the value is written there. At the
  root it also travels with the Signal: an Output Signal whose value node has a wire of its own sends the instance's value
  for this Signal and its own value for the root's Signals.
- **Without a Signal** the parent has, after each step, the value of the youngest running instance of all groups that write
  the node. An instance runs until it is destroyed, so also while only its particles live. With none running the last value
  stays, and the game gets no event.
- A package without value routes has no field, no memory (one empty pointer per host and per pool) and no work for it.

Tests: `liberafx_inner_signal_tests`, `liberafx_spawnable_package_version_tests`, `--inner-game-io-played`.

**Waiting for a Signal (R4).** *End automatically when idle* alone decides, alone and in an Effect node; an Input Signal
never changes what idle means. On: the scope ends as soon as nothing is left to do. Off: it waits for Signals until its Life
Time, Finish, Stop or its owner's end. An effect with only Signals and values follows the same rule and lasts one step with
the switch on (before, it stayed for good when played alone). GPU work without a known end keeps an effect, and so does an
effect that only draws (Direct Draw, Post Process Screen).
**Known and left as it is:** a running group without a Life Time that starts nothing more does not hold the end back. The
effect begins to end, refuses Signals and then waits for that group for good. The Problems list names this, an Input Signal
that can come too late, and an effect with only values (`IdleEndHints`). Tests: `--wait-for-signal`, `liberafx_finish_tests`.

**The effect's own Life Time (R4).** One Life Time node may stand directly at the effect root.
- **Meaning.** Its seconds are read once, when the effect starts. When they are over the effect ends as if the game had called
  Finish without a time, whichever way *End automatically when idle* stands. Before that it does not end by itself, also when
  nothing is left to do, as a Spawnable Group with a Life Time does not. Finish, Stop and Force work as before.
- **One difference to Finish:** children of GPU events are still born, as in every end that the game did not ask for (§4.2).
  GPU particles without a known longest life are not waited for.
- **Without the node** nothing changes, neither results nor packages.
- **How.** `ScopeRecord::life` has been there since R1; for the root it is now set. A step is cut where the Life Time is over,
  as for an instance. `endScopeIfDone` begins the end there, by the same code as the automatic end (`endScope`).
- **In an Effect node** the instance has the Life Time of its effect, and the host ends it by the same function, not the pool as
  for an ordinary group: its graph runs on until it is over and its GPU particles are waited for, as alone. The converter
  marks such a template with *End when idle*, also when the switch of the effect is off; with a Life Time that mark only says
  "ends by the rules of an effect".
- **Package.** Header flag 4096 and the node's id, after the templates' life and before the value routes.
- **Cost.** An effect without the node pays one comparison per step.
- **Rules against it.** None is broken: the root still has no pool and no Destroy output. `spawnable-group.md` said "the effect
  root has no Life Time", because the root had no record to keep it in; that is changed there.

Tests: `liberafx_finish_tests`, `liberafx_spawnable_package_version_tests`, `--wait-for-signal`, `--effect-node-ends`.

## 7. Tests

R0's records against R1 and R2, byte for byte. The existing `liberafx_finish_tests`, `NestedSpawnableTests`,
`ScopedTerminationTests`, `EffectLifecycleTests`, `InstanceGameIoTests`, `FixedStepTests`, and the finish and effect-node
tests of the three engines. For the automatic end of R4:
`--effect-node-ends` plays every bundled effect alone and through an Effect node with the same seed; both end at the same step.

## 8. Game I/O and Current Camera inside groups (R4, second half)

Status: decided on 2026-12-22, 8.1 by the user, the rest by the coordinator. The converter
and editor side is built (`Editor/Models/Graph/InnerGameIoLowering.cs`), Core's part (8.5) is not.

The converter lifts such a card to the root of its file and routes it in, as `OwnerMatrixLowering` does. Inputs go in
as live Spawn Inputs and Signal Spawn Inputs, a plain Output Signal comes out as a Signal Group Output. An effect
without such cards is not touched, so its package stays the same byte for byte.

### 8.1 Output Property written by several instances

- **Decided (2026-12-22):** the game reads one value per name: that of the **youngest running instance** (the latest spawned;
  of two spawned in one step, the higher instance id). When it ends, the next youngest gives the value.
  An instance counts as running until it is destroyed.
- **When none runs:** the last value stays and no event is sent. Before the first instance the value is the type's
  zero (identity for a Matrix). A game that must know whether one runs uses its own Output Property or Signal.
- **Why:** the order does not depend on slot order, and one instance, the common case, behaves like the root.
  A game that wants every instance's value uses Instance Output Property, which exists.
- **Needs Core:** the parent cannot read a running child today. Group Outputs are read only at Destroy.

### 8.2 The value of a Signal, both ways

- **Into a running instance, recommended:** the value arrives in the same call, as at the root and as with
  Instance Input Signal.
- **Needs Core:** an instance takes its live inputs once per step (`enterInstance`), and `dispatchTemplateSignal`
  delivers without refreshing them, so a value routed as a live input is that of an earlier step (tried: 7 and 8 arrive as 0
  and 0; `--inner-game-io-signal-values` is the test). An instance
  *spawned* by the Signal reads the right value already (`applyCaptures` at the spawn).
- **Out of an instance, recommended:** each firing gives one event with the value of the instance that fired. This is
  what a sound with a strength inside an Effect node needs. It needs Core for the same reason as 8.1.

- **A Matrix keeps all four rows** in a group, as at the root. A Spawn Input (Matrix) placed by hand, and so the Matrix
  pin of an Effect node, is a 3x4 whose last row is 0 0 0 1; pins that stand for a card in a group are marked.

### 8.3 Names

- **Recommended:** within one file a name is **one entry for the game**, wherever its cards sit. Cards with the same
  name, kind and value type share it: every reader gets the value, every Input Signal card fires, every Output Signal
  card sends its own event, and Output Properties follow 8.1 over all their instances. A different kind or type under
  the same name is an error that names both cards. Two cards of one name directly at the root stay refused, and so is an output
  with a value that is fed both by a Spawnable Group and by its own graph.
- **Effect nodes:** the entries of the placed effect become pins of its Effect node, also those that sit in its groups.
  So the same effect placed twice has two sets of pins and never collides by name. Only **global** entries are shared
  between placements, which is what G1 does.

### 8.4 Current Camera

- **Recommended:** the same meaning as at the root: the camera named by the card's **View**, **once per step**, not per
  drawn view. The group reads it live. The view a group is drawn in (`renderView`) does not change it.
- **Why:** the simulation runs once per step, whatever number of cameras draws it. What must differ per drawn camera
  belongs in a Render Graph, which has Render View.
- **Several cards:** cards of the same View in different places share one set of inputs. Two in the same graph stay an error.

### 8.5 What Core would have to give

1. **Refresh before delivery:** before a Signal enters the running instances of the owner, the live inputs whose source is a
   Signal's value are read again and given to these instances, so that readers in the dispatch see them (parameter and
   evaluated value, as `NamedIo::writeSignalValue` does). They are marked once when the host is made; no package field, and
   nothing for a template that has none. A value *computed* from the Signal's value in the parent is not refreshed.
2. **Values upwards**, header flag `8192`, after the flags 2048 and 4096 and before the asset identity
   (`SpawnableGroupPackageBinary.ValueRoutes.cs`): count, then per entry the source container, the source value node, the
   target node in the parent, the width (1 to 4; a Matrix is four entries) and an optional source Signal node; inner scopes
   first. With a Signal node: written into the parent just before that Signal is dispatched there, from the instance that
   fired; through several levels the value travels with the Signal. Without: written after the instances' step from the
   youngest running instance of all containers that write this target, before the game's outputs are published.
   - The target is a plain value node without a wire: the one the Game I/O port reads, or the parent's own Group Output. It
     keeps what was written last, which is why the last value stays when no instance runs.
   - The root's graph is evaluated before its instances, so a root node that read such a value would be one step late. No
     node does: only output cards can be wired to it.
3. **A Signal that enters an instance goes on into the groups inside it.** Found by the played tests on 2026-12-22, and
   not new: a Signal the game fires reaches the outer instances, but the groups inside them get nothing, and an instance
   *spawned* that way belongs to the effect instead of the outer instance. Read from the code, not tried:
   `GeneratorPool::dispatchSignalOwned` runs the outer instances while `currentOwnerTag` is still the root's. It needs no
   package field. An Effect node whose own groups listen to a Signal is such a case, so §8.2 needs it.

**Tests:** `Tests/InnerGameIoFixtures.cs` (packages with a script each) and `Tests/InnerGameIoPlayed.cs` (plays eight copies in
an effect world with 1, 2 and 8 lanes). `--inner-game-io-played [A | B | N | <case>]`; the letters are the three parts above.
`--inner-game-io-fixtures <folder>` writes the packages and scripts for native tests; the script's lines are explained at the
top of the fixtures file. `--inner-game-io-played reference` checks the scripts of part 2 on a Core without it.

### 8.6 An output with a value from a group and from the rest of the effect

One name gets its value from Spawnable Groups **or** from the rest of the effect, not both.

- **What the author sees:** each card can be placed and wired. The compile (Live Preview, export, converter) stops with
  *Game I/O 'Heat' gets its value in several places ('…', '…'). Only cards inside Spawnable Groups can share an output with a
  value; choose another name for one of them.* On one card it cannot happen by hand: a second wire into **Value** replaces the
  first. Output Signals **without** a value are not concerned, and global Output Signals with a value are not either (each has
  its own port).
- **The way around it:** another name, or the root's part in a Spawnable Group that On Start spawns.
- **Output Signal with a value: Core could lift it at little cost, recommended after R4.** With part 2 the value travels with
  its Signal. If the output takes the travelling value when there is one, and reads its wire when there is none, both
  sources work, each firing with its own value. The package needs no new field; the converter only drops the refusal. Today's
  plan writes into the target node, which an own wire would overwrite, so this is a small change to part 2, not nothing.
  Two ports of one name are no way out: Core and the converter require unique names.
- **Output Property: stay with the refusal.** It is a question of meaning, not of cost: while an instance runs, two values
  want to be the current one. "The root's value when no instance runs" is a possible rule, but it contradicts "the last value
  stays", which is decided (8.1).
