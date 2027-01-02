# Interpolating the points of a line (#409)

Status, 2026-12-23: stages 1 (CPU and editor) and 2 (GPU) are written. The setting Smoothing
is gone from the eight rules.

Decided by the coordinator on 2026-12-23, by the recommendations here, while the user was away. By the coordinator's
account the user has since seen the list and raised no objection:

1. Interpolate is a node of the Topology Graph; the new points are moved in the ribbon's Render Graph.
2. The setting is Pieces per link, 2 to 64, default 4.
3. Particles and Fields that follow the *moved* line: later, as an issue of its own.
4. Lines keep today's uniform Catmull-Rom.

The user said yes, the same day and passed on by the coordinator, to converting the frozen copy of GpuRibbonDust in
`Tests/PastAssets` (section 10).

Sections 1 to 5 and 9 to 11 are the design as decided; 6 to 8 say what was built. Costs are counted from the code, not
measured.

## 1. The answer

- One new node in the Topology Graph, **Interpolate**, puts points between the points of a line. It replaces the setting
  **Smoothing** on eight rules.
- The new points are ordinary strip points. Everything that reads the topology sees them.
- **Moving them is not a second node.** The Render Graph of the Ribbon card already runs once for each strip point and can
  change its position, width and colour.
- The Attribute Graph gets no such node. A curve there is already a curve.

`Source -> Chain -> Interpolate -> Topology Output`, then the Ribbon card's Render Graph moves the points.

The issue draws `Chain -> Interpolate -> move by noise -> Output`. That would put a value graph into the Topology Graph,
which the user ruled out (2026-12-06: no value or math nodes there).

## 2. What the code does today

The issue says that Smoothing is applied while drawing. That holds for the GPU only.

| | CPU particles, Fields, Point Sets | GPU particles |
|---|---|---|
| Where | `addStyledRun` in `LbRibbonTopology.cpp`, while the topology is built | `LiberaTopologyStripCurve`, in the vertex shader and in the surface kernel |
| Render Graph of the ribbon | runs for the added points | runs for the original points only |
| Topology Points, Derived Field | see the added points | see the original points only |
| Loop on the Ribbon card | the closing piece stays **straight**: the topology is built before Loop is known | the closing piece is round |

Two things follow.

1. **The plasma ball could wander today.** FieldPlasmaBall has CPU particles. Smoothing on its Radial plus a noise in the
   Render Graph of its ribbon should do it (read in the code, not tried). What is missing is a setting one can find, and the same on the GPU.
2. The Topology page says that Smoothing also rounds the join of a Loop. For CPU ribbons with Loop on the card, the code
   does not do that. The new node repairs it (section 5).

A GPU Render Graph has a Time node but no noise node. So a GPU lightning needs one more thing: section 9, stage 3.

## 3. Which domain

The test: what does the author have to build? "Added" counts the nodes on top of a plain line.

**A. Topology** (chosen)

| Case | Graph | Added |
|---|---|---|
| 1. Sword trail | `Source -> Trail -> Interpolate (Catmull-Rom) -> Output`, Ribbon card | 1 |
| 2. Lightning between two particles | `Source -> Chain -> Interpolate (Linear, 32 pieces) -> Output`; in the Ribbon card's Render Graph: Position + Curl Noise(Position, Time) x 4n(1 - n), n = Normalized Age, so both ends stay on their particles | 1, and the noise |
| 3. A curve that is swept | `Procedural Spline -> Point Set Output`; the model's Sweep has Path = Spline | 0 |

**B. Attributes**

| Case | Graph | Added |
|---|---|---|
| 1 | `Source -> Trail -> Output`, `Topology Points -> Interpolate -> Point Set Output`, `Source -> Point Order -> Output`, Direct Ribbon | 6 |
| 2 | the same with a Point Attributes card, which would first need a Position output | 7, and the noise |
| 3 | as in A: the curve needs no node | 0 |

B also costs more than nodes:

- Topology Points are one frame late, and a CPU reader of a GPU line is 2 to 3 frames late.
- Point Attributes do not run on GPU sources.
- The way through a Point Set loses the particles' values that a Procedural Material reads (#341).
- A Point Set does not know its neighbours. The node would have to guess them from the order of the points.

**C. Both domains.** Two ways for one job. Rejected.

**D. A setting on the Ribbon card.** Only the drawing would see the points, and the Field and Topology Points would not.
Rejected.

A also follows the established logic: adding points works on connected geometry, moving points works on values per point.
In LIBERA FX the connected geometry is the topology.

### Who can move the points

| Who must see the moved points | Where they are moved | State |
|---|---|---|
| The picture | the Ribbon card's Render Graph | exists on CPU and GPU |
| Particles, Fields, models too | `Topology Points -> Point Attributes` with a **Position** output | the output does not exist (only Color and own attributes). An issue of its own |

Neither is a new kind of graph.

### The curve Point Set

Not needed there. A Procedural Spline already has Catmull-Rom and Bezier, is read by length at any place, and Sweep has its
own **Segments along the path**. A softer curve would be a third entry in that node's **Curve** list, not a node. A swept
skin wanders with the Noise modifier behind the Sweep.

The knots of a spline can be the Source of a topology. Point Order and Interpolate then draw a line near the spline, not
exactly on it: the topology's Catmull-Rom spaces the curve evenly, the spline's follows the distances between the knots
(centripetal). The page says so.

## 4. The node

`TopologyInterpolate`, name **Interpolate**, menu group Topology.

| Setting | Values | Default |
|---|---|---|
| **Curve** | **Catmull-Rom**: goes through every point. **B-spline**: softer, passes near the points; the two ends stay. **Linear**: keeps the shape, only adds points | Catmull-Rom |
| **Pieces per link** | 2 to 64: every link becomes that many pieces | 4 |

Why a number and not a distance in metres:

- The memory is known when the effect is built. On the GPU a distance needs a counting pass and a guess for the buffer.
- With a distance the number of points jumps when a line stretches, and the noise on them jumps with it.

The largest value rises from 16 to 64, because a line of two points has only one link to divide.

**Place in the graph.** Below a rule, above or below a Merge (below it, it applies to both branches, as Filter does). These
stop the compile with a sentence that says what to do:

- a Filter below Interpolate ("Put the Filter above Interpolate": it would measure the small pieces);
- two Interpolates on one path.

**The card** shows how many points it makes at most, for example `1,024 trails x 65 points x 4 = 266,240 points, 13.8 MB
on the GPU`.

**Constraints** take their links from the rule, between real particles. Interpolate does not change them.

## 5. The values between the points

A link goes from p1 to p2, with p0 and p3 beside it; t = step / pieces.

| Value | Rule |
|---|---|
| Position, Catmull-Rom | today's formula (uniform), so the picture stays. Computed relative to p1, so a line far from the origin stays straight |
| Position, B-spline | (p0(1-t)³ + p1(3t³-6t²+4) + p2(-3t³+3t²+3t+1) + p3 t³) / 6 |
| Position, Linear | p1 + (p2 - p1) t |
| t = 0 | the exact bits of p1 for Catmull-Rom and Linear |
| Width, colour | linear in t for every curve. No overshoot, so no negative width |
| Particle values for a material (#341) | as today: age and Custom values linear, the random value from the older particle |
| Spare side direction (#301) | Catmull-Rom: linear between the two points, made unit length again. B-spline and Linear: found again by one walk over the new strip (mixing two of them can turn the side over) |
| U and the fade to the tail | CPU: along the new line, as today. GPU: linear between the original points, as today |

- **Open ends.** Catmull-Rom repeats the end point, as today. B-spline mirrors it (p0 = 2 p1 - p2), which puts the curve
  exactly on the end point: a trail still starts on its particle.
- **Closed strips.** The neighbours wrap, and the closing link gets pieces too. The compiler tells the node when the Ribbon
  card has Loop on, so the join is round on the CPU as well. Topology Points have no card and keep the strip's own flag.
- **Cuts.** Filter, Break longer than and broken links cut first; no curve reaches over a cut. On the GPU this is new: today
  its curve still looks at the point beyond a link that the Filter dropped.
- **Two points at the same place** (#301), Catmull-Rom only: all added points lie on that place, on CPU and GPU. Otherwise
  the curve makes a small loop there. The B-spline makes no loop.
- **CPU against GPU**: position, width and colour within the usual tolerance. U and the fade differ between the original
  points for curved lines, as today; for Linear they agree.

## 6. On the CPU

`addStyledRun` keeps its place in the chain (cuts, then interpolation, then the fade). The interpolation moves to a file of
its own (`LbRibbonInterpolate.cpp`). `LiberaRibbonTopologyDesc::subdivisions` keeps its name (1: no node; now up to 64) and
gets a `curve` beside it. The Topology Backend *ComputeOnly* needs nothing: it already reads the original points
back and interpolates with this code.

## 7. On the GPU

A shader module of its own, `gpu-topology-interpolate`, runs after Build and before the Render Graph. It reads the built
points and writes a second set of buffers in the same layout. Everything after it (Render Graph, draw, surface, Topology
Points, the draw arguments) reads that set and needs no change of layout.

| Kernel | One thread for | Does |
|---|---|---|
| **Begin** | all | starts the new counters and writes the draw arguments (Args does not run then) |
| **Place** | each built segment | the first segment of a strip notes where the strip's (n - 1) x pieces + 1 new points start: its number x pieces + the number of strips before it. The strips keep their order (#634) |
| **Fill** | each built point and each segment | writes its pieces; a segment the Filter dropped stays dropped |
| **Sides** | each strip | the spare side directions of the new strip |

- The strips lie close together. Topology Points publish every built point, so gaps would become points at a wrong place.
- Points added to a dropped link lie on its first point. Nothing draws them; only a *Vertex* pick can meet them.
- Bindings: 3 buffers read, 4 written. Below what `gpu-topology` has after #277 (8).
- The curve left the draw, the surface and Args. This is one implementation less, not one more. What the draw still has is
  the constant `CurvePieces`: how many places away the points of the rule lie, for the side beside a turn (section 8).
- Built sets and drawn sets are the same buffers without the node.

**A line without the node gets lighter, not heavier:** no kernel, no buffer, and a shorter vertex shader.

### Memory

One point has 48 bytes, plus 16 or 32 when a Procedural Material reads particle values, and 4 for its segment. The buffers
hold the worst case, as Build's do. Without the node nothing is added.

| Example | Built points | Pieces | Added |
|---|---|---|---|
| Lightning of 2 particles | 2 | 32 | 3 KB |
| 1,024 trails of 64 points (the stars of GpuFireworks) | 66,560 | 4 | 13.8 MB |
| the same | 66,560 | 16 | 55 MB: refused, see Limits |

A Render Graph of the ribbon's own runs for every one of these points and needs its registers and an output row for each. The
converter counts them in the 512 MiB that one effect may hold (#452, limit effect-gpu-memory), and the message names the Interpolate node that brings the most.

Godot copies the built points into an image for its materials, so there the added memory counts about twice.

### Time

- Place, Fill and Sides: linear in the points made.
- The Render Graph runs once for each new point. That is the purpose.
- **One thing was repaired first.** `GpuTopologyRender`'s Evaluate walked the whole strip *for every point* to find its
  Age and Life. 1,024 strips of 65 points are 4.3 million steps; with 4 pieces they would be 69 million, with 16 pieces
  1.1 billion. The kernel Measure walks each strip once and writes both values down. It helps today's trails too.
- The walks along one strip (sides, Render Graph frame) stay on one thread and grow with the pieces.

### Limits

| Limit | Value | When it is passed |
|---|---|---|
| Pieces per link | 2 to 64 | the Inspector does not take it |
| Points of one GPU ribbon after Interpolate | 1,048,576 at worst (about 55 MB) | the compile stops and names the numbers to lower |
| Quads of a GPU ribbon with a material | 65,536, as today | the rest is not drawn; the card warns |
| Points of GPU Topology Points | 65,536, as today | the rest is left out; the card warns |
| Points of one CPU strip | 4,096, as today | the strip is cut there and goes on |

## 8. With #408 and #277

**Order: #408, then #277, then #409.**

- **#408 (joints bit for bit)** is one small commit in the strip shaders. It repairs lines with no interpolation too, so it
  must not wait. #409 keeps the property in a simpler way: every quad then runs between two *stored* points, and both
  neighbours read the same bits. Its test stays and gets interpolated strips as input.
- **#277 (between two steps)** gives Build a second particle buffer. Interpolate reads only what Build wrote, so links still
  come from the last step and values from the drawn particles. It runs after *each* Build: once per drawn frame for a drawn
  ribbon, once per step for a published one.
- #408 and #277 both change generated shader files. Whoever lands second regenerates them instead of merging them.
- #409 deletes parts of the strip shader that #408 changes, and adds a pass where #277 orders the passes. Started earlier,
  it would be written twice.

**The risk, and how it was solved.** A Catmull-Rom curve next to a sharp turn swings back a little. Where the strip runs along its facing
direction, its side can turn over there. The draw holds the side with the direction of the original link
(`LiberaTopologyStripHold`, #301). Nothing has to be packed for it: the points of the rule are in the new set too, every
`pieces` places, so the draw reads the link there (`LiberaTopologyStripLink`). A point of the rule beside a turn takes its
direction from its neighbours in the rule (`LiberaTopologyStripReach`). The B-spline and Linear do not swing and need
neither. `RibbonDegenerateTests` runs all three curves with 1, 2, 3, 4 and 16 pieces; it fails without either rule.

Found on the way: a strip that folds straight back over two links of unequal length took its direction from rounding. The
draw now sees such a fold and takes the link's own direction. This also changes lines without the node, for the better.

## 9. Stages

| Stage | What | Size |
|---|---|---|
| 1. CPU and editor | the node, lowering and its messages, the Core function with three curves, Loop, Smoothing out of the eight rules, the card's numbers, sample GpuRibbonDust, MCP, help and pages EN and JA | medium |
| 2. GPU | one walk per strip for Age and Life; the new module; Smoothing out of Draw, Surface and Args; the pass in Unreal, Unity and Godot | large |
| 3. Noise in GPU Render Graphs | Gradient Noise, Fbm and Curl Noise usable there. All three exist as GPU operators already | small |
| 4. Samples | FieldPlasmaBall wanders (needs stage 1 only); one GPU lightning | small |
| 5. Placed lines | a Ribbon Point List or Point History with a Source name may have Interpolate between Source and Output | small |

Stages 1 and 2 land in one batch, because a GPU line has no smoothing in between. Stage 5 is worth it: a rope of four
placed points has no way to become round today.

Tests: the three curves on open, closed, cut, stalled and two-point strips; the kernels run in C++ against the CPU rule
(`TopologyComputeEmulator.h`); joints bit for bit up to 1000 m from the origin; one test per engine that reads the built
points back; a line without the node gives the same bytes as before.

## 10. What becomes of the samples

Only **GpuRibbonDust** uses Smoothing: 2, on the Trail of its CPU ribbon heads. It gets `Trail -> Interpolate (Catmull-Rom,
2 pieces) -> Output`. Formula, points and picture stay the same, and so does the Derived Field that the dust reads.

Its frozen copy in `Tests/PastAssets` has the setting too. Frozen projects are not edited without the user's decision
(`past-assets.md`). The user allowed it for this one file, so it was converted once, in the commit that removes Smoothing.

`ParticleRibbonCurveSettings` (part of the older Trail / Chain drafts, which cannot be compiled) also has subdivisions. It
goes when the drafts go.

## 11. Not chosen

- **Interpolating in Build.** One thread writes a whole chain there; it would write every piece as well, and Custom Topology
  has its own Build and would need a copy.
- **Keeping the curve in the draw when nobody else reads the points.** Saves memory, but is a second implementation.
- **A B-spline for width and colour.** Softer, but then a value differs from its particle's at the particle itself.
- **Centripetal Catmull-Rom for lines.** Better where the points are uneven, for example at the head of a fast trail. It
  would change today's picture. It can become a fourth curve if somebody needs it.
