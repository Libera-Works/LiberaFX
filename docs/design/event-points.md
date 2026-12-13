# Event Points: one-frame event points (#152)

Status: CPU implemented (#152). GPU sources are a follow-up (§6). Builds on `point-sets-attributes.md` (Particle Points, the GPU block, Point Set Count) and `gpu-point-set-sources.md` (the point a particle becomes).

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
| **The event's values in Spawn** | **Point Set Sample**: Pick Vertex, Index = Floor(**Spawn Index** ÷ K). **Spawn Index** (`CpuParticleSpawnIndex`) is the particle's place among the particles spawned in this step. Read Point Attributes then gives Position, Normal (velocity direction), Color and so on. |
| GPU particles | A CPU Event Points set is packed into the GPU Point Set block like any CPU set (CPU→GPU upload; GPU readers see the previous frame too). |
| Field write | Tags on the Point Set Output publish the events into the World Field like any tagged Point Set (`point-sets-attributes.md`). |
| Signal with payload | Not a separate node. Point Set Count (Points) of an Event Points set is the number of events last frame; Compare > 0 drives a Signal. A dedicated per-event Signal with payload is a follow-up (§6). |

## 3. Package and runtime

- **Point Set table** kind **11**: `u8 events` (1 deaths, 2 Emit Event; a non-zero mask of these bits only), then the 16-byte id of the CPU system. Everything else follows Particle Points (`source->particles`, tags, weight, rule).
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

## 6. Follow-ups (not in this change)

- **GPU Event Points**: an append buffer per GPU system, filled by the interpreter on death and on Collide `Hit` / Emit Event. It would have an indirect spawn count for GPU readers and a 2–3 frame readback for CPU readers (as #140). This takes `.lsl` modules plus Unreal, Unity and Godot glue, and needs a GPU parity test against this CPU reference.
- **Per-event Signal with payload** to a Spawnable or Direct Draw.
