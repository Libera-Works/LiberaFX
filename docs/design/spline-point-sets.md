# Splines as curve Point Sets

Status: design, 2026-12-09. Issue #105. Extends [Point Sets and Attributes](point-sets-attributes.md) (#103) and the Derived kind of [Field kinds](field-kinds.md) (#104).

## Goals

- Move particles and ribbons **along a spline**: a fuse that sweeps from start to end while emitting, or particles orbiting the spline while trailing a ribbon.
- Positions come from **the curve itself** (a parameter u along it), not from forces, so nothing drifts or flies off at sharp bends. A Field is only for loose following.
- Engines pass **control points only**. Every evaluation, the arc-length table and the frames are computed by Core (CPU) and the Shader SDK (GPU) with the same formulas. Unlike Niagara, whose spline LUT is built only `WITH_EDITOR`, nothing depends on editor-only data, so shipping builds behave the same.

## Decisions (2026-12-09)

1. **Curve types: Bezier and Catmull-Rom, from the start.** A curve carries a type. Engines pass Bezier (their native form). Curves authored in the effect graph default to Catmull-Rom, because placing points is enough.
2. **Several splines in one slot**, told apart by the **set number** of the Location.
3. **Arc-length table: a fixed number of subdivisions per segment** (32), so the GPU table size depends only on the knot count.

## Data model (Core)

### Curve set

A curve is a Point Set with the **curve** flag (GPU header word 11, value 8), next to the existing `lines` mode:

- **Points** are the knots. Built-in knot columns:
  - `Position`
  - `ArriveTangent` and `LeaveTangent`: Bezier control-point offsets from the knot, in effect space
  - `Up` (a direction; zero when the source has none) and `Roll` (radians about the tangent, added on top). Engines turn their own knot rotation into an up vector, so Core never needs to know which local axis an engine calls up.
  - `Scale` (3)
  - user columns (`Color`, `Width`, …), interpolated linearly in u
- **Primitives** are the segments: `knots - 1` when open, `knots` when **closed** (the last segment returns to the first knot).
- **Type** (`CurveType`):
  - `Bezier = 0`: the tangents are used as given.
  - `CatmullRom = 1`: centripetal (alpha 0.5, no cusps or self-loops on uneven spacing). At configure time Core turns it into Bezier tangents, so every reader evaluates one cubic Bezier form. Open ends repeat the end knots.

### Several curves in one set (#116)

A set can hold several curves, a **strip** each (`PointSet::configureCurves`). A strip is a run of neighbouring points: one table says where each strip
starts, and it ends where the next one starts. Each strip has its own *closed*. A strip may be empty; a curve strip with one knot is refused.

- Length, UV0 and frame of a place are those of its strip, so a strip reads as a set with that curve alone. Picks by length cover all strips.
- `curveLocation(set, u, strip)` finds a place on one strip. An empty strip, or a number past the last one, gives a place that reads zeros.
- The table (`Strips`) is the same one that Sort Points fills. It never changes once a set has it, so a new pose can share it. Lengths are not in it.
- GPU: bit 9 of word 21. The table follows the last knot: the count, then first knot, first segment, closed and twist for each strip, and once
  more for the end. `PointSet.lsl` reads it as Core does, so a strip gives a GPU particle what the curve alone gives.
- **Curve number.** Sample Curve, Follow Curve and the curve picks of Point Set Sample have an advanced input **Curve**: the number of the strip. It is
  rounded down, and numbers past the last strip begin again, so a Particle ID deals the particles out. CPU: operation 0x9b, which is 0x99 with a fifth
  input; without a number the package keeps 0x99. GPU: the second input of `pointSetSample("Set:curve", u, number)`.
- The Text card with *Points: Curves* makes such a set. A Sweep makes a skin on every curve ([how](geometry-plan.md#sweep)). A Curve Field follows one line and refuses a set of several with a message.
- Package (source kind 5): the byte *closed* is 2, and after the knot count come u32 strips, and u32 knots and u8 closed for each.
- A set with one curve has no table: its package and its GPU words are the same as before.

Each segment's cubic is `P0 = knot[i].Position`, `P1 = P0 + knot[i].LeaveTangent`, `P2 = P3 + knot[i+1].ArriveTangent`, `P3 = knot[i+1].Position`.

### Arc-length table and frames

Built by Core whenever the knots change (`revision`), never per read:

- Each segment is split into **32 equal-length steps**. For each of the 33 step ends the table stores the Bezier parameter `t` and the transported normal (3 floats): 4 floats a step end, 132 a segment.
- The running segment lengths go in the existing area table (`areaEnd`), so "pick a segment by length" is the same binary search as picking a triangle by area, and a global u maps to (segment, local u) the same way.
- **Frames:** parallel transport (rotation-minimising, double reflection) along the whole curve; where the curve turns at once in a knot, the frame makes the smallest turn from the one tangent to the other (#429). It starts from the effect's up (+Y) projected off the first tangent (+X when they are parallel). A closed curve spreads the leftover twist evenly so the frame meets itself. At each knot, the angle from the transported normal to the knot's `Up` (projected off the tangent) plus its `Roll` gives the knot's roll; rolls are interpolated linearly in u (the shorter way round) and applied about the tangent.

### Location

The existing 16-byte Location, unchanged:

- `set`: which spline (decision 2)
- `domain`: `Primitive`
- `index`: the segment
- `u`: the arc-length fraction inside that segment (0 to 1); `v` = 0

Particles keep the same four lanes (CPU custom channels, GPU `Float4`). **Global u** (0 to 1 over the whole spline, by length) is converted to and from (segment, local u) through the running lengths.

### Attributes at a location

| Name | Type | Meaning |
|---|---|---|
| `Position` | Float3 | point on the curve |
| `Tangent` | Float3 | unit direction of travel |
| `Normal`, `Binormal` | Float3 | the frame's other two axes (with roll) |
| `Roll` | Float | interpolated roll (radians) |
| `Scale` | Float3 | interpolated knot scale |
| `Length` | Float | arc length from the start to this point |
| `CurveU` | Float | global u (0 to 1) |
| knot user columns | as declared | linear in u between the two knots |

**Curve Matrix:** origin `Position`; X = `Normal * Scale.x`, Y = `Binormal * Scale.y`, Z = `Tangent * Scale.z`. A local offset `(r cos θ, r sin θ, 0)` therefore circles the curve, and Z points along it.

### GPU layout

Done (phase 3). Every set now has **24** header words (`kLbGpuSetWords`); a curve fills the last three. Its knot columns (Position at word 2 … Color at word 7) are packed like any set, the segments are the primitives (a, b, b), and word 11 holds 1 (lines: a segment's u is uniform by length) | 8 (curve):

- 21: curve type | closed << 8
- 22: the segment table, `kLbCurveSegmentFloats` (145) floats a segment: the running length at the segment's end, P0–P3 of its cubic Bezier (12), then the 33 step ends of (t, transported normal)
- 23: the knot table: twist, total length, then 5 floats a knot (up roll, roll, scale xyz)

Words 9 and 10 stay the (possibly weighted) pick table, so sampling picks segments by length exactly as on the CPU; the true lengths come from the segment table. `PointSet.lsl` adds `LiberaPointSetCurveRead` (a segment and u → Position, Normal, Tangent, UV0, UV1, and Binormal 6 / Scale 7 for the curve nodes) and `LiberaPointSetCurveLocation` (global u → Location); the Read op (58) routes curve segments through it, so `pointSetRead` gives the same values as the CPU. A C# twin in `Tests/PointSetGpuTests.cs` walks the same words and matches Core's knot frames; Unreal (`Libera.Runtime.PointSetGpu`), Godot (`point_set_gpu_smoke.gd`) and Unity (`LiberaPointSetGpuVerification`) check `gpu-point-set-curve.lfxp` (64 particles on a closed circle: position, tangent, global u, length).

## Sources (Attribute layer)

| Node | Table source kind | Knots from |
|---|---|---|
| **Procedural Spline** | 5 | edited in the editor; Catmull-Rom by default, Bezier selectable; Closed |
| **Engine Spline** | 6 | the game, through a named **slot** |
| **External Points** | 7 | the game, any point list through a named slot (not a curve) |

### Engine Spline: slots

A mesh is an asset, a spline is a scene instance. So the effect declares only a **slot** (a name, for example `Spline`) and a **maximum spline count** (default 1), which reserves that many consecutive sets. The game side binds the slot:

- The Libera component holds a map from slot name to spline components. With no entry, the splines on the same actor / node are used, in order.
- **Unreal:** `USplineComponent`. Per point: local location, arrive and leave tangents, rotation, scale; `IsClosedLoop`. UE tangents are Hermite derivatives, so the glue passes `tangent / 3` as the Bezier offset (arrive negated).
- **Unity** (`com.unity.splines`): a `SplineContainer` gives several splines at once, one set each. `BezierKnot.TangentIn` / `TangentOut` are in the knot's rotated space, so the glue rotates them by `Rotation`.
- **Godot:** `Path3D` children of the effect node (or bound ones). `Curve3D` in / out are already offsets; `tilt` becomes `Roll`.

### Host API (same flow as Engine Mesh)

- `pointSetCurveSlots()`: the slot names, with each slot's first set and maximum count.
- `setPointSetCurve(slot, curve, type, closed, knots, count)`: one spline of a slot. A knot is 16 floats in the engine's units and axes (position 3, arrive 3, leave 3, up 3, roll 1, scale 3); Core converts them with the host's coordinate basis.
  - **Unreal:** up = `GetUpVectorAtSplinePoint`, roll 0.
  - **Unity:** up = `math.rotate(knot.Rotation, up)`, roll 0.
  - **Godot:** up zero, roll = `tilt`. Calling it again replaces the curve; engines resend a spline when its points change (a moving spline). Unfilled curves of a slot stay empty and are skipped.
- `setPointSetPoints(slot, positions, count, attributes, attributeCount)`: External Points, 3 floats a point plus named float columns.
- C ABI: `libera_spawnable_host_point_set_curve_slots`, `…_set_point_set_curve`, `…_set_point_set_points`.

Done (phases 6 and 7), as built:

- Engine Splines and External Points ride the Engine Mesh registry (`publishPointSetMesh`, copy on write, revision + 1) under private keys (`pointSetCurveKey(slot, index)`, `pointSetPointsKey(slot)`), so `PointSetLibrary::refresh` picks them up like a mesh and the GPU block is repacked. `pointSetMeshIdentities` leaves them out.
- A slot with **Most splines** N becomes N table entries (kind 6: slot, index, N) named `Name`, `Name#1` … `Name#(N-1)`; one slot per Engine Spline node. Kind 7: slot only.
- `setPointSetCurve(slot, index, type, closed, knots, count)`: positions convert as positions, handles as the difference of two converted positions (units scale them), up as a direction. `count` 0 clears. Op 0x99 (curve picks) gives an empty location while the set is still empty.
- `setPointSetPoints(slot, vertices, count)`: `LiberaProceduralModelVertex` like a mesh, no triangles (not separate float columns, so External Points read every mesh column).
- `libera_spawnable_host_point_set_curve_slots(host, buffer, capacity, maxima, maximaCapacity, bytes, count)`, `…_point_set_point_slots`, `…_set_point_set_curve`, `…_set_point_set_points`.
- Glue sends splines in the owner's space before every step and only when the knots (or Closed) changed. Unreal `Spline Slots` on the component; Unity `splineSlots` (Spline Containers; compiled when `com.unity.splines` is installed, `LIBERA_UNITY_SPLINES`); Godot `set_point_set_splines`. External Points: `SetPointSetPoints` / `set_point_set_points` with world positions and optional colors. The slot list is read before every step (a template's CPU world has its slots only once it exists), and the first step after Play already has the splines, so a burst is born on them. Engine tests: Unreal `Libera.Runtime.PointSetEngineSpline`, Godot `point_set_engine_spline_smoke.gd`, Unity `LiberaPointSetEngineSplineVerification` (needs `com.unity.splines` in the verification project), all on `engine-spline.lfxp`.

## Reading a curve: the four routes

- **Attribute → Emission:** Point Set Sample gets three curve modes, each giving the Location (and so the global u) of the new particle:
  - **Sweep:** u = emitter time / Duration, so particles are born at a point that travels from start to end (the fuse).
  - **Uniform:** u spread evenly across the particles of a burst.
  - **Random:** by length.
- **Particles:**
  - **Sample Curve** (generic; CPU and GPU): u or a Location in, the attributes and the Curve Matrix out.
  - **Follow Curve** (a compound of generic nodes): speed (u per second, or metres per second through the length), radius, angular speed, phase; at the end **Kill**, **Loop** or **Clamp**. It keeps u and θ in two custom attributes:

        u += speed * dt
        θ += ω * dt
        Position = CurveMatrix(u) × (r·cos θ, r·sin θ, 0)

    With a Ribbon renderer this draws a helix around the spline.

  Done (phase 5):
  - **Picks.** Point Set Sample's Pick gains `curve` (Index = global u), `sweep` (u = effect time / `duration`) and `uniform` (spawn index / count of the step; closed curves divide by n, open ones by n − 1). Random stays `surface`. CPU: runtime op `0x99` `CpuParticlePointSetRuntimeCurveLocation` {set, value, mode, duration}; the system records the first id and count of each step's spawns. GPU: op 57 with Integer0 = 2, 3, 4 (Float0 = sweep duration) runs `LiberaPointSetCurvePick` with the Time uniform and `(i + capacity − SpawnStart) % capacity` of `SpawnCount`; DSL `"Set:curve"`, `"Set:sweep:seconds"`, `"Set:uniform"`.
  - **Columns 6 Binormal and 7 Scale** (`CurveAttribute`) for every set: a curve's frame and knot scale (a knot reads its segment's start, the last knot the end); other sets give normal × tangent.xyz × tangent.w and 1. Length and roll stay in UV1, the global u in UV0.x.
  - **Sample Curve** (`PointSetCurveSample`) and **Follow Curve** (`PointSetCurveFollow`) are CPU nodes that `CurveNodeLowering` expands into a curve Point Set Sample, Read Point Attributes and generic nodes. The Curve Matrix columns are (normal · scale.x, binormal · scale.y, tangent · scale.z, position). Follow Curve needs no custom attributes: with a constant speed, u = start + speed · age and θ = phase + ω · age exactly; it sets the position (through the Emitter Input matrix unless Matrix is connected) and, for Kill, Life 0 once u leaves [0, 1]. On GPU particles the same is written in the DSL with the picks and reads above.
- **Attribute → Topology:** **Curve Points** turns a curve into Topology Points with a chosen spacing (one strip a spline), so Ribbon renderer can draw the spline itself.
- **Attribute → Field:** **Curve Field**, a new Derived source (`source` 2, Curve). Done (phase 8), as built: the Derived Field's `pointSet` names the curve; `PointSetTable.Extract` adds the Field's internal tag to that set (an Engine Spline's `Name#k` sets too), and a tagged curve set publishes 8 points a segment along the curve (not its knots), so the existing self-only ribbon collect finds the nearest line on CPU and GPU. Flow and swirl are f64s after `selfOnly` in the package and pack words 21 and 22. The text below was the first plan. Next to the existing pull toward the nearest point, it adds **Flow** (along the tangent) and **Swirl** (around the tangent): `Force = (toward × Strength + tangent × Flow + (tangent × toward) × Swirl) × Influence`. The nearest point is searched on the arc-length steps (33 a segment) with a per-segment bounding sphere, then refined; CPU and GPU use the same search.

## Editor

- **Procedural Spline:** knots in the spreadsheet (one row a knot, columns as above), dragged in the 3D viewer (points and tangent handles; Catmull-Rom hides the handles). Type and Closed are node parameters. Done (phase 4): `PointSetViewerWindow` opens a Procedural Spline with `CurvePreviewTable` (knot and segment rows; knot fields editable in `PointSetSheetView`) and `CurvePreviewView` (drag in the camera plane, preview while dragging, one write on release). The viewer draws Core's evaluation through `libera_point_set_curve_preview` (33 samples a segment: position, frame, length, global u). Every edit goes through `GraphWorkspaceViewModel.SetParameter("knots")`, so it is one undo step, and the window reloads when the node changes elsewhere.
- **Engine Spline:** slot name and maximum count. The viewer shows nothing until the engine connection sends a preview of the bound splines (later, like the mesh preview).
- The viewer draws curves as polylines from the arc-length table and the frame at selected rows.

## Package

CPU package version +1: the Point Set table gains source kinds 5 (Procedural Spline: type, closed, knot columns), 6 (Engine Spline: slot name, maximum count) and 7 (External Points: slot name, column names). Prerelease: no readers for older formats.

## Phases

Each phase is done when it works on CPU and GPU, in Unreal, Unity and Godot, with docs (English and Japanese) and a sample.

1. This design.
2. **Core:** curve set (Bezier evaluation, Catmull-Rom conversion, arc-length table, frames, read and sample), package, CPU particles.
3. **LSL:** the curve module and header words; GPU particles.
4. **Procedural Spline** node, knot editing, viewer.
5. **Sample Curve**, **Follow Curve**, Emission Sweep / Uniform / Random.
6. **Engine Spline**, host API, slot binding (Unreal, then Unity, then Godot).
7. **External Points.**
8. **Curve Field** (Derived source 2).
9. Samples (Sweep emission, orbiting ribbon, a spline drawn as a ribbon) and the tutorial (English and Japanese). Done (phase 9): `CpuCurveSweep`, `CpuCurveOrbit`, `CpuCurveRibbon` (merged into `CpuGlowTrails` and `CpuRibbonFaceCamera` by #368; `ParticleSamples.Curves.cs`, one closed Catmull-Rom loop `Loop`); the tutorial is "Try it: sparks along a loop" in point-sets.md (EN and JA).
