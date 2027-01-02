# Geometry cards with a value from an attribute (#539)

Decided by the user, 2027-01-02: no card of its own for letters that move. The cards that exist take a value that differs from letter to letter.

**What the author sees.** A Procedural Model with three cards, **Fill** (Lines: `Word`), **Solidify**, **Geometry Transform** (*Use custom modifier center* on; *Rotate Y* and *Center X* exposed as pins).
Beside the model stand two **Read Point Attribute** cards without a wire to *Location*: `Letter` (Float) and `Middle` (`LetterCenter`, Float3). Two formulas, and each letter turns in after the one before:

```
Rotate Y:  (1 - clamp((time() - Letter * 0.1) / 0.4, 0, 1)) * 90
Center X:  breakVector3(Middle).x
```

**Today** a pin of a geometry card is evaluated once for each draw, with the other values of the graph around the model; the plan gets one number.

**New: the converter cuts the calculation where the attribute comes in.** What does not depend on an attribute (`time()`, a Game Input, a seed) stays a pin of today, evaluated once. What does depend on
it becomes a small rule for that card: the nodes as they are, in the format of a Point Attributes card (LFPA), with two more kinds of input: a lane of an attribute, and a value from outside.

**Once for each different value, not for each vertex.** The attributes of a mesh do not change while playing. So the plan numbers the different rows of the attributes that a rule reads when it is built,
and remembers the number of each vertex. In a frame the rule runs once for each row: 26 letters are 26 runs and 26 sets of angles. It runs again only when a value from outside has changed. An
attribute that differs at every vertex, as `LetterPlace`, costs one run a vertex.

**Normals** need nothing new: they are made from the triangles after the last card. A letter that is mirrored by a negative scale turns its own triangles.

**Nothing is read: nothing changes.** A model without a rule has the package, the plan and the cost of before.

| | |
| --- | --- |
| Cards | Transform, Twist, Bend, Taper, Wave, Swirl, Noise, Round, Inflate: every value that can be a pin, also the center |
| Once a curve | **Sweep** along the curves of a Point Set (#657): Radius, Twist, Start and End, one row for each curve. [Branches](branches.md) has the details |
| Not | Array, Mirror, Subdivide, Solidify, Revolve, and a Sweep along one path of its own or a spline that moves: the number of points or the rings depend on them. The message names the card |
| Attributes | every named one that reaches the card: `Letter`, `Copy` and `CopyCenter` after a [Copy to Points](geometry-plan.md#copy-to-points), those of a Point Attributes card (a picture's brightness), of a file, of the game; and **Read Point Set** with UV0, UV1 and Color |
| How many | the effect can have as many as it wants, and a value reads each of them; the values of one card read at most 32 different ones together |
| Not | Position and Normal, which the cards before can move. |
| Extent | Bend and the others still measure the whole mesh. Only their values differ |
| Also not | a condition (`Letter > 2 ? a : b`): the graph of Point Attributes has none either |
| Places | the graph where the model stands. In the Attribute Graph a model with wires stays refused |

**Where it is.** Converter: one pass, `GeometryValueLowering`. Package: the rules follow the steps in the model's definition (`LFGV`), and values from outside use the rows of pins after the last step.
Core: `LbVertexRules` (runs the rules), and in the plan `Step::varies`, `Step::rowColumns` (the numbers of the attributes that the values of the step read; their order is that of a row), `Instance::rows` and `Instance::setRowValues`. No node, setting, editor or plugin code.
