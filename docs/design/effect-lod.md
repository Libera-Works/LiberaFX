# Effect LOD and optimisation patterns (draft, #109)

Status: draft for discussion, 2026-12-10. Part of #109 Scalability. Nothing here is implemented. The quality and draw LOD that ship are in `quality-lod.md` (#146, #185); this file keeps the wider ideas.

## Why one "LOD level" is not enough

Effect optimisation has far more patterns than a mesh LOD. The same distance can call for different answers:

- **Fluids and simulations:** is it right to reduce them at all? If the camera jumps (cut, fast turn, zoom) the reduced state is what the player sees next. A lower resolution or a longer step changes the result and cannot be undone.
- **Counts:** fewer particles, but which ones? A landmark element (the silhouette, the thing gameplay reads) must stay; filler particles (ambient sparks, dust) can go.
- **Time:** reduce only the update rate (larger delta time, every N frames), keep the count? Stable for simple motion; unstable for fluids, springs, constraints.
- **Render only:** keep the simulation exact and draw less (cheaper material, no sorting, lower ribbon tessellation, smaller overdraw).

So LOD is not one number per effect. It is a set of **strategies the author assigns per part of the effect**, driven by a few **inputs** the runtime provides.

## 1. Roles

Every system (and later every renderer) has a role. The role picks the default strategies; the author can override each one.

| Role | Meaning | Default |
|---|---|---|
| **Landmark** | the silhouette or gameplay-readable part | never reduced by distance; only by quality tier |
| **Support** | adds body to the landmark | render reductions, mild spawn reduction |
| **Filler** | ambience, sparkle, dust | reduced first and most; may be skipped entirely |

Budget pressure removes Filler first, then Support. **Landmark is never reduced**, however tight the budget (decision 2): when reducing Filler and Support is not enough, the runtime ends whole effects, **oldest first**, to free capacity, so the effects that stay keep their full look.

## 2. What can be reduced (axes)

| Axis | Examples | Changes state? |
|---|---|---|
| Render | material tier, sorting off, ribbon/mesh tessellation, size cap, skip drawing | no |
| Spawn | spawn rate scale, burst count scale, live cap | only new particles |
| Update rate | step far elements every N frames with a larger delta time, judged per particle or region, never a whole system at once (decision 3) | yes |
| Simulation quality | substeps, solver iterations, neighbour radius, collision quality (scene depth → none) | yes |
| Resolution | Field / fluid grid size | yes (resample) |
| Lifetime | pause while not visible, catch up or not | yes |

Render and Spawn are safe by construction. The rest change the simulated result and need an explicit choice.

## 3. When a change may apply

This is where camera jumps are handled. Each state-changing axis picks one:

- **Immediately** (with hysteresis): fine for spawn-rate scaling.
- **While not visible only:** the reduction happens off screen, and the full quality returns before the effect is seen again (a short warm-up). Suited to fluids: the player never sees the reduced state appear or disappear.
- **At a boundary:** only at the next loop, burst or effect restart. No pop at all.
- **Never by camera:** only the quality tier may change it (tier changes are rare and can be hidden by a menu).

Changes back up (more quality) follow the same rule; a fluid reduced while hidden warms up before it is shown, or shows a baked substitute (#110). The requirement is the look on return (decision 1): when the effect is seen again it must look as it would have at full quality. If a warm-up cannot reach that in time (a camera cut straight onto it), the runtime uses the baked substitute or keeps full quality for that effect.

## 4. Inputs (drivers)

| Input | Source | Deterministic? |
|---|---|---|
| Quality tier | platform profile and game options (#109) | yes |
| Importance | distance, screen size, visibility, per view (#94) | no (camera) |
| Priority | author, per effect | yes |
| Budget pressure | global counts and time vs the profile's limits | no (scene) |

Rules:
- An effect marked **deterministic** may only let the quality tier change state-changing axes; camera and budget inputs may still change Render and Spawn of non-gameplay roles.
- **Gameplay signals never depend on LOD.** A system that sends signals to the game (death events, hit counts) cannot use state-changing axes driven by camera or budget; the editor warns.
- Several views: Render uses each view's importance; simulation uses the highest importance over all views.
- Importance uses hysteresis (separate up and down thresholds) and a minimum hold time, so it does not flicker.

## 5. Count compensation

When Spawn reduces a Filler or Support system by factor f, the author can compensate so the overall look holds: size × f^(-1/2) (area), alpha × f^(-1), or none. Default: none for Landmark (never reduced), alpha for Filler.

## 6. In the graph

- The **Scalability** node (#109) outputs the quality tier, the importance (0..1) and the effective spawn factor, so an author can do anything custom in the graph (for example switch a material or drop a sub-emitter).
- Per-system settings hold the role, the per-axis strategy and the "when" rule. With nothing set, a system is Support with Render and Spawn reductions only.

## 7. Before RC (format / ABI)

- Per-system LOD settings (role, axis strategies, when-rule, compensation) in the package.
- Scalability node opcodes (CPU and GPU).
- The view list and per-view importance in the runtime ABI (with #94).
- Bounds (#85), needed for visibility.

Render and Spawn strategies are implemented first. The state-changing axes can follow after RC, because their settings already exist in the format.

## Decisions (2026-12-10)

1. **Fluids:** reducing them while they are not visible is acceptable, provided the look is guaranteed when they return to normal (warm-up to full quality before being seen, or a baked substitute).
2. **Landmark:** never reduced, at any budget. Under pressure, end the oldest effects to secure capacity and keep the look of the rest.
3. **Update rate:** lowering it per system is the wrong tool. Near and far must be judged properly: per particle (or per spatial region), so near elements keep full rate and far ones step less often, inside the same system.

## Consequences

- Per-particle update-rate LOD: each particle keeps its own pending delta time and is stepped when its bucket comes up (distance → bucket, buckets interleaved over frames). CPU and GPU do the same; the step stays exact for the accumulated time.
- Effect eviction: the effect registry (#109) orders live effects by age (and priority) and ends the oldest when Filler and Support reductions do not free enough. Ending uses the effect's normal end (fade out), not a hard cut, where time allows.
- Fluid LOD needs a "ready" check before visibility: the runtime knows whether a reduced fluid has warmed up; if not, the baked substitute (#110) or full quality is used.
