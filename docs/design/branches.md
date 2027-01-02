# Lightning, grass, leaves, cracks, roots and frost by calculation (#657)

**Written 2027-01-02, not run in an engine yet.** Two parts were missing: a card that puts lines on lines, and a Sweep that is as thick and as long on each line as the line says.
There is no node for lightning, and none for a tree.

## What the six share

| | Lines that branch | Width and length by rule | Grows from its start | A face |
| --- | --- | --- | --- | --- |
| Lightning | yes | thinner from level to level | from the sky to the ground, in parts of a second | a glowing line |
| Cracks | yes | yes | from the blow outwards | a dark line in a picture, or a groove |
| Roots, tree | yes | yes | yes | a skin round each line |
| Leaf | its veins | the blade has a curve of widths | the whole leaf | the blade |
| Grass | no | narrow at the tip | yes | the blade |
| Frost | yes, at 60 degrees | yes | along the glass | a picture |

So there is one shape of thing: **a line that starts somewhere on another line, with an angle, a length and a width that follow from that line, and a place on the way from the root.** What an author draws on these lines is another matter, and exists.

## What is there already

| Wanted | With |
| --- | --- |
| A blade of grass, a leaf that is narrow at its tip | **Geometry Sweep**, Section *Strip*, with *Radius along the path*; the line is a Procedural Spline |
| A flat leaf with any outline | **Fill** of a closed Procedural Spline |
| A meadow: each blade another size, turned, and moved by the wind | **Copy to Points**, then **Bend** with a formula that reads `Copy` ([values from attributes](values-from-attributes.md)) |
| Lines in a picture with a core, a rim and light | **Distance to Lines** from a Point Set |
| Frost as crystals that grow cell by cell | **Repeat** and **Last Picture**, as the [snow crystal](snow-crystals.md) does |
| Fire or sparks on the lines | a CPU or GPU particle that is born on a Point Set |
| Any rule for a colour, a width or a time | a formula, or a Code node |

What was missing: lines on lines. A **Point Attributes** card runs once for each point and gives values. It cannot add a point or move one.
And one Sweep had one radius and one End for all its curves.

## Part 1: the card Branches

In the Attribute Graph, between a source of lines and the Point Set Output. It takes the lines of a **Procedural Spline**, of a **Text** with curves, or of another **Branches** card, and gives these and the new ones.

| Setting | Meaning |
| --- | --- |
| Levels, Branches on each line | 0 levels only kinks the lines that come in |
| From, To | where on a line branches start, 0 to 1 |
| Angle; Around the line | left and right in one plane, each a turn further (137.5 degrees: as leaves on a stem), or at random |
| Length, Length by place | a part of the length of the line it stands on, times a curve over the place where it starts |
| Width | the attribute Width, a part of that of its line. It draws nothing |
| Kinks, Kink size, Smooth | the middle of a line moves to the side, then the middle of each half by half as much, and so on. Smooth: a bend and no corner |
| Pull | bends branches in a direction: down for roots, up for a tree |
| Random, Seed, Variants | how much place, length and angle differ; which shape; how many different shapes in this one set |

Two cards after one another make levels with other rules, such as a few thick branches and many thin ones on them.

**Each line has attributes**, the same for the whole of it:

| Attribute | Value |
| --- | --- |
| `Level` | 0 for a line that came in, 1 for its branches |
| `Width` | 1, and smaller from level to level |
| `Begin`, `Span` | where the line starts on the way from the root to the farthest tip, and how much of this way it covers: 0 to 1 |
| `Variant` | the number of the shape, from 0 |
| `Random` | 0 to 1, another one for each line |

It keeps the attributes of the lines that came in: the branches on a letter know their `Letter`.

**The random numbers of a line depend on the seed, the variant and its place in the tree.** So one more level, or one more attribute that is read, changes no line that was there.

## Part 2: a Sweep with a value for each curve

*Radius*, *Twist*, *Start* and *End* of a Sweep along a Point Set take a value from an attribute, as the cards that move points do. The rule runs once for each different row, not for each vertex.

```
Radius:  Width * 0.05
End:     (Grow - Begin) / Span
```

While `Grow` goes from 0 to 1, all of it grows from the root, and no branch is there before its line has reached it. A Sweep holds Start and End between 0 and 1 itself.

The skin of a line also has the attributes of the line, so a **Transform** after the Sweep can move each letter of a neon word by itself, as it could after a Fill.

| | |
| --- | --- |
| Limit | a model that changes while it plays has 16,384 vertices, as before: the recipe has four bolts of 31 lines |
| Not | a spline that the game moves (it has no attributes), Revolve, and the built-in values UV0, UV1 and Color: a line has named attributes only |
| Tile | each line shows the part of its texture that fits its own Start and End |
| Cost | the numbers of vertices and triangles do not change; with nothing read, the package and the plan are as before |

**Distance to Lines** multiplies its width by `Width`, so cracks and veins in a picture get thinner too.

## Where it runs

Branches are calculated in the converter, when the effect is exported, as the letters of a Text are. All engines get the same lines bit for bit, and no plugin knows the card.
A strike that differs each time takes one of several **Variants**: the lines of the others have no length then.

```
End:     (Grow - Begin) / Span - abs(Variant - Chosen) * 1000
```

**Open question for the user:** new lines while the game runs, from a seed of the game. That puts the calculation into Core, and each effect that plays has a mesh of its own. Recommended: Variants now, and this only when somebody misses it.

## Where it is

| | |
| --- | --- |
| Converter | `BranchPointSource` (the card), `BranchCurves` (the calculation), `PointSetTable.Alone` (a source card that takes another card carries it in its child graph, so everything that reads a card alone still can), `GeometryValueLowering` (the pins of a Sweep), `PictureCurveLines` (the width) |
| Core | `Step::varies` for a Sweep, `SweepRule::columns`, `CurveValues` in `GeometryPlanSweep.cpp` |
| Plugins | nothing |
| Tests | `--branches`; `GeometryPlanRowsTests.cpp`: each curve is bit for bit the one it is alone with its numbers |
