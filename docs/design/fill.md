# Fill: a surface over closed lines (#651)

The triangles: `Core/Source/Procedural/SurfaceFill.*`. The step of the plan: `GeometryPlanFill.cpp`. The node: `GeometryFill.json`, `GeometryFill.cs`; its quiet note: `SurfaceFillNotes.cs`.
Builds on the [geometry plan](geometry-plan.md), [spline Point Sets](spline-point-sets.md) and [text points](text-points.md).

## In short

- **Fill** is a node of the Geometry graph. It takes closed lines from up to 4 Point Sets, and gives one flat mesh with holes.
- The result is an ordinary model: Solidify gives it thickness, Bend and Twist deform it, every renderer draws it, particles start on it, and a hit shape can be baked from it.
- It knows nothing of letters. A Text that gives *Curves* is one source of lines, a Procedural Spline is another.

## What is inside

| Lines | Result |
| --- | --- |
| One line inside another, drawn in the **other** direction | a hole. An island in the hole is a surface again |
| One line inside another, drawn in the **same** direction | no hole: one surface |
| Parts that overlap or cross in the same direction | one surface without an edge inside |
| A line that crosses itself | each part that the line goes round is filled. A new point stands at the crossing |
| Lines that touch in a point or along an edge | one rule as above. A shared edge inside the surface is gone |
| A line without length, or points all on one line | nothing, and no error |
| A line that is not closed | its end is joined to its start by a straight edge, and the card says so |

This is the rule of fonts, *Holes: By direction*: a place is inside when the lines turn round it in sum. The whole drawn the other way is the same surface.
With ***Holes: Every inner line*** the direction does not count: a place is inside when an odd number of lines lies round it, so two circles give a ring, however they were drawn, and
where two parts overlap there is a gap. It is another test of the same sum: each line changes it by one, so it is odd exactly when the number of lines is.

When a line lies inside the surface and makes no hole, the card says so in one quiet note that names the setting: "A line inside another makes no hole here. Set Holes to Every inner line."

**No line stops the effect.**
The names of cards appear in messages only for a limit, a number that is not finite, and lines that enclose nothing.

## The mesh

| | Rule |
| --- | --- |
| Plane | The flat plane that the lines lie in. Points beside it are put onto it |
| Front | Where the Normal of the lines points: to the reader for a text. If that lies in the plane, up; for an upright surface -Z. *Flip* turns it |
| Edge | Every knot, and points between them so that the edge stays within **Precision** of the line |
| Inside | **Inner points**: off, only the edge: fewest triangles, for a surface that stays flat. On, with a distance: an even net, for Bend, Wave and points on the surface |
| Normal | the front, for every point. Tangent along U |
| UV0 | the place in the box round all lines, 0 to 1, as for the points of a Text |
| Each vertex | knows the number of its line, so that a later part can give it the attributes of its letter |

- **Parts.** Lines can come in parts, a letter each. Each part is filled alone: two letters that overlap stay two surfaces, equal letters get equal triangles, and the
  grid of a long text stays fine. Without parts all lines are one part.
- **Several Point Sets.** A Procedural Spline is one line in a set of its own, so the card takes more than one: *Lines 2* shows when *Lines* is set, and so on, as the
  inputs of a Merge. All their lines are filled together, and the kinds of curve can differ. Only the card knows the number 4; the plan takes a list.
- **Settings on the card:** Lines, Holes (By direction), Precision (0.002 m), Inner points (off), Distance (0.05 m), Flip (off). Nothing else.

**With thickness.** Solidify has *Smooth below* (30 degrees), for every mesh: where the border turns by no more, the side faces share their normal, so a round letter has a round side and a
square keeps its corners. The corners are chosen once, from the mesh as it is when the plan is built.

## Where it runs

- **Core only.** The step is that of a Point Set with one setting more: its mesh is made from the lines of the sets and not copied from one. Everything after it is the same
  code. The quiet note of the card asks Core too (`libera_point_set_fill_preview`). No plugin gets code for it.
- **Once**, when the plan is built, and once for all copies of an effect: lines that stand still are filled at load and the mesh is shared by all instances. Modifiers after it can move in every frame.
- **Lines that move** are refused at first, with a message: a new shape can have another number of triangles, and a plan has a fixed number. Later they can keep the triangles of their first
  pose, as a moving Sweep keeps its corners.

## How

1. The points go onto a grid of 2^20 steps across the larger side of the part: about a thousandth of a millimetre for a shape of 1 m.
2. They go into a triangle mesh one after the other. Each line is then drawn into it as edges; where it meets a point or another line it is cut there.
3. From outside, the turns of the lines are added up across the edges. What is not 0 is inside.
4. Free edges are exchanged until the triangles are as even as they can be. Inner points are added.

Every decision is made in whole numbers, so all compilers give the same triangles. Points of the edge keep their exact place; only crossings and inner points come from the grid.
No outside library. The memory is kept, so a second run of the same size takes none.

## Limits and cost

- At most 65,536 points for a mesh, as for every fixed model. Edges that are nearer to each other than a step of the grid become one.
- Lines that cross almost everywhere stop at 64 cuts a point, with the message *too many crossings*.

Measured on 2027-01-02 with GCC on one core of a PC that did other work too; the best of up to 200 runs. It is paid once, when the plan is built.

| Lines | Points | Triangles | Time |
| --- | --- | --- | --- |
| A letter, edge only | 100 | 100 | 0.04 ms |
| The same with inner points, 0.05 m | 285 | 470 | 0.16 ms |
| A kanji, edge only | 300 | 300 | 0.13 ms |
| One shape of 1,000 points | 1,000 | 1,000 | 0.5 ms |
| One shape of 16,000 points | 16,000 | 16,000 | 10 ms |
| One shape of 60,000 points, near the limit | 60,000 | 60,000 | 240 ms |

A vertex of a model takes 72 bytes, so a letter is about 10 KB with its triangles.

## Not in this part

- **The letters themselves** (#539). They need the parts and the numbers of the letters, and no change of Fill.
- Moving lines, a cap for an open Sweep, and the hit shape itself (#513).

## Tests

Area against the area of the lines; no triangle turned over; a place is in a triangle exactly when the lines turn round it, asked at many places of 300 random tangles; holes, islands, touching, equal and
opposite lines; points on one line; edges below a step; no memory in the second run; one hash of all results, equal for every compiler. With the node: one shared question to all engines.
