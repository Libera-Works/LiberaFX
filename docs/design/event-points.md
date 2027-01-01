# Event Points: one-frame event points (#152)

Status: CPU implemented (#152); GPU sources implemented (#175, §6). Indirect GPU spawn from GPU events implemented (#212, `gpu-event-spawn.md`). Builds on `point-sets-attributes.md` (Particle Points, the GPU block, Point Set Count) and `gpu-point-set-sources.md` (the point a particle becomes). Velocity and named events: implemented (#347, §8).

When particles die or fire an **Emit Event**, they become a **one-frame Point Set**: **Event Points**. Every existing Point Set reader can use it. Spawn can make K particles per event, Point Set Sample can read each event's values, GPU particles get it in their Point Set block, World Field tags can publish it, and Topology Points can link it. So the feature needs no new reader nodes.

## 1. Decisions (2026-12-13)

| Question | Decision | Why |
|---|---|---|
| Name and node | **Event Points** (`PointSetEvents`, Attribute Graph, next to Particle Points): a CPU particle system of the scope and the **Events** to keep (Deaths, Emit Event, or both). | It is Particle Points restricted to the particles that had an event, so it is the same kind of source. |
| Kinds | **Death**: Life ran out, or the graph set Life to 0 (Kill). A particle spawned with Life 0 also dies at birth. **Emit Event**: a new CPU Spawn/Update node (`CpuParticleEmitEvent`) that records the particle as it is at that moment. | Collision has no CPU node to hook. The CPU equivalent of a hit is a Compare in Update → Emit Event (→ Set Life 0 for a splash that also kills the drop), so the Emit Event kind covers it. The GPU Collide `Hit` follows in §6. |
| Attributes | The same point Particle Points makes of a particle (`gpu_point_set::particleVertex`): Position, Normal = direction of travel, Color, UV0 = (age / life, the particle's random value), UV1 = size. The values are taken **at the moment of the event**: a death keeps the last values. | It is one point layout, so every reader and the GPU block work unchanged. Custom values travel through Color/UV, as with Particle Points. |
| When readers see them | **Readers see the previous frame** (user decision 2026-12-12, same wording as #140). The events of an advance are published after every system of the scope has advanced, so readers see them in the next advance. | It is the same rule as Particle Points. Reading your own events has no cycle and no order rule. |
| Order | Deterministic. Within a system, events are kept **in the order they happen**: slot order in Update (each particle's death or Emit Event as it runs), then the spawns of the step in spawn order. Each set reads one system. | A fixed order with no sort. Index picks are stable for a given input. |
| Cap | At most **4096 events per system per frame** (`event-points-per-frame`, `kLbMaxEventPoints`). Later events of that frame are **dropped and counted** as dropped events (#109 counters, `droppedEvents`). The buffer is reserved at load, so recording never allocates. | Bounded memory (4096 × 72 bytes per system). The existing drop counter appears in the statistics on every engine without changing the ABI. |
| Cost when unused | A system records only the kinds some Event Points set reads (`eventPointKinds`). Without one, the check per death is a single branch. | Zero cost when unused. |

## 2. Readers

| Use | How |
|---|---|
| **K particles per event** | Emission card: **Point Set Count** with Count = **Events so far (Event Points)**, × K, added into the Requested total. The count is cumulative (it only grows, as the Requested total must), so the frame after n events spawns K·n particles. |
| **The same with two cards (#347)** | **Burst per Event** (Emission) and **Event of Particle** (Spawn) become these nodes before anything compiles (`EventBurstLowering`). K stands on the first card only. The quotient is (Spawn Index + 0.5) ÷ K, because a graphics card may divide m·K by K to just below m. Births without room are dropped, and Spawn Index starts at 0 in every step, so the next burst is right again. The CPU's total is a Float: whole up to 16,777,216 births. |
| **The event's values in Spawn** | **Point Set Sample**: Pick Vertex, Index = Floor(**Spawn Index** ÷ K). **Spawn Index** (`CpuParticleSpawnIndex`) is the particle's place among the particles spawned in this step. Read Point Attributes then gives Position, Normal (velocity direction), Color and so on. |
| GPU particles | A CPU Event Points set is packed into the GPU Point Set block like any CPU set (CPU→GPU upload; GPU readers see the previous frame too). |
| Field write | Tags on the Point Set Output publish the events into the World Field like any tagged Point Set (`point-sets-attributes.md`). |
| Signal with payload | Not a separate node. Point Set Count (Points) of an Event Points set is the number of events last frame; Compare > 0 drives a Signal. A dedicated per-event Signal with payload is a follow-up (§6). |

## 3. Package and runtime

- **Point Set table** kind **11**: `u8 events` (1 deaths, 2 Emit Event; a non-zero mask of these bits only, or 4 alone), then the 16-byte id of the CPU system. Everything else follows Particle Points (`source->particles`, tags, weight, rule).
- **Broken links** (#193, `constraint-domain.md` §11.1): kind 11 with `u8 events` = 4 (never with another bit), the system id, then `u8` user column of `PointA`, `u8` of `PointB`. For a Point Set with Constrain Points it is kind **14**: `u32` the set's index, then the two columns.
- **Emit Event** is CPU custom op `0x28`, a Signal with no inputs. **Spawn Index** is op `0x29`, one Float output: id − spawnFirstId while that is below spawnCount, otherwise −1.
- **Point Set Count** domain `2` (compiler choice `events`): the set's `eventTotal`, published with the counts (`Instance::setPointSetCounts(counts, size, eventTotals)`).
- `CpuParticleWorld::advance` → `capturePointSetParticles`:
  - It rebuilds each Event Points set from its system's `eventPoints` (filtered by kind) and adds their number to `eventTotal`.
  - It then clears every system's events.
  - `clear()` drops pending events. `resetForPoolReuse()` restarts `eventTotal`, because the emission totals restart too.
- Format versions stay at 1 (prerelease, `version-policy`).

## 4. Core guarantees vs engine execution (cross-engine skill §0)

- **Core** guarantees the meaning on every engine: which particles become events, their values, their order, the cap, the counted drops, the one-frame delay, and the cumulative count. CPU particles run in Core on every engine, so Unreal, Unity and Godot give bit-identical results with no glue.
- **Engines** have nothing new to execute on the CPU path. The GPU upload of a CPU set uses the existing Point Set block packing.

## 5. Tests

- Native (`liberafx_cpu_particle_tests`, Event Points cases):
  - Deaths become points with their last values.
  - Emit Event works.
  - The kind filter works.
  - The order is deterministic (two runs are identical).
  - The cap drops and counts.
  - The cumulative count feeds Point Set Count domain 2.
  - The one-frame delay holds.
- .NET: a compile test for table kind 11, a GPU system rejected by Event Points, the samples, and the past-asset freeze.
- Samples:
  - **Fireworks**: launch rockets die and each becomes a burst of 40 sparks at its death point.
  - **Rain splash**: drops hit y = 0 → Emit Event + Life 0 → 6 splash droplets per hit.

## 6. GPU sources (#175)

Event Points of a GPU system reuse the #140 GPU Point Set source path (`gpu-point-set-sources.md`): the same Count → Scan → Write publisher, the same install for GPU readers and the same readback for CPU readers. Only the source buffer is new.

- **Recording.** The GPU particle module (`GpuParticle.lsl`) has an `Events` buffer of 2 × capacity particle copies: `[i]` is slot i at its Emit Event, `[capacity + i]` is slot i as it died. A copy has every row; its lane of Lifetime holds the names (§8.3) and 0 is a free copy. Recording is on when packet header word 14 is 1; the compiler sets it on every packet of a system that an Event Points set reads, and Core requires it to match the program's `pointSetPublishes` (`recordsEvents`). Otherwise the engine binds a one-copy stand-in.
- **Emit Event** is the GPU op `EmitEvent` (opcode 69, DSL `emitEvent(condition)`, one Float input, result unused). When the input is > 0.5 the particle is recorded as it was loaded for the step (after aging): instructions run before the particle's stores, as the CPU node records the particle "as it is now". A death is recorded with the last values, both on an early death (non-finite or Life ≤ 0) and at the end of a step. Every backend supports the op.
- **Clearing.** The engine clears the Events buffer before a frame's first step, after that frame's Point Set snapshots read it (Unreal: an RDG clear; Godot: `buffer_clear`; Unity: the module's `ClearEvents` kernel). So a snapshot always sees exactly the events of the last step, and a slot holds at most one Emit Event and one death a frame.
- **Publishing.** A `pointSetPublishes` entry gets `events` (1 deaths | 2 Emit Event | 3 both). The publisher walks `slots` = 2 × capacity copies with `Source.w` = the kinds: the first half are Emit Event copies (kind 2), the second half deaths (kind 1). The region holds min(capacity, 65536) points; the Point Set table kind is 9 (GPU particles), so readers need nothing new. `gpu_point_set::publishParticles(..., events)` is the CPU reference, also behind `libera_gpu_point_set_reference_particles`.
- **Broken links (#193).** `events` 4, never with another bit. The Events buffer then holds 10 x capacity copies: the particle events, then eight links a particle. The Constraint's Solve pass writes a link it breaks into the first free copy of the end with the lower spawn id (`BreakEvents` in `GpuConstraint.lsl` is the first link copy, 0 when nobody reads them); the packets record nothing. A copy carries the link in particle fields: Position = the middle, Velocity = the direction, Age = the stretch, Size.x = the rest length, Lifetime and Rotation = the two spawn numbers. The region is kind 2 and holds min(8 x capacity, 4096) points.
- **Spray of water (#399).** `events` 8, never with another bit, and the source is a Fluid 3D with water: its own kernel writes the records, and the set is published as a plain particle source (`fluid-spray.md`).
- **Differences from a CPU source.** Order is Emit Events then deaths, each in slot order (the CPU keeps event order). The cap is the capacity, not 4096. CPU readers see the events 2–3 frames late and miss a frame whose readback is busy, so **Point Set Count "events so far"** is rejected at compile time on a GPU source (`PointSetCountBinding`); "points" (this frame's events) works. In a GPU reader's Emission, Events so far × K becomes the GPU event spawn instead (#212, `gpu-event-spawn.md`).
- **Tests.** Native `liberafx_gpu_point_set_tests` (kinds and halves); .NET `--gpu-point-set-sources` (compile, packet flag, op 69, Core load, the rejected count); engines: `Tests/Engines/event_points.py`. Each runs `ParticleSamples.GpuEventPointSources` (fixture `gpu-event-points.lfxp`) for 90 frames at 1/60 s and checks every frame's regions against the reference over the read-back Events copies (the header exactly, the written points within 1e-5), that each of the 16 sparks dies exactly once at its own position, that Emit Event copies appear, that GPU Copy sits on a death + (0, 1, 0), that the four links of GPU Pairs break once and reach a GPU reader (with `PointA` and `PointB`) and a CPU reader, and that only the CPU-read set is read back.

- **GPU Collide `Hit` → Emit Event (#167).** Collide Shape's `hit` output wires into `emitEvent`; `Lifetime × (1 − hit)` ends the particle. Nothing new runs: the lowered collide math feeds op 69. The event is the particle at the start of its landing step (up to one step above the surface), as on the CPU. Sample `GpuCollideDebris` (hard hits → CPU Flash); the test graph `CollideFixtures.GpuSplash` (GPU rain → "Drop hits" → CPU Splash); checks: .NET `--collide-shapes` (op 69 once, events 2 published), past asset, `Tests/Engines/collide_splash.py` (every frame's region vs the reference, every hit within 0.15 m above the ground, the CPU Splash spawns).

## 7. Follow-ups

- **Indirect GPU spawn** from GPU events (K particles a GPU event without the CPU): done in #212, see `gpu-event-spawn.md`.
- **Per-event Signal with payload** to a Spawnable or Direct Draw.

## 8. Velocity and named events (#347 items 3 and 4)

Status: implemented on the CPU and the GPU (2026-12-26). Both change the package, so they come before the RC. CPU and GPU systems get the same
nodes, the same names and the same rules.

### 8.1 Velocity

A particle point has only the direction of travel (Normal), so what starts from it cannot take over the speed.

| Question | Decision | Why |
|---|---|---|
| How it is read | **Read Point Attribute** with the name `Velocity`, Float3, in the space of Position | A column like the others: no new node, and Normal keeps its meaning |
| Which sets have it | **Particle Points** and **Event Points** of particles, CPU and GPU. Other sets read 0, as with every column they do not have. The spray of water has its speed in UV1 already | They are one kind of source, with one publisher |
| When it is stored | Only when something in the scope reads `Velocity` | 16 bytes a point; nothing when unused |
| A Point Attributes card that declares its own `Velocity` | The card wins on its set | It is what the author wrote |

**Package.** Table kinds 1, 9 and 11 get a list of the particle values that a set stores: `u16 count`, then for each `u16` user column and
`u16` value. Broken links keep `PointA` and `PointB`. The number of a value:

- 0 to 255: the attribute's slot in `Editor/Assets/Gpu/Layout.json`, so Velocity is 1. Core accepts only Velocity and refuses the rest at load.
- 256 + n: the n-th named attribute of the source program, for stage 5 of [particle-layout.md](particle-layout.md). It is then a new number and
  not a new format.

The type comes from the attribute; Core checks that it fits the user column.

**Runtime.** `EventPoint` keeps the velocity, and `captureEvents` and `capturePointSetParticles` fill the column. On the GPU the region gets
kind 3: a particle region with four words more a point for the stored value. A `pointSetPublishes` entry lists the numbers (`values`); Core
puts them into the `events` word from bit 16 on (Velocity is bit 17), so the engines hand it to the publisher as it is. The publisher reads the value
with the generated `LiberaParticleGetVelocity`, so it does not know the record.

### 8.2 Named events

A system can fire only one kind of Emit Event. Whoever wants a tail and a glitter from the same particles has to make two systems.

| Question | Decision | Why |
|---|---|---|
| Emit Event | A text **Event name**, empty by default. DSL: `emitEvent("Glitter", condition)`, the text first as in the other functions | An effect without names stays as it is |
| Event Points | With Events **Emit Event** or both, a list **Event name**: *Any*, or a name that the system's graphs use. A name that nobody fires is refused with a message that says the name | A spelling mistake must not be a set that is always empty |
| How many | 8 names a system, the empty one included | One byte |
| Several names from one particle in one step | One point in each set that reads one of them; one point, not several, in a set that reads *Any* | The same on the CPU and the GPU |
| Cap and order | As today: 4096 a system and frame on the CPU for all names together, in the order they happen; one a slot on the GPU | No new limit |

The fourth line changes the CPU: two Emit Event nodes of one particle in one step are two points today. No bundled sample does that. The text of the Emit Event node
and the release note say it.

**Package.** CPU op `0x28` and GPU op 69 get the number of the name (0 to 7) as their integer. Table kind 11 and a `pointSetPublishes` entry
get the names, a mask beside `events` (table: `u8`, 255 is *Any*; publish entry: `names`, left out for *Any*). `Source.w` of the publisher holds `events` in bits 0 to 7 and `names` in bits 8 to 15.

**Runtime, CPU.** An event keeps the mask of its names. A second Emit Event of the same particle in the same step adds its bit to the event that is there.

**Runtime, GPU.** The buffer does not grow: a slot has one Emit Event copy, and the copy keeps the mask. In a frame with several steps a later event
takes the place of the earlier one, as today, but keeps its names, so no set misses an event.

### 8.3 Where the mask is, and the record of #225

Agreed with the work on [particle-layout.md](particle-layout.md).

- The record has no word for Alive, so the lane of Lifetime holds the mask as a float value (1.0 to 255.0), and the lane of Age holds the fraction
  `life > 0 ? clamp(age / life, 0, 1) : 0`. The raw bits of a small whole number would be a denormal float, which a GPU may take for 0. Cleared memory is a free copy.
  This replaces the rule "store Lifetime 1 and Age 0" of particle-layout.md §3.3. Living particles keep age / life in the publisher.
- Only generated functions know the place: `LiberaEventGetNames` and `LiberaEventSetNames`, and from stage 4 on `LiberaEventGetFraction`. `Tools/Write-GpuLayout.py` writes them, and their C++ pair.
  `publishParticles` in Core changes in the same commit as the shader.
- Broken links need no new mark: their spawn numbers start at 1. A test publishes the link of the first particle. The spray sets only Alive today, so in
  stage 4 it writes mask 1 and fraction 0.
- An event copy always has all four rows, whatever the program stores: links use Velocity, Rotation, Color and Size.
- Stage 6 (values nobody reads) counts a Point Set of the particles as a reader of Velocity.

### 8.4 Parts

The parts come before stage 4, and after the branch of #394 that changes the layout generator.

1. Velocity: converter, Core, the publisher, the region sizes in the three engines, the attribute list of the editor, docs.
2. Names: both nodes, converter, Core, the record of the event in `GpuParticle.lsl`, docs.

Checks: the existing Event Points cases of Core and of the three engines (`Tests/Engines/event_points.py` and its likes) with a Velocity column and two names; CPU and
GPU of the same program give the same points.
