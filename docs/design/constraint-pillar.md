# Constraint as a pillar (#193)

Status: contract written 2026-12-15 (stage A). Stage B (CPU) and stage C (GPU, three engines) follow; their
progress is recorded at the end. The stage 1 solver (#108, `constraints.md`) stays the algorithm; this note
changes **where its inputs come from and what it gives**, so Constraint works on points from any source and
holds none of another pillar's jobs (`.agents/skills/liberafx-new-feature`).

## 1. What the stage 1 solver does today (investigation)

| Part | Today | Problem against the pillar rules |
| --- | --- | --- |
| Points | CPU particles of one system (Update op 0xC1); GPU particles (program `Constraints` section) | particles only |
| Links | built **inside the solver** from spawn order: Pattern Chain (Strand) / Grid (Width), Bend = links two away (`partnerIndex` in `LbCpuParticleConstraints.cpp`, the same table in `GpuConstraint.lsl`) | a second copy of Topology's Chain; Grid exists nowhere else |
| Rest length | captured the first step both ends are alive | — (kept) |
| Pin / weight | `InvMass` written by Spawn (custom channel; GPU attribute) | — (kept, now read as an Attribute by name) |
| Forces | none inside the solver: Update and Field already moved the particles | — (kept) |
| Collision | Collide Plane / Sphere / Box / Scene Depth run inside Update, before the solver | a pin and a collision can fight: the solver moves a particle back into a wall |
| Output | positions and velocities written back to the particles | non-particle points cannot be constrained |
| Break | a link past `Break Stretch × rest` breaks for good | not visible to other pillars |
| State | 12 custom channels per particle: PrevPosition, InvMass, 8 rest lengths indexed by pattern slot | the slot index is the pattern; topology links need their own table |

Overlaps found: (1) Chain / Grid / Bend in the solver duplicate Topology; (2) collision is a separate pass that
the solver can undo; (3) the GPU kernel has its own copy of the pattern table.

## 2. The contract

Constraint **only corrects positions** (and the velocity that follows from the correction). It does not make
links (Topology does), add forces (Update and Field do), or draw (renderers do).

### Takes

| Input | From | Meaning | When missing or empty |
| --- | --- | --- | --- |
| **Points** | the point source of the linked topology: a CPU / GPU particle system, a Point Set (Attribute graph), a shared Point Set (#201), the points a Field remembers | which points move | no source → the Constraint does nothing |
| **Links** | one or more **◆ topology names** (Topology pillar), each with a class: **Stretch** or **Bend** (its own compliance) | which points must keep their distance | no link → the point keeps the position its source gave it |
| **InvMass** | Attribute `InvMass` (Float) of the points; particles write it in Spawn as before | 0 or less (or not finite) pins the point; otherwise its weight | 1 for every point |
| **Rest length** | Attribute `RestScale` (optional, Float) | multiplies the captured rest length (1 = as captured); lets a ring shrink or a rope tighten | 1 |
| **Acceleration** | an explicit vector input (a constant, or a Field's value at the point read through a Field pin) — **only for points the Constraint owns** (§4) | the motion of owned points between steps | 0 (owned points only move by the links and their pinned anchors) |
| **Settings** | the Constraint's own constants | Iterations 1–32, Substeps 1–8, Compliance, Bend Compliance, Damping 0–1, Break Stretch (0 off, > 1) | stage 1 defaults |

### Gives

| Output | To | Meaning |
| --- | --- | --- |
| Corrected position and velocity | **particles**: written back to the system (as today) | the same particles, now constrained |
| A **constrained Point Set** named by the Constraint (`Output name`) | Topology (as a Source), Draw (Direct Draw / Direct Ribbon via Point Order), Effect (Point Set reads), other Constraints | for every non-particle source (§4) |
| **Tension** per point | Attribute `Tension` (Float) on the output (particles: a custom channel readable by Particle Stage Input → Read Attribute) | the largest `|d| / rest − 1` of the point's live links in the step (0 when it has none) |
| **Link broke** | an Event Point per broken link (`event-points.md`): position = the link's midpoint, its two point ids as attributes | readable by Point Set Count / Sample like any Event Point source |

### Where it runs (the one order)

The order inside an effect step is fixed in one place (`dependency-graph.md` §6):

```
Field capture (frame-start snapshot of World / Local Fields)
→ Spawn / Update of each particle system (reads Fields)
→ Constraint (reads: its points as Update left them; its links as Topology built them at the END of the
  previous step; Attributes of this step)
→ Topology update (strips and links from the constrained positions)
→ Point Set publish (constrained Point Sets, shared publishes)
→ draw
```

- Field, Topology and Constraint read each other in a loop (a Field reads constrained particles, a Constraint
  reads Topology links, a Topology reads constrained positions). The loop is broken the same way everywhere:
  **a stage that runs later in the order is read as the previous step's value.** Constraint reads the links
  Topology built at the end of the previous step; a newborn particle is linked from the step after its birth.
- Constraint does not reorder anything. Several Constraints in one scope run in their compile order (the
  order of their names), each on the positions the previous one left.
- Across effects (World Constraints on shared points, §6) reads see the frame-start state like every shared
  channel; a World Constraint's output is one frame late for other effects by design.

## 3. Links come from Topology

- The Topology pillar gains an explicit exit: for each ◆ name, besides its strips, the **link list** — the pairs
  of **stable point ids** the rule joined in this update (consecutive points of a strip; the closing pair of a
  closed strip; each pair of Spatial / Propagation; each Link To of Custom). Strips and links come from the same
  rule run, so they never disagree. Rules without point pairs (Radial: centre to point; Trail: history) give no
  links; linking a Constraint to them is a compile error.
- **Stable ids**: particles use their spawn id; Point Set points their index in the set (Sort Points keeps the
  strip in the id's high word, #183); shared points their registry slot (`shared-point-sets.md` §5); Field
  points their remembered slot. An id is never reused while the Constraint holds state for it.
- Grid (cloth) is two Custom topologies — `Link To = Index + 1` inside a row and `Link To = Index + Width` —
  linked to the same Constraint as Stretch; a bend net is the same with `+2` / `+2 Width` linked as Bend. The
  solver's Pattern, Strand, Width and Bend settings are removed (prerelease: no old-format reader; the rope
  and cloth samples are rebuilt).
- A link that appears is captured (rest = the distance between both ends, × RestScale) the first step both ends
  are alive in it. A link that disappears from the topology is forgotten (a Spatial link between two sparks
  comes and goes). A broken link stays broken while both ends live, even if the topology gives it again.

## 4. State: who owns it

- **Particle source:** state lives with the particles as today (PrevPosition, InvMass in custom channels). The
  per-link state (rest length, broken flag, λ) moves to a **link table** owned by the Constraint, keyed by the
  sorted id pair, so any number of links per point (up to the limit) and any topology work. The table is
  reserved at system creation; a step does not allocate.
- **Non-particle source** (Point Set, shared points, Field points): the Constraint **owns** a position and a
  velocity per point id. A point it sees for the first time starts at its source position with velocity 0. A
  pinned point (InvMass ≤ 0) follows its source position every step (so a ring held by an animated Point Set
  moves with it). A point that leaves the source is dropped. Each step: `v += a·dt`, predict `x + v·dt`,
  solve, then `v = (x − x_start)/h · (1 − damping)` — the same XPBD step as particles. The owned points are
  published as the Constraint's **constrained Point Set** (§2 Gives), in the source's id order and with the
  source's attributes plus `Tension`.
- The solver itself (XPBD, Jacobi, owner-side, relaxation ω = 1.5 / D with D the largest link count of a point
  in the step) is unchanged (`constraints.md`).

## 5. Collision and pins in the same iterations

The Collide nodes stay in Update (they are particle forces and responses). For points the Constraint moves, the
last iteration of every substep re-applies the **pins** (InvMass 0 → source position) and the **collision
shapes the Constraint lists** (Plane / Sphere / Box with the same parameters as the Collide nodes), so a link
cannot pull a point through a wall. The shapes are explicit inputs of the Constraint (not read from Update).

## 6. World and Local (#202)

- **Local Constraint**: in the effect's Local column (Field / Topology / Constraint triangle). Its points are
  this effect's particles or Point Sets; it runs inside the effect's step at the place in §2.
- **World Constraint**: in the shared effect world, on shared points (#201). It runs once per frame in the
  shared world's advance, after the shared sets are built and before effects read them, and publishes its
  constrained set under a shared name (category `points`, `dependency-graph.md` §2). Example: one World
  Constraint sways the chains of every chandelier in the level.
- Stage B and C build Local Constraints; World Constraints follow #201's library stage (they need the shared
  world to own Constraint state).

## 7. CPU, GPU, limits, determinism

| | CPU | GPU |
| --- | --- | --- |
| Points | particles; Point Sets, shared and Field points (owned state) | GPU particles |
| Links | the link list of a CPU topology (Core runs the rule on the step-start points) | the link list of the GPU topology (W6-2 kernels write pairs into a link buffer) — stage C |
| Links per point | 16 | 8 (scratch rows) |
| Links per Constraint | 262144 | capacity × 8 |
| Points | the system's capacity / 65536 owned | capacity |
| Iterations × Substeps | 32 × 8 | 32 × 8 |

- **Determinism:** the link table is sorted by id pair and the solver is Jacobi with a fixed order per point, so
  a step gives the same result on every platform and CPU / GPU agree within float precision (the stage 1
  parity rules in `constraints.md` still hold, with "links from the pattern" replaced by "links from the
  topology").
- Unreal, Unity and Godot add nothing: the CPU solver is Core; the GPU kernels are Shader SDK modules.

## 8. Unconnected and invalid

| Case | Result |
| --- | --- |
| No Links | warning in Problems; the Constraint does nothing |
| A ◆ name that does not exist / is not on the same point source | compile error naming the Constraint and the name |
| A ◆ name of a rule without links (Radial, Trail) | compile error |
| Empty topology this step | nothing moves this step |
| InvMass / RestScale not written | 1 |
| Non-finite position, rest or correction | as stage 1: the point keeps its source position for that pass |
| More links than the limit | compile error when known; at runtime the links past the limit are ignored and counted (statistics) |

## 9. Defaults picked (the user may change them)

1. Constraint reads the topology's links from the end of the previous step (one-step delay; no second topology
   run inside the step).
2. A link that disappears from the topology is forgotten; a broken link stays broken while both ends live.
3. Bend is not generated by the solver: it is a second topology linked with the Bend class.
4. Owned (non-particle) points move only by an explicit Acceleration input (gravity is a constant input) and
   their pinned anchors.
5. Tension and Link broke are outputs of every Constraint (no switch).
6. Several Constraints in a scope run in name order.

## 10. Stages

- **A** (this note).
- **B (CPU):** Topology link list (Core) for Chain, Point Order, Spatial, Propagation, Shortest Path edges and
  Custom; the Constraint node takes ◆ names (Stretch / Bend) instead of Pattern; the link table; InvMass /
  RestScale by Attribute; owned state for Point Sets with the constrained Point Set output; pins and listed
  collision shapes inside the iterations; Tension and Link broke; samples (rope and cloth rebuilt, a Point Set
  ring as a rubber band drawn by Direct Ribbon); .NET and native tests; docs EN+JA.
- **C (GPU + engines):** GPU topology link buffer, GPU solver reading it (the pattern table removed from
  `GpuConstraint.lsl`), parity test, three engines.

## Progress

- 2026-12-15: stage A written.
- 2026-12-15: stage B (CPU). Topology rules record id-pair links (`LiberaRibbonTopology::links`: Chain, Point Order incl.
  the closing pair, Spatial, Propagation, Shortest Path, Sequential, Custom; Trail and Radial none). The particle
  Constraint Solver names ◆ Stretch/Bend topologies; the compiler adds one hidden Topology Points set
  `_libera.constraint.<topology>#<branch>` a merged branch, and the solver (op 0xC1) reads their links. `ConstraintCore`
  is the one XPBD Jacobi solver (link table by id pair, rest captured on first bind, RestScale a point, Collide Plane in
  the iterations, Tension a point). Pattern/Strand/Width and `ConstraintPattern` removed; rope (Chain) and cloth (two
  Custom Topologies merged, plus a bend pair) rebuilt. Point Sets: `PointSetConstrain` (Constrain Points) makes the
  Constraint own the set (`ConstrainedPoints`, LFPS suffix after the sort; stepped after the library refresh, before
  the Point Set topologies are built) and publish the constrained set under the set's name; InvMass/RestScale read and
  Tension written through Point Attributes columns. Sample DirectRubberBand; tests `--constraints`,
  `--constrain-points`, `liberafx_constraint_parity_tests`, `liberafx_constraint_tests`. Not yet: Link-broke Event
  Points, GPU (stage C).
- 2026-12-15: stage B made landable: full .NET suite, past assets re-frozen (rope, cloth) and DirectRubberBand frozen,
  Unreal build + automation, Unity and Godot (77 smokes) green.

### Stage C plan (landable)

Progress (worktree feat/193-constraint-pillar, WIP commits c33c04ea, 6b53d7fd, fa8916f6):

- [x] Shader: GpuConstraint v2 (Reset / Gather / Link kernels, link words in the particle, Tension, RestScale, Collide
  Plane, relaxation 1.5 / max degree); GpuTopologyCustom identify bit (Layout.w bit 1). Link topologies are extra
  publish-only topology draws (`links` 1 Stretch / 2 Bend) built with the identify bit, so GpuTopology needs no new
  bindings. Native parity test (CPU vs GPU on topology links) and the C# twin pass.
- [x] Model and services: `GpuConstraintSettings` StretchTopology / BendTopology / Collide Plane (Pattern etc.
  removed); `GpuConstraintLinks` binds the routes (one draw a merged branch, 8 draws a system) and delivers the link
  draws; C ABI `LiberaGpuConstraints` and `LIBERA_GPU_TOPOLOGY_LINKS(_BEND)`; Core payload checks; editor card, MCP
  text, translations EN/JA; `--gpu-constraints` passes with topology fixtures.
- [x] Engines: Unreal, Godot (builds) and Unity code paths (Links buffer, link passes after the topology builds).
- [x] Engine cloth checks: Godot and the twin took the pinned row's vertical rests after two steps of fall (0.108)
  while Unreal spawned the burst in the Play frame (rest 0.103), so the checks first left those links out. #224 made
  every engine run Core's start step at Play (time-determinism.md, "Start step"); the checks count the pinned row's
  vertical links again at their original 12 % limit, and all three engines measure the same worst link, 6.911 %.
- [x] Engine runs (2026-12-15, Select-Tests -Base main -Run -IncludeEngines): Unreal 130/130, Godot all smokes, Unity
  all verifications but the URP decal check (the scratch project has no URP package); the three engines agree on rope
  2.67 %, cloth 6.91 %, rules 0.048 %. Docs EN/JA, operator skill, feature graph, Select-Tests -Check done.


What the GPU side has today: `GpuConstraintSettings` (Pattern/Strand/Width/Bend) and `GpuConstraint.lsl` derive a
particle's eight partners from its spawn id (`LiberaConstraintPartner`); a particle stores its bound spawn id, its
step start and eight rest lengths in hidden custom attributes. The GPU topology (`GpuTopology.lsl`, W6-2) writes only
draw geometry (Points, Segments), driven from the ribbon draw in each engine.

1. **Link buffer from the GPU topology.** `GpuTopology` Build (and `GpuTopologyCustom`) also appends each joined pair
   as two spawn-id words to a `Links` rwBuffer (count in a counter word, capacity = the constraint's link capacity),
   the same rules as the CPU `addLink` (Chain, Spatial, Propagation, Shortest Path, Sequential, Custom; Trail and Radial
   none). Spawn ids, not slots, so a recycled slot never inherits a link.
2. **Bind kernel instead of the pattern.** A new `Link` kernel in `GpuConstraint.lsl` walks the link buffer of the
   previous frame and writes the partner spawn ids into the particle's eight link slots (atomic slot claim at both
   ends; a link past eight is dropped and counted). A slot whose partner is no longer in the list is released unless
   broken, matching the CPU lifecycle (forgotten / broken stays broken while both live / dead end dropped). The slots
   store the partner id next to the rest length (hidden attributes `__ConstraintLink0/1` as uint4 + the rest rows).
   Solve reads partners from the slots; `LiberaConstraintPartner` and the degree from the pattern go (degree = the
   particle's live slot count, relaxation 1.5 / max degree as on CPU).
3. **Settings.** `GpuConstraintSettings`: `StretchTopology`, `BendTopology` (◆ names of GPU topologies over this
   system), Collide Plane (normal, offset) and the existing solver settings; Pattern/Strand/Width/Bend removed
   (prerelease). Validation codes renamed accordingly. Collide Plane projected inside Solve, as on CPU. A Tension word
   written in Finish.
4. **Engines.** The order per frame stays Begin → Update → Link → Solve × passes → Finish, with the topology Build of
   the previous frame feeding Link (one-step delay, the CPU contract). Each engine binds the topology's `Links`
   buffer to the constraint dispatch: Unreal (`LiberaGpuConstraints.*`, RDG), Godot (`LiberaFxGodotGpuConstraints.*`),
   Unity (`LiberaGpuConstraints.cs`, `LiberaGpuParticleRuntime.Constraints.cs`). A system whose constraint names a
   topology that no draw builds needs the topology built anyway (the constraint is a reader).
5. **Tests.** The C# twin (`Gpu/LiberaGpu.Core.Tests` ConstraintTests) reads links instead of the pattern; the
   GpuConstraintSamples rope/cloth use a Chain / Custom GPU topology; `--gpu-constraints`; engine tests
   `Libera.Runtime.GpuConstraints`, `gpu_constraint_smoke`, `LiberaGpuConstraintVerification` (Unity batch:
   `Time.captureFramerate = 60`); CPU/GPU parity within float precision on the rope.
