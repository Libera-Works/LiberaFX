# Constraint as a domain (#193)

Status: contract written 2026-12-15 (stage A). Stage B (CPU) and stage C (GPU, three engines) are done but for the
three parts planned in §11 (decided 2026-12-20); progress is recorded at the end. §13 (2026-12-24, #469) replaces the place of a
particle's Constraint and Topology with the stage **Connect** (Core and CPU built, GPU next). The stage 1 solver (#108, `constraints.md`) stays the algorithm; this note
changes **where its inputs come from and what it gives**, so Constraint works on points from any source and
holds none of another domain's jobs (`.agents/skills/liberafx-new-feature`).

## 1. What the stage 1 solver does today (investigation)

| Part | Today | Problem against the domain rules |
| --- | --- | --- |
| Points | CPU particles of one system (Update op 0xC1, gone with #469); GPU particles (program `Constraints` section) | particles only |
| Links | built **inside the solver** from spawn order: Pattern Chain (Strand) / Grid (Width), Bend = links two away (`partnerIndex` in `LbCpuParticleConstraints.cpp`, the same table in `GpuConstraint.lsl`) | a second copy of Topology's Chain; Grid exists nowhere else |
| Rest length | captured the first step both ends are alive | — (kept) |
| Pin / weight | `InvMass` written by Spawn (custom channel; GPU attribute) | — (kept, now read as an Attribute by name) |
| Forces | none inside the solver: Update and Field already moved the particles | — (kept) |
| Collision | Collide Plane / Sphere / Box / Scene Depth run inside Update, before the solver | a pin and a collision can fight: the solver moves a particle back into a wall |
| Output | positions and velocities written back to the particles | non-particle points cannot be constrained |
| Break | a link past `Break Stretch × rest` breaks for good | not visible to other domains |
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
| **Links** | one or more **◆ topology names** (Topology domain), each with a class: **Stretch** or **Bend** (its own compliance) | which points must keep their distance | no link → the point keeps the position its source gave it |
| **InvMass** | Attribute `InvMass` (Float) of the points; particles write it in Spawn as before | 0 or less (or not finite) pins the point; otherwise its weight | 1 for every point |
| **Rest length** | Attribute `RestScale` (optional, Float) | multiplies the captured rest length (1 = as captured); lets a ring shrink or a rope tighten; a negative value counts as 0 | 1 |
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

The order inside an effect step is written in one place: `dependency-graph.md` §6.

- Field, Topology and Constraint read each other in a loop (a Field reads constrained particles, a Constraint
  reads Topology links, a Topology reads constrained positions). The loop is broken the same way everywhere:
  **a stage that runs later in the order is read as the previous step's value.** Constraint reads the links
  Topology built at the end of the previous step; a newborn particle is linked from the step after its birth.
- Constraint does not reorder anything. Several Constraints in one scope run in their compile order (the
  order of their names), each on the positions the previous one left.
- Across effects (World Constraints on shared points, §6) reads see the frame-start state like every shared
  channel; a World Constraint's output is one frame late for other effects by design.

## 3. Links come from Topology

- The Topology domain gains an explicit exit: for each ◆ name, besides its strips, the **link list** — the pairs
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
Built as Constraint Shapes: §12.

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

## 11. Plan for the open parts (2026-12-20)

Three parts are left of #193. The user decided every choice on 2026-12-20; the option that was not taken is kept beside
the one that was.

### 11.1 Link broke: an event when a link breaks

The contract (§2 Gives) already promises an Event Point per broken link. A spark or a snap sound where a rope tears is
then an ordinary Event Points reader.

**Choice 1 - how the event is picked.** Decided: (a).
- (a) The **Event Points** card gets a fourth Events value, **Broken links**. The card's source list also
  offers the Point Sets that have Constrain Points, for this value only. "Deaths and Emit Event" keeps its meaning.
- (b) A new card **Broken Links** in the Attribute Graph. Clearer name, but a second card that does what Event Points does.

**Decided (2026-12-20, follows from §2) - what one event point carries** (was choice 2). Position = the middle of the
link; Normal = the direction from the end with the lower id to the other; Color = the mean of both ends; UV0 = (how far it
was stretched, as Tension; a random number); UV1 = (rest length; 0). The two point ids are Float attributes `PointA` and
`PointB`: the point's index in the Point Set (what Point Set Sample's Index takes; a place in a strip would not name
one point), the spawn number for a particle (exact up to 16,777,216).

**Choice 3 - the line that is drawn over a broken link.** Decided: (a). Today the topology does not know of the break: a snapped
rope's ribbon still spans the gap.
- (a) The Constraint hands its broken links to the topologies it takes links from, and those start a new
  strip there, so the ribbon tears where the link broke. In the same frame (the plan said one frame
  late): the line is built for drawing after the Constraint has run. CPU first.
- (b) Leave the line; the author hides it by other means.

| | |
| --- | --- |
| Order in a frame | The link breaks in the Constraint of frame N; event readers see it in frame N + 1, like a death. |
| Repeats | One event per link. A broken link stays broken while both ends live, so it cannot fire twice. |
| Order of events | By id pair, not by the iteration that found them: the same on every platform. |
| CPU | `ConstraintCore` records the pairs of this step; the event recorder writes them. Nothing runs when no card asks. |
| GPU | Second landing. The end with the lower id owns the link and writes the event into the system's event buffer, which grows by 8 events a particle when the card asks for links. Event Spawn (#212) stays not combinable with Constraints. |
| Limit | 4096 events a system or Point Set a frame, as today; the ones later in that order are dropped and counted. |
| Errors | Broken links on a source without a Constraint, or with Break Stretch 0: compile error naming both cards. |
| Engines | CPU: none (Core). GPU: the buffer size and one more binding in each engine. |
| Tests | Native: one event a link, order, cap, reuse; CPU against GPU on one rope. .NET: card, errors, unchanged bytes when unused. Three engines: the GPU rope that breaks. |

### 11.2 A chain on shared points that a World Field's wind moves

Every chandelier in the level gives its chain's points to one shared name; one effect owns them all, lets the wind move
them and draws them. Missing today: Constrain Points refuses shared points, and it knows only a constant Gravity.

**Choice 4 - how the wind gets in.** Decided: (a).
- (a) Constrain Points gets **Field** (none, or a ◇ World Field) and **Field Strength** (1). The Field is read
  at each owned point where it was at the start of the frame, times Strength, and added to Gravity.
- (b) A Field pin fed by nodes, so the author can do math on the value. More freedom, but the card needs a graph of its
  own that runs per point and frame; it can be added later without changing (a).

Point Attributes cannot carry the wind: they are worked out when the set is built, not every frame.

**Choice 5 - what makes one chain end and the next begin.** Decided: (a).
- (a) Each Point Source in the level is one chain, in the order of its points. A Point Source whose ids have
  a strip number in the high half gives several chains.
- (b) A registered attribute (for example `Chain`) names the chain. Works across sources, one more thing to set up.

**Choice 6 - a chandelier is destroyed.** Decided: (a).
- (a) Its chain disappears from lines and links in that frame. The points still read `Alive` 0 for the 120
  advances of grace, so a reader can fade something else out.
- (b) The chain hangs where it was until the grace ends.

| | |
| --- | --- |
| Order in a frame | Shared points in → Fields as of the frame start → Constraint → Topology → draw (§2). |
| State | A point's position and velocity follow the point, not its slot: a slot used again by a new point starts afresh. The published order may change; the chain does not jump. |
| Pins | `InvMass` as a registered attribute of the shared name: 0 at the hook, which then follows the chandelier. |
| Limit | 65,536 points, 262,144 links, 16 links a point (§7); a longer shared name is cut and counted as today. |
| Errors | A ◇ name that does not exist, or a Scene Depth Field (the only one with no force): compile error naming the card. |
| GPU | Not in this part: GPU particles have no shared points to own. |
| Engines | None in the runtime (Core); each gets one test scene. |
| Tests | Native: wind moves the chain, pins follow, remove and add, slot reuse, results independent of publish order. .NET: card and errors. Three engines: the sample with two chandeliers, one removed. |
| Sample | `DirectSharedChains`: two or more chandeliers, one World Field, one effect. |

### 11.3 Constraint in the World and Local triangles

**Choice 7 - what World and Local mean for a Constraint.** Decided: (a).
- (a) The points decide: a Constraint on shared points is **World**, one on this effect's own points is
  **Local**. One effect then sways every chandelier's chains, as §6's example asks. No new runtime.
- (b) Build §6 in full: the shared world owns the Constraint and publishes its result to every effect. It needs effects to
  publish their own points first (`shared-point-sets.md` §9), so it would be an issue of its own. (a) does not block it.

**Left out on purpose:** the result of a World Constraint cannot be read by other effects. Only the effect that holds the
card sees the constrained points. If it is wanted, it is an issue of its own, after effects can publish points.

**Choice 8 - where the Constraint is edited.** Decided: (a).
- (a) Constrain Points stays in the Attribute Graph, where the points are. The triangle's Constraint tile shows
  how many there are and an **Edit** button that opens the Attribute Graph on the card (a list when there are several).
- (b) A Constraint graph of its own in World and in Local, like Field and Topology. More alike, but a graph that holds one
  card, and every existing project moves.

Follows from earlier decisions, no question:
- Arrows Field → Constraint, Topology → Constraint and Constraint → Topology; only used ones are strong (#245).
- A Constraint Solver inside a particle is not listed at the root, as a particle's Topology Graph is not (#202).
- The small order text reads Field → the effect step → Constraint → Topology (§2).
- The Attribute Graph belongs to the root scope, so only the root's Local triangle can show a Constraint.

Editor only: no engine, package or runtime change. Tests: .NET `RootFlow` (counts, arrows, World or Local) and a UI check
of the tile and its button.

### 11.4 Order of work, each part lands alone

1. Reused worlds and new points (done, see Progress): no choice, wrong results today.
2. The triangle (choices 7, 8). Editor only.
3. Broken links on the CPU (choices 1, 2), then the torn line (choice 3).
4. The shared chain: shared points in Constrain Points (choices 5, 6), then the Field (choice 4), then the sample.
5. Broken links on the GPU, three engines.

The collide shapes inside the iterations (§12) come after 3 and before 4.

## 12. Collide shapes inside the iterations (2026-12-20)

§5 promises the shapes "with the same parameters as the Collide nodes". The user decided on 2026-12-20 how they are set.

**Choice 10 - how many shapes.** Decided: **a small card of its own for one shape**, the **Constraint Shape** card, placed
as often as needed, at most 8 a Constraint. Constrain Points stays one a Point Set and the Constraint Solver one a system.
(One of each shape as fields of the Constraint card lost: two balls would be impossible. A list inside the card lost: a
new kind of control.) Where the card sits:

| Place | How |
| --- | --- |
| Attribute Graph | In the chain of the Point Set, between its source and Point Set Output, as Point Attributes. The wire says which Point Set it belongs to. |
| CPU particle | In the particle's own **Constraint graph**, above the Constraint Solver (see below). |
| GPU particle | An **Add shape** button in the Constraints section, one card a shape in the style of that section. |

| Field | Default | Meaning (as on the Collide nodes, `collide-shapes.md`) |
| --- | --- | --- |
| **Shape** | Plane | Plane, Sphere or Box. |
| **Normal**, **Offset** (m) | (0, 1, 0), 0 | Plane: points stay on the side the normal points to. |
| **Center**, **Radius** (m) | (0, 0, 0), 0.5 | Sphere, in the points' space. |
| **Center**, **Half size** (m) | (0, 0, 0), (0.5, 0.5, 0.5) | Box, aligned with the axes of the points' space; a negative size counts as 0. |
| **Inside** | off | Sphere and Box. Off: points stay outside. On: points stay in it. A point in a solid box leaves through the nearest face (ties x, then y, then z). |

- A point touches as on the Collide nodes: the same normal and the same distance, then it is pushed along the normal.
- Pins never move, and only points with a live link are held.
- Order in an iteration: links, then the shapes in the order of their cards. The last one wins where two disagree.
- No **Bounce**: the shapes only correct positions (§2). A bounce belongs to the Collide node in Update.

**The particle's Constraint graph.** The user decided on 2026-12-20, when they saw the shapes as nodes in the Signal chain of
Update: no math node ever goes between the Constraint cards, so they are cards that run from top to bottom, as in Topology.
It replaces the "node in the Signal chain" of choice 10.

- A CPU particle has a hidden container `ParticleConstraintLayer` in its child graph, like `ParticleTopologyLayer`. Its Flow
  shows it as a card between Update and Topology, which is the order of the step (§2). It opens in the card flow of the
  layers: Constraint Shapes above, the one Constraint Solver at the bottom, joined by the port type `Constraint`.
- The graph holds nothing else but the matrices that place shapes (#461; node place and graph layer `constraint`). InvMass and RestScale stay in Spawn and Update,
  because math belongs there. No solver in the graph = no Constraint; a shape without a solver is a compile error.
- It is made when it is first opened. A Constraint always runs. (That is not new: a stage has no If branches.)
- The compiler puts the solver behind the last Particle Stage Output of Update (`LowerConstraintLayer`), so a package has the
  same bytes as with the solver in Update, and the engines did not change.
- Point Sets keep Constrain Points and its shapes in the Attribute Graph, which flows from top to bottom already. GPU particles
  keep their Constraints section with Add shape.
- Projects saved before this are refused, and the message says what to make again. The script that moved the cards is deleted
  (2026-12-22, user: projects of a preview are not carried over).

**A shape that moves** (#461, decided by the user on 2026-12-24). A Constraint Shape has a **Matrix** pin, and a moving shape
pushes with its own speed.

- The matrix nodes sit next to the shape (Owner Matrix, Transform, Compose Matrix, Matrix Multiply), as in a Local Field graph.
  `ConstraintMatrixLowering` moves them into the graph of the effect first of all, so Owner Matrix routing and the place of a placed effect
  treat them as any other node. A shape's four rows are values of the effect's program; the table names them (kind | 8).
- The world reads the rows once an advance, before anything steps. Between the last matrix and the new one the elements go
  in even parts over the substeps, and the axes are made unit length and at right angles again. So a point that is hit gets the speed of the
  shape by its position alone, and nothing is added to a velocity.
- Friction takes its share from the sliding against the surface: the shape's own motion at the point is taken off first. At
  friction 1 a point lies still on the moving shape.
- The first step of a life has no motion. A shape without a wired pin costs and gives what it did before, bit for bit.
- Left out: GPU particles (their shapes are settings of the Constraints section, with no pins), and values that change by
  other nodes than the four above.

**Choice 9 - Radius and Friction.** Decided: (a). The Constraint card gets **Collide radius** (m, 0) and **Collide
friction** (0 to 1, 0) once for all its shapes. Radius keeps a thick rope's surface out of the ball, not only its middle
line. Friction keeps a cloth on a ball. At 0 both do nothing. The Collide nodes take friction once a step, so here it is
taken once a substep, from the sliding part of the point's motion in that substep, after the last iteration:
share = 1 - (1 - friction)^(1 / Substeps). A step then loses the same share at any Substeps and any number of Iterations.

**Limit.** At most 8 shapes a Constraint: one shared constant, so that raising it is one change. The compile error names
the limit and the card. The limit is about time, not room: every shape is tested for every point in every iteration.
Measured for the Plane on the CPU (10,000 points, 8 iterations, a shared machine): the solve takes about 2.4 ms and the
Plane adds 0 to 4 %. Sphere, Box and the GPU are measured when they are built.

**The Collide Plane fields go away.** The conversion script moves them into a Constraint Shape card, so that there is one
way to set a plane. No shipped sample and no past asset uses them.

**Build.** CPU: `ConstraintCore` and its two suffix / op layouts, with the contact taken from the one function the Collide
nodes use. GPU: the same contact in `GpuConstraint.lsl`. Its constants fill 112 of the 128 bytes that Godot's push
constants allow, and a shape needs 32, so the shapes go into a small buffer in all three engines. Solve reads it in the place
of the topology's points, which only Gather reads, so the shader has no binding more. The buffer is made and bound only when a
Constraint has a shape: one without costs nothing more. Tests: each shape inside and outside, two balls,
a pin in a shape, the limit, CPU against GPU, one rope over a ball in three engines.

### RestScale on CPU particles

Decided 2026-12-20 (choice 11, (a)): §2 lists RestScale for every point, so CPU particles have it too. Particle Stage
Output has an advanced **RestScale** pin beside InvMass, and Particle Stage Input reads it. A system that uses either has
one more custom channel, just before the solver's five, and the record of its Constraints says so: the runtime knows the
channel when it loads the package and starts it at 1. A system that does not use RestScale compiles to the same bytes as before. On GPU particles Spawn
writes 1 to a declared RestScale that the author does not write, as for InvMass; it was 0, which shrank every link.

## 13. The stage Connect (#469)

**Decided by the user (2026-12-24).** The stages of a particle are Emission → Spawn → Update → **Connect** → Renderer. In
Connect, a "+" as on the renderers adds **Topology** and **Constraint** cards, any number in any order, and they run from top
to bottom. There is no pre / post setting and no automatic order. A Constraint uses the Topologies above it; if there is
none, its card says why. Ribbons always draw at the final places. More than one Constraint a particle is allowed, and one
must not cost more than today. CPU and GPU (three engines) land together. Words for the cards and the manual: *join → the
Constraint corrects → a line is drawn on the corrected particles* (つなぐ → Constraint が直す → 直った粒に線を引く).

**Choices C1 to C8: decided by the user on 2026-12-24, all (a).** The other options stay below with their reasons.

### 13.1 What a trial showed (CPU, commit 23edb5301)

| Links decided from | Mean live links in a net (Spatial, 8 runs) | A new particle's link |
| --- | --- | --- |
| the end of the previous step (today) | 233 | rest length after one step of free motion: 0.40 m behind a leader at 12 m/s |
| where Update has just moved the particles | 202 | the distance at birth: 0.20 m |
| the start of the step, new particles at their birth place | 233 | the distance at birth: 0.20 m |

Update's motion is not corrected yet. A rule by distance then drops the links that the Constraint was about to pull back.

### 13.2 The cards

**C1 - what a Topology card holds.** **Decided: (a).**
- (a) One Topology Graph a card, as today's graph: one or more Topology Outputs (◆). The card shows its ◆ names. Two nets that
  belong together (Stretch and Bend of a cloth) stay in one card.
- (b) One ◆ a card. Simpler to read, but a cloth needs two cards for one step, and Merge works inside one graph only.

A ◆ name stays unique in the effect, so readers (Ribbon, Topology Points, Fields) keep choosing by name, not by card.

**C2 - the GPU particle's Constraint.** **Decided: (a).**
- (a) The same Constraint card and graph as the CPU particle (Shapes above, one solver). Both particle kinds then have one stage,
  one view and one description. The Constraints section of the GPU inspector and `GpuProgram.Constraints` in the project go
  away; the compiler fills the same settings from the card.
- (b) Keep the section and give it a list. Less work now, but two ways to say the same, and the order has to be kept twice.

A Constraint card still holds one Constraint Solver. Two solvers are two cards.

**Files.** One hidden container `ParticleConnectLayer` in the particle holds the containers `ParticleTopologyLayer` and
`ParticleConstraintLayer`; their order in it is the order of the cards, and moving a card moves the container, so its id stays.
The tracked projects (samples and `Tests/PastAssets`) are converted once: Topology first, then Constraint. The script is
deleted in the same batch, and a project saved before is refused with a message that says what to make again (projects of a
preview are not carried over, user, 2026-12-22). Format versions stay 1. The package's particle section gets the list of
Constraints, and the solver's settings leave the Update program (op 0xC1 goes), so that no particle carries them any more.

### 13.3 From which places a Topology card reads

**C3.** **Decided: (a)**, one rule for every card: **a Topology joins the particles at the places where the last Constraint
left them.** For a card with no Constraint above it in the stage, those are the places at the start of the step, with new
particles at their birth place. Below a Constraint they are the places it has just corrected.

| | The author sees |
| --- | --- |
| (a) the last corrected places | The net of today. The first card joins the same pairs as now, plus the new particles. A card below a Constraint sees its result in the same step. |
| (b) the current places, literally from top to bottom | Easier to say ("after Update"). A net by distance loses 13 % of its links in the trial. Below a Constraint: the same as (a). |

(a) needs one sentence in the manual, because the first card stands below Update. It changes nothing for rules that
only count (Chain without Max Segment). The other attributes of a particle that a Custom Topology reads come from the same
moment as its place.

A card that no Constraint below it reads does not run in the step at all: a ribbon applies the rule itself, at the final
places, as today. So a particle with only a Topology card costs what it costs now.

**C4 - the ribbon of a ◆ that a Constraint uses.** **Decided: (a).**
- (a) As today: the rule is applied again at the final places. For a rule by distance the drawn pairs can differ from the held
  pairs for a step.
- (b) Draw the held pairs at the final places. Exact, but Trail, Radial, Interpolate and the shape of strips need the rule
  anyway, and the GPU would keep the links buffer for drawing.

### 13.4 Several Constraints

Each Constraint card owns its links: rest lengths, broken links and multipliers, by id pair, as today. One solver runs after
the other, each from the places the one above left. Where two disagree, the lower one wins; links that must agree belong in
**one** Constraint (Stretch, Bend, Merge). `InvMass`, `RestScale` and the start of the step belong to the particle and are shared.

- **Velocity: no choice.** Each Constraint sets the velocity of the particles it holds, as today, so the lowest one that holds a
  particle decides. One update at the end would give other results than today for a single Constraint with Substeps above 1.
- **Tension** is the largest of all Constraints. **Broken links** events come from all of them: in the order of the cards, then by id
  pair.
- **Shapes** act only inside their own Constraint, at most 8 each. A Constraint below one with a floor can push a particle through
  that floor. The manual says so with the way out: put the same Shape into both.
- **Identity:** the id of the card. The state lives as long as the running effect. An edit that rebuilds the effect starts it afresh,
  as today, so moving a card keeps its settings and links to ◆, not its broken links.

**C5 - a broken link and the Topologies below.** **Decided: (a).**
- (a) A break belongs to the Constraint and to the ◆ it uses: the ribbon of that ◆ tears there. A Topology below may join
  the two particles again, and that is a new link of another Constraint.
- (b) A break forbids the pair to every card below. Then a net made anew after a tear could never close.

**C6 - the rest length of a new link.** **Decided: (a), if a net does not get worse. It does, so (a) holds for new particles only, which is (b).**
- (a) The distance at which the Topology joined the pair (13.3), for new and old particles alike.
- (b) Only for new particles; two old particles that find each other keep today's rule, the distance after Update's motion.

Measured in step 2 (CPU, a net of 108 particles, Spatial, 480 steps, 9 runs at 56 to 64 steps a second, mean ± deviation):

| | Before Connect | (a) for all pairs | (b), kept |
| --- | --- | --- | --- |
| Mean live links | 235 ± 4 | 205 ± 3 | 234 ± 3 |
| Mean rest length of a new link | 0.335 m ± 0.006 | 0.379 m ± 0.001 | 0.338 m ± 0.005 |
| Mean stretch of the live links | 6.1 % ± 0.5 | 5.1 % ± 0.3 | 6.0 % ± 0.4 |

The radius of this net is 0.42 m. Two old particles are joined as soon as they come into it, before the step moves them closer.
With (a), 88 % of the new links after the first second rest at 0.35 m or more; before Connect and with (b) it is 37 % and 40 %.
A link that rests near the radius is lost at a small stretch, so the net has an eighth fewer links.

**A ◆ from further up.** When a Constraint uses a ◆ whose card stands above an earlier Constraint, the pairs are those of that
card, and the rest length of a new link is the distance where *this* Constraint starts from: the places after Update for the
first one, the places that the Constraint above left for a later one.

**In the package.** The list of Constraints is one record after a system's channels (length 0: none). A reader of a ◆ (Ribbon,
Topology Points, Event Points) holds a mask of the Constraints whose breaks cut it: bit k is the k-th Constraint that runs, bit
31 that one and all below it, so there is no fixed number of Constraints.

**New particles.** Their links exist from the step of their birth. They pull from the first step in which the particle moves:
on the CPU a birth step has no motion, so the solver leaves those links out (solving them took the start speed away). On the GPU a new
particle moves in its birth step, so it is solved in it.

### 13.5 GPU

```
Spawn → Begin → [Topology cards above the first Constraint → Reset → Gather → Link] → Update → Solve → Finish
      → for each further Constraint: [its Topology cards → Reset → Gather → Link] → Solve → Finish
      → topologies of the ribbons → draw
```

The first group runs **before** Update: there the particles stand at the start of the step and new ones at their birth place, so the
topology shaders need no second source of places. Solve captures the rest length of a link between two older particles after Update,
as before; Link takes the one of a new particle, at its birth place (C6, constant `FirstNew`: the first spawn id of this step).

| (b = topology branches, S = Substeps, I = Iterations) | Constraint dispatches a step | Particle buffer: extra write → read → write |
| --- | --- | --- |
| Today, 1 Constraint | 4 + b + S·I, and the link topologies | - |
| 1 Constraint | the same | 1 |
| 2 Constraints | 7 + b₁ + b₂ + S₁·I₁ + S₂·I₂, and the link topologies | 2 |

- **Memory:** a further Constraint needs 16 more words a particle (8 partners, 8 rest lengths). The Links and scratch buffers are
  shared, because each Constraint uses them up before the next one starts.
- **In the package:** `constraints` is a list in the order they run, each with its own link and rest words. A link topology names the
  Constraint it feeds (`constraint`) and the number of Constraints that run before it is built (`group`). A ◆ that two Constraints
  use is built once for each. The project holds no settings: the compiler reads the cards (`GpuConstraintLinks.WithCards`).
- **Tension:** the first Constraint's Finish starts it at 0, the later ones keep the larger value (constant `Further`).
- **Broken links:** the end with the lower spawn id records at most 8 a step, for all its Constraints together. More are not
  reported; the links break all the same.
- **Limit:** a particle builds at most 8 topologies on the GPU (ribbons, Topology Points and link branches together). It stays; the
  error names the cards.
- **Unity, Unreal:** the topology pass takes the part of the list it builds. **Godot:** topologies are recorded outside the
  simulation's compute list, so that list ends and begins once for each group, only for a particle with a Constraint.
- Constraints stay out of the shared pool step and of Event Spawn, as today.
- The torn ribbon of a GPU topology stays open (§11.1).

### 13.6 Errors

All stand on the Constraint card, stop the export and offer the way out as a button:

| Case | Message | Button |
| --- | --- | --- |
| No Topology above it | A Constraint needs links. Put a Topology above it. | Add a Topology above |
| Its ◆ stands below it | ◆ Rope links is below. A Constraint uses only the Topologies above it. | Move the Topology up |
| Its ◆ is from World or Local Topology, or of other particles | ◆ X is not in this Connect. Make it in a Topology card above. | - |
| Its ◆ joins no pairs (Trail, Radial) | as today | - |
| No ◆ chosen | Choose what it holds. | the list of the ◆ above |

The list of a Constraint shows only the ◆ above it. A new Constraint takes the nearest ◆ above that joins pairs. A Trail alone is
no reason for an error: it stands there for a ribbon.

**C7 - ◆ of World and Local Topology.** Today a particle's solver may take one if it joins only that particle. **Decided:**
refuse it, as in the table, because it has no place in the order. No sample uses it.

### 13.7 What stays, and where else the stage shows

**C8 - Constrain Points.** **Decided:** stays as it is, in the Attribute Graph and with the links of the previous step. Point Sets have no
stages, their points mostly exist from the start, and a Topology over the constrained set is a loop that needs one late
reader. The manual says so in one line. World and Local Topology and Topology Points over particles read the final places, as today.

| Place | Change |
| --- | --- |
| CPU and GPU particle flow | The stage as one group with its cards, "+", drag to reorder, context menu, one undo step each. The same view for both. |
| Direct Draw | None: it has no particles, so it has no Connect. |
| Root triangle | None: a particle's own Topology and Constraint are not listed there (§11.3). |
| MCP | Enter, create, move and remove cards in Connect; the catalog text; `gpu_describe` loses the constraints actions (C2). |
| Documentation (EN and JA) | `constraints`, `particle-topology`, `cpu-particles`, `gpu-particles`, `glossary`, `editor-reference`, the node reference, the pictures of the flow and the operator skill. |
| Tests that change | `--constraints`, `--gpu-constraints`, `--node-availability`, the native constraint and parity tests, the engine checks of the GPU rope, cloth and ball, and `CpuConstraintCloth` in the past assets (at most 3 mm). |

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
- 2026-12-20: §11 planned. Two faults fixed on the CPU: (1) a world reused for a new instance (a prepared pool, or a
  Spawnable whose instance ended) kept the last life's Constraint state, so a rubber band began sagged and broken links
  stayed broken; its Particle, Event and Topology Points also began with the last life's points. `resetForPoolReuse` now
  puts all of it back as loading left it. (2) In a frame where the game sent new points, that frame's readers saw them
  unconstrained; they now see the Constraint's last result until it has run. Tests `liberafx_constrained_points_tests`,
  `liberafx_constraint_tests` (a pool's second life).
- 2026-12-20: a negative `RestScale` counts as 0 on GPU particles too (it counted as 1); CPU particles have the pin
  since the same day (§12); `liberafx_constraint_parity_tests` compares the CPU Constraint Solver with the GPU kernels.
  `liberafx_point_set_reuse_tests`: Particle Points, Event Points and a GPU source's CPU copy in a pool's second life.
- 2026-12-20: Broken links on the CPU (§11.1). `ConstraintCore` lists the links a step broke by id pair
  (`recordBreaks`); a particle system records them as event kind 4 (table kind 11 and the two user columns), a
  constrained Point Set hands them to table kind 14 (`u32` its index, the two columns). Tests
  `liberafx_constrained_points_tests`, `--constraints`, `--constrain-points`.
- 2026-12-20: the torn ribbon on the CPU (§11.1 choice 3). The compiler writes `tear: 1` into the ribbon's `topology`, and
  0x80 into a Topology Points entry's topology kind, only for the ◆ of a Constraint with Break Stretch above 0; every
  other package keeps its bytes. The host reads the pairs (`SpawnableHost::cpuBrokenLinks`) and hands them to the topology
  (`libera_ribbon_topology_set_broken_links`), which cuts its strips after the rule, so the Constraint still gets the
  rule's own links, and a compute-built topology cuts the same. A cut strip has `LIBERA_RIBBON_STRIP_TORN`: Loop does not
  close it. Tests `liberafx_ribbon_loop_tests`, `liberafx_topology_compute_parity_tests`, `--constraints`,
  `--constrain-points`.
- 2026-12-20: the triangle (§11.3). `RootFlow.Constraints` lists the Constrain Points cards with their side; the tile counts
  them, and Edit opens the Attribute Graph on the card, or a list of Point Sets. The Field arrow stays faint until Constrain
  Points reads a Field (choice 4), and World stays at 0 until it takes shared points. Test `--local-topology`.
- 2026-12-20: Constraint Shapes (§12). The cards `PointSetConstraintShape` and `CpuParticleConstraintShape` and the list in
  the GPU Constraints section become one list of shapes: in the Point Set's constraint suffix, in the suffix of the hidden
  set of a particle solver's first Stretch links, and in the GPU package. `pushOut` (CPU) and `GpuConstraint.lsl` use
  the contact of the Collide nodes; a point that is far from a ball or box is skipped before the contact. The CPU and
  the GPU kernels agree within 0.1 mm on every shape (`liberafx_constraint_parity_tests`). The Collide Plane fields are gone.
  Tests `liberafx_constrained_points_tests`, `--constraints`,
  `--constrain-points`, `--gpu-constraints`, and `gpu-constraint-ball` in the engines.
- 2026-12-20: the shared chain (§11.2). The shared point registry gives a set its `point_set::Chains`: the points that
  exist, chain after chain (name, publisher, the id's high half) in the publisher's order, and a key a point that no other
  point ever gets; a point that comes back within the grace gets a new one. A topology over shared points that
  a Constraint owns reads them in that order and leaves out the ones that are gone; only Point Order splits at the chains,
  so Spatial still finds neighbours in other chains. Without a Constraint a topology reads shared points as before: actors
  that publish one point each are still joined by a line, and a removed point stays in it for the grace.
  `ConstrainedPoints` keeps positions, velocities and links by key and moves its state when the effect's origin
  moves, so the chains stay in the world. The Field is table suffix 3 (suffix 1, then the Field's row and strength);
  without one the bytes are unchanged. Sample `DirectSharedChains`; tests `liberafx_constrained_points_tests`,
  `--shared-chains`, and in the engines `Libera.Runtime.SharedChains`, `LiberaSharedChainsVerification` and `shared_chains_smoke` (three lamps, one moves, one goes).
- 2026-12-20: the particle's Constraint graph (§12). Tests `--constraints`, `--node-availability`.
- 2026-12-20: Broken links on the GPU (§11.1). Solve writes a link it breaks, once, from the end with the lower spawn id,
  into the system's Events buffer, which then holds ten copies a particle: the two of the particle events, then eight links.
  The GPU Event Points kernels publish them (events 4, region kind 2 with `PointA` and `PointB`), so GPU readers, CPU readers
  (one readback late) and spawning from events work as for deaths. Table kind 9, flag 2, then the two user columns. At most
  min(8 x capacity, 4096) links a frame. The torn ribbon of a GPU topology is still open (choice 3: CPU first).
  Tests `liberafx_constraint_parity_tests` (the same links, middles and stretch as the CPU), `liberafx_gpu_point_set_source_tests`,
  `--gpu-point-set-sources`, and the GPU Event Points checks of the three engines.
- Not planned: a topology without a Constraint that leaves removed shared points out at once (choice 6 is about Constrain
  Points only). It would change what effects draw today, so it is a question of its own.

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
5. **Tests.** The C# twin (`Converter/Gpu.Tests` ConstraintTests) reads links instead of the pattern; the
   GpuConstraintSamples rope/cloth use a Chain / Custom GPU topology; `--gpu-constraints`; engine tests
   `Libera.Runtime.GpuConstraints`, `gpu_constraint_smoke`, `LiberaGpuConstraintVerification` (Unity batch:
   `Time.captureFramerate = 60`); CPU/GPU parity within float precision on the rope.
