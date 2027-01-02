# Limits and costs (#128, #94 §6)

Status: implemented 2026-12-11 in Core, the editor, MCP and Godot; Unreal and Unity glue written, not built yet.
User page: `docs/site/limits-and-costs.md`.

## Goals

1. Every limit has one class and one id, cited wherever it is hit (compile errors, editor diagnostics, runtime warnings).
2. Per effect and per system: CPU time, GPU time where measurable, particles, vertices, bytes, and counters of every
   drop, truncation and skip. Nothing is thinned out silently.
3. One C ABI query, additive only; each engine exposes it; the editor shows it; MCP reads it.

## Registry

`Editor/Assets/Limits/Limits.json` is the single source:

- `classes`: `temporary` (lifted later), `guard` (a feature that does not exist yet), `constraint` (memory, API, index
  or capacity). Display names: "temporary limit", "feature not available yet", "real constraint".
- `limits`: id, class, title, value (text), optional `diagnostics` (GPU compiler codes such as `Capacity`,
  `WorkBudget`, `RegisterWords`) and engines.
- `counters`: in native slot order: id, kind (drop, truncation, skip), limit id, source (runtime or engine), title.

`Tools/Write-LimitsHeader.py` writes `Core/include/liberafx/engine/Host/LbLimits.generated.h` (`--check` in CI). The editor
loads the JSON (`Editor/Models/Graph/LimitRegistry.cs`); `LimitRegistry.Cite(id)` appends ` [limit <id>: <class>]` to a
message and `CiteDiagnostic(code)` does it for GPU compiler diagnostics. The converter links the same class and embeds
the JSON. The `--limits` test checks that the native registry (C ABI) matches the JSON.

## Counters

| Slot | Id | Counted by |
| --- | --- | --- |
| 0-2 | cpuSpawns, cpuEvents, cpuSignals | CPU Particle worlds (#109 drops), kept for ended scopes |
| 3 | fieldTruncations | `bindWorldFields` when a Field leaves sources out (Max Sources); for particles and lines the author is told once how many (#559) |
| 4 | particleFieldTruncations | `bindWorldFields` for a Particle Field gather beyond 65536 points |
| 5 | fluidDrops | engine glue: fluids the pool cap refused (`addEngineCount`) |
| 6 | visibilitySkips | engine glue: render data builds skipped as not visible (#135) |
| 7 | qualityStopSpawns | spawns of a Spawnable Group stopped at the quality tier (#254) |
| 8 | signalValueRejects | Signal firings with a value past the limit per frame |
| 9, 10 | groupInstanceRejects, groupMemoryRejects | spawns left out because the group ran as many instances as it may, or its memory was used up (#376); `instanceLimitReport` names the group that left out the most |
| 12 | rendererMissing | engine glue: draws of a project's renderer that nothing registered, once per scope instance (#302) |
| 13 | gpuEventSpawns | engine glue: `SpawnState[5]`, the children of GPU Event Points beyond the reader's capacity in one step (#399), read back without waiting, one read at a time, after a step that took events |

The C struct has 16 counter slots; `counterCount` says how many are used. A new counter is appended to the JSON, the
enum in `LbStatistics.h` (static_assert against the generated count) and the C enum.

## Runtime

- `SpawnableHost::statistics(EffectStatistics&, std::vector<SystemStatistics>*)`: CPU worlds of the root and every live
  template instance, merged per system id; retired scopes keep their drops and truncations. Advance time is measured
  around `advanceImpl` (last, max, total, count). Pool reuse resets everything.
- `reportEngineStatistics(EngineStatistics)`: gauges of the last frame (GPU capacity and bytes, GPU time when valid,
  vertices, drawn instances, and in Unreal render bytes), replaced by each report.
- `addEngineCount(counter, n)`: only engine counters; runtime counters return InvalidArgument.
- `takeStatisticsTurn()`: when an engine collects these two and looks for losses to warn about, asked once a frame. It costs a few
  comparisons, where collecting in Unreal took 1.3 µs for every effect in every frame, and nobody read it. True in the first frame,
  a quarter of a second of the play's unscaled time after the last one (`kLbStatisticsSeconds`), after a Spawnable Group started or
  ended (the quality budget counts `gpuCapacity`), with a message that waits (`nextPointSetMessage`), and when the effect is over.
  The counters go on in between, so nothing is lost. Whoever reads the statistics (`GetStatistics`, `Statistics`, `get_statistics`,
  the preview) makes the engine collect first, so the first read is right. A stop by the game collects and warns once more before the
  host goes. Unreal also collects in every frame while the stat group `LiberaFX` is shown.
- C ABI `liberafx/Statistics.h`: structs start with `structSize` and grow only at the end.

## Names of the groups (#376)

A package has one table of names, so that a message can say "Rocket / Burst" and not an id: header flag `16384`
(`kLbPackageHeaderGroupNames`), per template one length byte and UTF-8, after the value routes and before the asset
identity. A template stores its own name only; the owners come from `parentContainerId`. An Effect node is a template, so
its name is in the chain. At most 255 bytes, cut between two characters; control characters become spaces. Both readers
refuse broken UTF-8, control characters and a table without any name.

`SpawnableHost::groupName(containerId, out)` and `libera_spawnable_host_copy_group_name` build the text when somebody asks.
Without a name they give the id as text. The table is kept once per loaded package, never per host or instance, and no step
reads it.

## What happens at each limit of a host (#376)

An advance can not be repeated half way: a Signal that has run would run again. So no limit may make it fail in the
middle. Either the queue grows, or what is past the limit is left out and counted.

| Limit | Past it |
| --- | --- |
| Running instances of a group; memory for them | the new instance is left out and counted. Its Signal counts as handled, no owner waits for it, its Destroy and On Destroy do not fire |
| Spawns that wait in a group's pool | the queue grows; what then finds no room is counted as above |
| Events of a pool, of the host, of the game I/O (root and instances) | the queue grows. When `eventCapacity` or more wait for the game, the next advance returns `QueueRejected` before it does anything. Once: when the game has read something since, the next one goes on, also when its answers caused as many events again |
| Signals that wait at a Delay; starts that wait for their time | the list grows |
| Different times in one frame at which something is due: ends, Signals behind a Delay, delayed Destroy routes (`advanceFrames`: 1024 up to 63 running instances, then 65536 / instances, never less than 128, because each cut evaluates them all) | what is due later in that frame happens at its end, in the same order (`postponeLateWork`) |
| Waiting work due at one time; what one step starts, ends or tells after another at that time (the Destroy of a group starts the next one, whose Life Time is 0) | 65536 rounds (`kLbMaxScheduledRounds`); past that `InstructionBudgetExceeded`. No graph an author can make gets there: a chain is as long as its groups. These were 128 until #290 |
| Instructions per evaluation | still an error that ends the effect: work that starts itself without end |
| Real lack of memory | still an error |

One frame of 4 s in which 1500 groups end at 1500 different times takes 63 ms (one PC, 2026-12-24; 373 ms with 1024 cuts).
A frame in which nothing is late costs the same as before and allocates nothing for it.

### Start sizes

The lists and queues of a host start with room for 8 (or for the prepared instances, if fewer) and double when they are
full; a slot chunk holds at most 32 instances, so an instance never moves. The start size is what the memory limit of a
group counts, not `eventCapacity`. A step that needs no more room allocates nothing. What has grown stays: a host that
goes back to its engine's pool keeps its room for the next user, because the same effect usually needs it again.

### Many instances

The limit is 4096 instances a group and host (`kLbMaxInstancesPerGroup`), which is also the default: it only stops an
effect that starts groups faster than they end. Nothing in the format or in the code needs that number. Cycles per
instance, measured on one PC (2026-12-22), a group with a Life Time and nothing else:

| Running | A spawn by a game Signal | A step | A step in which all end | Memory |
| --- | --- | --- | --- | --- |
| 256 | 6,000-8,500 | 530-950 | 1,800 | 1.0 KiB |
| 1,000 | 7,300-10,000 | 640-1,140 | 1,900 | 1.0 KiB |
| 4,000 | 11,000-15,000 | 820-1,280 | 1,900-3,000 | 1.0 KiB |

The step that takes a new block of 32 slots or doubles a list costs 0.1 to 0.2 ms at 4,000 instances. What keeps the
cost per instance flat: a list closes a gap from its nearer end (`LbRunningList.h`), an instance counts its children, and
an owner is found by its tag, which only grows. Still over all instances: a Signal of the root or of the game looks once
for instances that are over, and each different time at which a Delay runs out looks for the next one (at most 128 a frame).

What one instance of a group takes in the pool, measured over the 122 groups of the samples and of the compiler's fixtures (2026-12-26,
#384, bytes; `SlotLayout`):

| | Before | Constants once per group, event masks for Signal nodes only | And what hardly any instance has lies apart |
| --- | --- | --- | --- |
| Median of all groups | 1,472 | 1,152 | 1,024 |
| Nine of ten groups at most | 2,688 | 1,792 | 1,664 |
| Largest | 8,832 | 4,800 | 4,672 |
| Median of the samples' groups | 2,432 | 1,664 | 1,536 |

So small groups need about 1 KB, and the groups of the samples about 1.5 KB: those do not reach 1 KB. Half of what is left is the
slot itself (552 bytes), the other half are values, node states and event masks. Values share no memory: two of them in one place would
make the debugger and the "unchanged" tests of #297 read the wrong one. 4 MiB hold 2,730 instances of the samples' median group.

#### Where these bytes are, field by field (#384, 2027-01-02)

Added up from the declarations (x64, MSVC); `GeneratorSlot` in `LbGeneratorPoolInternal.h`, `Instance` in `LbVfxRuntime.h`. The slot has 568 bytes
today, 16 more than in the measurement above (two pointers of #581), and takes 576 in both cases, since each part starts on a cache line.

| The slot | Bytes | |
| --- | --- | --- |
| Its place, number, owner, start, Life Time, Seed | 48 | |
| Where its values and constants are | 16 | |
| Its state: nine flags, two results, three times | 48 | with 7 + 6 bytes of padding |
| Lists: Signals that wait at a Delay, the live inputs last applied | 48 | two vectors, empty in most instances |
| Its pool, for the Signal observer | 8 | the same in the whole group |
| The `Instance`, and whether there is one | 400 | next table |

| The `Instance` | Bytes | |
| --- | --- | --- |
| Program, values, constants, notes, extras | 40 | program and notes are the same in the whole group |
| Times of this update (age, effect, frame; the same in real time; offset) | 56 | |
| The same times for the next update | 40 | so that an update that is refused changes nothing |
| Current Phase, two times | 16 | |
| Quality and Finish State | 40 | a copy of what the host has, written for each instance and step |
| Point Set counts and library | 32 | pointers and sizes; only graphs that read a Point Set |
| Signals that wait at a Delay | 32 | pointer, room, count, and the vector of the slot above |
| The Signal queue: first, count | 16 | |
| Serial numbers: generation, states, evaluations, updates | 40 | |
| Flags, results, failed node, Seeds | 32 | with 4 bytes of padding |
| Counters of the pool for forces and Delays | 16 | the same in the whole group |
| Signal observer, note of a Select | 24 | the observer is the same in the whole group |
| The owner's phase | 8 | particle stages only |

| Beside the slot (`Program::load`), in this order | Bytes |
| --- | --- |
| Values | 4 a word |
| State of each node | what its descriptor says |
| Signal queue | 8 a place |
| What a Signal carries, in groups with a Signal Capture only | **1,032 a place of the queue** |
| Branch clocks | 24 a branch |
| Event masks | 8 a Signal node |
| Changed since the last update | 1 a node |
| Constants of its own, in groups that do not share them | 8 a component |

**What could leave.** Bytes come back in steps of 64 only, so one field alone gives nothing.

| | Saves | What it costs |
| --- | --- | --- |
| What Signals carry, and the queue: one for each thread, as the working columns are | 1,040 a place of the queue in groups with a Signal Capture, 8 in the others | by the code the queue is empty between two steps, except after an error or while a debugger has paused the instance: that one needs its own |
| What is the same in the group behind one pointer (notes, observer, pool, counters) | 40 | one more read for each Signal |
| Quality and Finish State: a pointer to the host's | 32 | nothing in a step; the host must keep the snapshot until the next one |
| The list at a Delay once, not as vector and as pointer, room and count | 24 | one more read for each Delay |
| Point Set counts and library behind one pointer | 24 | one more read for each Point Set node |
| Counts of 8 bytes that fit in 4 | about 20 | nothing |
| The times for the next update | 40 | a refused update would have to put the old ones back |

All but the first and the last together bring the slot from 576 to 448 bytes, and the samples' median group from 1,536 to 1,408. That does not
reach 1 KB either: the other half are values and states, and those stay. Nothing of it is built: none of it is known to cost no time before it is
measured. Recommended: the first row, because it is the only large one, and the rest only when somebody changes these structs anyway.

**Not in the group's memory limit:** its CPU particles (next section). Their size follows the particles that live, so an
effect would lose instances in the middle of playing, depending on how many particles there are; a slot has the same size
from the start. Only the number of instances bounds them, and the statistics show their bytes.

**GPU particles** do not depend on the limit either. Every engine keeps one pool for each GPU Particle program, which
starts small and doubles: more and more chunks of at most 256 MiB each.
A system that finds no place in it gets buffers of its own, so only the graphics memory bounds them.

### CPU particles of an instance (#384)

Each running instance of a group has its own CPU particle world. This is what the world of one system with 256 places
holds, by part, before #384 and now (bytes, 10 particles; in brackets 100 particles where it differs):

| Part | Before | Now | Why |
| --- | --- | --- | --- |
| Working columns of the batch plans, 32 lanes wide | 13,176 | 0 | one set for each thread, see below |
| Particle columns, 77 bytes a particle | 4,928 (9,856) | 1,232 (9,856) | start with 8 places and double up to 64, then half again |
| Structs: the world and its system | 6,240 | 1,136 | what only some systems need is made for them |
| Tables: programs, node bindings, callbacks | 2,136 | 0 | the same in every instance: once for the group |
| The two stage VMs | 1,504 | 0 | one pair for each thread |
| Batch plans: steps, inputs, start values | 1,056 | 0 | the same in every instance: once for the group |
| Lists: active places, deaths, the chunk being formed | 1,208 (1,720) | 64 (512) | deaths and the chunk belong to the thread |
| All | 30,248 (35,688) | 2,432 (11,504) | |

What a system is, its programs, node bindings, callbacks and batch plans, is in one `SystemProgram`, read once for all effects of a
package (`CpuParticleProgram`, which `EffectPlan::particles` keeps; three engines, one code). Nothing of it changes after it was read and
nothing in it knows a host, so effects run it on several threads at a time. The instances of a group share one `SystemTables` for each
system (both in `LbCpuParticleTables.h`), made with the group: what the threads need while they run the program. An instance keeps its particles, the values of its connected inputs, its clock and
its emission state, and only when the system uses them: the Constraint Solver, the Fields' view, the Draw Matrix, the
emitter's motion and the event queues. So a new member of `System` costs every instance; one that is the same in all of
them goes into `SystemProgram`, or into `SystemTables` when a host gives it, and one that few systems need goes behind a pointer.

The working columns, the stage VMs and the lists of a step hold nothing between two steps, so a group has one set for
each thread that advances its instances at the same time (`BatchWorks`, at most 16), and one set of columns for each
width its systems run at. A set is made when a thread first needs it and goes with the group. 200 instances of this
system take 829 KB on one thread and 1,034 KB on 16, with their slots; before #384 they took 6.49 MB. An instance that
is used again keeps its places, so a steady effect allocates nothing.

Where Current Phase chooses the branches of a stage, the tables hold a plan for each phase, and an instance keeps only which
one it runs. Each phase has its own working columns. A thread makes those of every phase together, so a change of phase
allocates nothing.

The world of one instance in the groups of the samples, 10 particles a system, and what the group has once:

| Group | Systems | Before | Now | Group, once |
| --- | --- | --- | --- | --- |
| AfterimageGate, the larger group | 18 | 215,540 | 19,776 | 159,642 |
| AfterimageGate, the smaller group | 12 | 143,936 | 13,272 | 106,428 |
| Fireworks, two systems | 2 | 154,716 | 3,888 | 128,972 |
| Fireworks, a rocket | 1 | 73,093 | 1,592 | 58,489 |
| ElementHits, each of the three | 1 | 42,823 | 2,464 | 24,267 |
| FieldParentExplosion | 1 | 37,298 | 3,960 | 20,538 |
| FeatureDrawOrder | 1 | 34,254 | 2,432 | 19,530 |

The systems of an effect's root have no group and own their tables. None of the bundled effects needs more memory than
before: the median root goes from 59,958 to 46,841 bytes.

### Lists that stay from frame to frame (#388)

What an effect fills anew in every frame keeps its memory, so an effect that stays as large as it is takes none:

| What | Where it stays |
| --- | --- |
| Bindings of the World Fields: points, cells, lines, attractors, steps | the Field frame of the world, one place for each consumer (`world_field::Frame`) |
| Point Sets of particles, events, topologies and GPU read-backs, and the points of a Constraint | two sets for each source, filled in turn (`SparePointSets`): readers keep the last one while the next is written |
| Particles, custom values and material values that a CPU sprite or model draw gives to the GPU, in Unreal | the draw: two or three frames that take turns (`TLiberaKeptData`); one that the render thread still reads is never written |
| Strips, neighbours and paths of the topology rules, the Custom rule too | the topology (`ribbon_topology::Scratch`) |
| Pending writes of GPU sprites and models to the engine's scene, in Unreal | one pool for the process, as many as are pending at once (`FLiberaGpuInstanceWorkPool`) |

They have no limit of their own; the limits of particles and points hold. They give memory back: a list of more than 4 KB that was
at most a quarter full in 120 frames in a row lets its memory go and takes what it needs again (`KeptLists`, `kLbSpareFrames`). An
effect that grows large again within two seconds therefore takes nothing. A consumer of Fields that nobody asked for in 120 frames
is forgotten.

A set that a reader still holds is never written: `SparePointSets` takes another one. So a reader on another thread, or one that
keeps a set for some frames, sees what it was given.

These still take memory in a frame: a set that is sorted or weighted or has Point Attributes, the columns of Broken Links, and a
Trail when a particle is born.

The test is `liberafx_spawnable_host_pool_tests --steady <package>`: 240 frames after the first 600 may not allocate.

### What waits for a drawn frame, in Unreal (#553)

Unreal keeps a write of GPU instances in the scene until a view draws that scene, with all that the write holds: for a CPU sprite, the
packed particles of the frame. A minimized window or a loading screen that switches world rendering off draws none. Measured with 8
snow globes in a world that no view draws:

| | Memory |
| --- | --- |
| They play on for 600 frames | 4.6 MB more in the first 10 frames, then nothing: a newer write of a primitive takes the place of the one before |
| They end and start again | 4.6 MB more each time, without the rule below: the scene kept the last write of a removed primitive too |
| The world is drawn again | all of it is free within 10 frames |

The rule: a primitive takes its last write back when it is removed (`FLiberaNativeInstancedMeshPrimitive::Remove` puts an empty write
in its place). A world that is drawn in every frame did not grow. The question to the engine is `removed_writes`.

The scene also deletes the proxy of a removed primitive only then. The proxy of a GPU ribbon or a metaball owns its surface on the graphics
card: 24 MB for each fireworks effect that ended (22.5 MB of vertices, 1.5 MB of indices). It lets the surface go as soon as the
scene hears of the removal (`DestroyRenderThreadResources`), and a write that comes later does nothing. Decal proxies are deleted at once.
The proxy of a CPU model keeps the transforms and values of its instances in main memory until the next drawn frame.

### What stays while an effect is loaded (#647)

The plays of an effect share what has to be built for it. An explosion that comes, goes and comes again a second later must not
build it again, so it belongs to the loaded effect asset (`ULiberaSpawnableAsset`, `LiberaFxEffectAsset`, the package resource in
Godot) by a plain reference, and not to the plays. The rule is the same in the three engines:

| Kept | Never kept |
| --- | --- |
| a Procedural Model, a Procedural Texture, the program of a Procedural Material: constant ones, which all plays share | one that changes with time or with a value: it is its play's own |
| the model and the texture of a Vertex Animation | a texture of the project that shows a picture of the effect, and a material that reads one: it may be of somebody else |
| in Unreal, a material with the values of a renderer | the material of a component that has its own assets: they may be of a level |
| what is read about the draws (next section), and in Unity the quad of the sprites | the draws of a play that has its own assets or a transferred package |

The pools of prepared playbacks (`host::PreparedPools`) belong to the asset in the same way, beside its `EffectPlan` (#135): no count and no time
limit, only `preparedPoolMemoryMiB`. They outlive a level, and go when Play ends in the editor (Unreal: `EndPlayMapDelegate`, Unity: `Application.quitting`; in Godot the game is a
process of its own). The worlds of a process share them: statistics count all, and a trim frees idle hosts only. The questions are `prepared_pool` and, for a level that goes, `Libera.Runtime.AssetKeepsWhatIsShared`.

**What is loaded and never played** has its plan too, since an effect is read when it is loaded (#589). Not measured yet: the memory of a
game with 500 effects loaded and 20 of them played. If it is much, the plan of an effect that has not played for long may go, and come back
by the same path, a read on a thread (`EffectPlans::readAtLoad`).

It goes with the asset, and when the asset gets another package. Unity does not tell an asset that it is imported again, deleted or
unloaded with its bundle (`AssetBundle.Unload(true)`), so the plugin looks itself: at one asset in a frame, and at all when an effect is read.
(In Unreal the garbage collector takes the models and pictures one collection after the asset: until the asset is destroyed it holds
them.) The asset keeps what was built for the axes and units of its last
play. There is no time limit and no count: an effect has as many of them as its graph has cards. The lists through which effects find
what another one built hold nothing themselves.

**In Unity, an effect's drawers stay with its object (#388).** A component that plays again, and a Spawnable Group whose instances come and go, use the
scopes that ended (`LiberaFxRenderScope.Rest` and `PlayAgain`), so a frame in which an instance begins allocates nothing once as many have
lived at a time. They stay while the object plays the same draws, also while it is off (an object pool of the game), and go with it or with the next effect; in
edit mode none is kept. Only what has nothing of its play left can stay: cards of CPU sprites, and resources that do not change. A scope with GPU particles,
models, ribbons, metaballs, fluids, decals, lights, debug draws, a Render Texture slot, a changing procedural resource, or the copy of a project's material that
instancing needs, is made anew. There is no count: they are as many as were alive at a time.
A draw that several instances share (`draw-batching.md` §5a) is Core's and goes when nothing is drawn at all: a lone effect makes it anew in its next play.

Core's `EffectPlan` is not the owner, though the asset holds that too: the last one to let a plan go can be a worker thread, and the
objects of an engine must go on its game thread. The question to the engines is `asset_keeps` (`Tools/test-features.json`): play, take it
away, play again (nothing is built), another package, an unloaded asset (nothing is left).

### The draws of an effect are read once (#135)

Core reads the render configuration and the GPU block of each scope once for an `EffectPlan` (#394). An engine turns them into its own
draws, with the project's assets in them. That is read once too, and the loaded effect asset holds it beside the plan. The comparison
below is of engine objects, so each engine has its own; the rules are these for all of them:

- **Constant.** Nothing changes it after the reading. What belongs to one play (buffers, nodes, material copies with values) is made from it at each start.
- **Read again** when a start finds another Feature Level, other render target slots, other shaders of the project, or another asset in the
  effect's bindings. A game can change an asset in place, so the shader of a material and the surfaces of a mesh are compared as well. Only
  object identities and counts are compared, not contents.
- **A play reads its own**, and leaves what is held alone, when its component or node has assets of its own (they may be of a level) or when it plays a
  transferred package.
- **It goes** with the asset, with its package, and when Play ends in the editor. An effect that plays keeps what it started with.
- **The editor** changes assets in place: there the draws are read at each start, or let go at each import.

| Engine | What is held | Its own additions |
| --- | --- | --- |
| Unity | `LiberaFxPreparedDraws` of `LiberaFxEffectAsset`, compared by `LiberaFxDrawInputs` | read again for other axes or units; any import lets all of it go; a package with bound Point Set libraries has other bytes at each start and reads its own |
| Godot | `PreparedDraws` of `LiberaFxHeldPlan` (the package resource), compared by `DrawInputs` | read again for another View Place, as the Render View is in the draws; the models and materials of GPU particles are looked up at each start, because their prepared copies follow the state of the project's material |
| Unreal | nothing yet: `FLiberaSpawnableRenderState::Prepare` makes its `FDefinition`s at each start | |

It belongs to the question `asset_keeps` (Godot: `draws_kept_smoke`).

## GPU

The GpuParticle kernel binds 4 UAVs (Particles, Registers, Events, SpawnState) and 5 SRVs (Instructions, WorldFieldData,
FieldMappings, Instances as read-only `buffer`s, plus SceneDepth). That is 5 of Unreal's 64 SRVs and 4 of
Unity D3D11's 8 UAVs, so there is room for a counter buffer later; the live GPU count is not read back yet (guard
`gpu-particle-counts`) and GPU capacity is the authored capacity. Scene Depth is the only texture of a GPU Particle (#535: three
slots for other textures went, because nothing could fill them). Fields, fluids and Flow Maps are read from WorldFieldData.
FieldMappings holds the 4 rows of Scene Depth, then those of the Owner Discontinuity, the Emitter Delta and the births (28 rows, 448 bytes). Fluid 3D draws from half4 3D textures copied from the simulation
(docs/design/fluid-3d.md section 5.1). GPU time per effect is not measured (guard
`gpu-time-per-effect`); Unreal adds engine-wide `stat gpu` scopes (LiberaFX GPU Simulate, Render Graph, Fluid 3D).

A Procedural Material reads at most 12 different textures (`material-textures`, #356). The same picture on two pins counts once, and a
pin whose picture the result does not show counts nothing: the converter numbers what is left from 0, so an engine never sees a gap.
The 12 is calculated for a device with 16 texture units, not measured on one: Godot's Compatibility renderer needs up to 4 for itself,
and there each texture takes a unit. On the desktop the engines take more (one shared sampler, Radeon RX 6700 XT: Unreal 32, Unity 64, Godot
Forward+ and Mobile 64, Compatibility 29 to 31 with 32 units). All engines have the same number, so that a graph that works in one works in
all. The way to 16 later: a second shader version for devices with 32 units, or pictures packed into one texture. The unused
slots hold one small white texture and are never read. The number stands in `Limits.json` (`count`); C, C#, the shaders and the documents
get it from `Tools/Write-LimitsHeader.py`.

No renderer allows fewer: `TexturesBall12`, a ball that is green only while its material reads the right picture from each of 12 textures, is drawn in every
renderer that the engine tests run. That includes Unreal's mobile renderer, in the editor's preview and in a game on a device limited to ES3_1, and Godot's Compatibility.
In those two the textures are files, as for every effect there. A phone was not tried.

A material pays for the textures that it reads, not for the limit. Milliseconds of GPU time for one layer that covers 1920 x 1080 pixels, before (4
textures) and with 12; the middle one of three rounds on a quiet machine (2026-12-26, Radeon RX 6700 XT, 24 layers divided by 24):

| The material reads | Unreal 5.9, 4 → 12 | Unity 6.3 D3D12, 4 → 12 | Godot 4.8 Forward+, 4 → 12 |
| --- | --- | --- | --- |
| no texture | 0.336 → 0.339 | 0.294 → 0.295 | 0.308 → 0.308 |
| 1 texture | 0.386 → 0.386 | 0.331 → 0.334 | 0.364 → 0.364 |
| 4 textures | 0.911 → 0.911 | 0.838 → 0.844 | 0.885 → 0.888 |

The rounds of one row differ by up to 0.003 ms. A material that reads more than 4 textures was not timed. In Unreal the compiler (Shader Model 5) needs 2 to 6 % more
time for a material shader, and the shader has about 100 instructions more.

### Descriptors in Godot with Direct3D 12 (#617)

Godot 4.8 has one descriptor heap for everything that a shader reads: 65,536 places, the project setting
`rendering/rendering_device/d3d12/max_resource_descriptors` (512 to 1,000,000, read at the start). A uniform set takes one place for each buffer,
texture and image until it is freed, and a push constant takes none. Vulkan and Metal have no such number. A set that finds no room is not
made, and what needs it is not drawn.

Read from the source of Godot 4.8 and counted in ours, not measured. A CPU sprite that draws itself:

| Uniform set | Places | When |
| --- | --- | --- |
| Render Graph | 5 | with its first frame |
| instances | 8 | with its first frame |
| channels | 4 | only when a material of its own reads them (models and shared materials do not, since #617) |
| reach, for the bounds | 3 | unless the bounds are Fixed |
| Godot's set of the material | 19 for a Procedural Material: its values, 12 pictures, 6 tables | only when the draw draws itself (since #617) |
| Godot's set of the MultiMesh | 1 | when it is first visible |

That is 40, so about 1,600 such effects at most, and fewer while sets of the last frames wait to be freed. None of them is made for each
frame, and none for each view, except for a draw that is split per camera. A batch takes the same once for all of its members (6 in the place
of 5 for the Render Graph, and 2 more for the particle values), and its members take the 1 of their MultiMesh at most.

`raster::uniformSet` is the one place that makes uniform sets. The first one that Godot refuses is told with the project setting. A CPU
sprite or model whose set was refused goes on with the CPU path, which needs only the material's set.

## Engines

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| API | `GetStatistics` (Blueprint, `FLiberaEffectStatistics`) | `Statistics`, `LiberaFxLimits.All()` | `get_statistics()` |
| Tools | `stat LiberaFX`, `stat gpu` scopes | profiler marker `LiberaFX.Advance`, Window > LIBERA FX > Statistics | `liberafx_statistics_overlay.gd` |
| Engine report | GPU slots and bytes, CPU instances, render bytes, visibility skips | visibility skips | GPU slots and bytes, fluid bytes, ribbon vertices, CPU instances, fluid drops, visibility skips |
| Warnings | once per counter, with the limit | same | same |

Gaps: fluid drops are only logged in Unreal and Unity (counted on the render thread or in the pool); Unity's GPU
runtimes are separate components, so their capacity is not reported to the host.

## Editor and MCP

The editor has no renderer: **Preview → Statistics and limits → Measure** compiles the document, plays it on the native
runtime (`EditorNativeHostSession`) for N seconds at 60 fps and shows CPU time, systems and counters
(`Editor/Services/Preview/EffectStatisticsMeasurement.cs`). The Limits expander lists the registry. MCP: `libera_limits`,
`libera_statistics(seconds)`.

#271 CPU cost on this machine (`Editor/Services/Preview/EffectCpuCostMeasurement.cs`): after the statistics run, the editor plays
the package twice more inside a native effect world, on one thread and on min(8, logical cores) lanes (Form B worker
threads the editor starts, docs/design/thread-provider.md), each with a 1 s warm-up that is not counted (an effect that
ends within it is timed over its whole life). It times each frame's `libera_effect_world_advance` (mean, p95, max) and
reads the host's cost timing (`Core/Source/Host/LbCostTiming.h`, C ABI `libera_spawnable_host_set_cost_timing` /
`libera_spawnable_host_cost_timing`). The timing is per host, opt-in and off by default (one thread-local read and a
branch per scope; no clock reads in games). Sections are exclusive (a scope inside another counts in its own only):
Particles (`CpuParticleWorld::advance` minus its Point Set part), Children (`spawnRoute`, `finishRetiredInstance`),
Field/Topology (self World Field capture and settle, the effect world's shared capture and settle and shared Point
Sets as this host's share, every reader's binding, Point Sets, Constrain Points and Point Set topologies). Parts inside
it (#298): World Fields, and inside that the lingering wind and the Simulation Fields' steps. The rest ("Spawn, Signals and the
rest") is the frame's wall time minus the three. Field reads and writes inside particle stages count as Particles.
The shared timeline is held (`EditorPlayback.Hold`) while it runs; one measurement at a time. Numbers are for
before/after comparison on the same quiet machine; rendering, GPU and the engine hand-off are not included.

## Next

- Count fluid drops per effect in Unreal and Unity.
- Report Unity GPU runtime capacity to the host when the component owns its GPU runtimes.
- GPU time per effect when an engine offers per-scope timestamps without kernel changes.
