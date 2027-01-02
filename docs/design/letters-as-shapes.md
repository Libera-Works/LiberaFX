# Letters as faces and as solids (#539)

Stage 3 of [text points](text-points.md). Builds on [Fill](fill.md). It adds no node, no setting and no code to a plugin.

## In short

```
Text (Points: Curves) -> Point Set 'Word' -> Fill -> Solidify -> any modifier -> drawn
                                                              -> Point Set 'Faces' -> Emit from Shape: Surface
```

- **These nodes do the work already:** holes of A, B and 8 (*Holes: By direction* is the rule of fonts), thickness, sides, Bend and Twist, drawing, and births anywhere on the faces:
  a model that reads a Point Set can be a Point Set itself, and Emit from Shape offers *Surface* for it.
- **What is missing is one thing: the curves forget their letter.** A Text that gives points tells each point its letter; one that gives curves gives only lines.
- So a curve set gets **parts**: neighbouring curves that belong together, with values for the whole part. For a Text a part is a letter.

## What the parts give

| | Without parts (a spline) | With parts (a Text) |
| --- | --- | --- |
| Filled | all lines together | **each letter alone**: two letters that overlap stay two surfaces, and the grid of a long text stays fine |
| UV0 | place in the whole | place in the whole text, as before |
| UV1 | the same as UV0 | **place in the letter**, 0 to 1: a picture on each letter, in any material |
| Attributes | none | `Letter`, `Line`, `LetterPlace`, `LetterCenter`, with the names and values that the points of the same text have |

- **The attributes go through the whole model** (front, back and sides, copies, new points), because a geometry plan carries named columns already. A particle that is born on a face
  reads `Letter` with *Read Point Attribute* and waits for its turn with *One by One*: the same graph as for points.
- The knots of the curves have them too, so a particle that runs along an outline knows its letter.
- Only attributes that something reads go into the package, as for points: 16 bytes a letter, not a point.
- `Outline` and `Along` stay attributes of points. On a face they have no meaning, and along a curve there are Curve and U.
- Several Point Sets in one Fill: lines without parts are one surface together; each letter of a Text beside them stays alone and has its values; the others read 0.
- Limits stay: 256 letters, 65,536 points for one model. *Precision* decides how many points a letter has; a letter of 1 m has about 100 points at 0.002 m.

## Which places it touches, and why

The goal is one place. It is four, in two layers; none is a node, a view or a plugin:

| Place | Why |
| --- | --- |
| The curve set in Core (`CurveParts`) | the thing itself |
| The record of a curve in the package: `ProceduralCurve.Write` and its reader in Core | every new thing in a package has a writer and a reader |
| Fill in Core | fills each part alone and hands its values on |
| The Text card in the converter | knows which curve belongs to which letter |

**Why not one:** a curve set was made for one spline and had no place for a value of a whole curve. That was the gap, and not the letters. The next source with parts (an SVG file, one part a
shape) touches only its own card. Two lists in the converter also named only baked points as a source of attributes; they now ask the set.

## Solid letters that move one by one: open

Births can wait for their letter, as above. **A drawn model cannot yet move letter by letter:** every modifier moves the whole mesh or a group. Two ways:

| | How | Cost |
| --- | --- | --- |
| **A. A modifier *Move Parts*** (recommended) | Takes the attribute that says the part (`Letter`) and its middle (`LetterCenter`), a move, a turn and a scale, and *Progress*, *Delay* and *Ease* as in One by One. Core moves the vertices | one modifier in Core and its node. All engines and all renderers have it at once. Time decides all, so it can run backwards |
| B. A particle for each letter, which draws only its part of the model | letters get Fields and physics | the renderer of each engine, on CPU and GPU, must learn to draw a part of a mesh |

A is what a title needs and fits the rule of one place. B is another feature, for letters that fall and bounce. Both read what this page adds, so neither has to wait for the other.

## Tests

Two letters that overlap stay two surfaces with the area of both; each vertex has the values of its letter, also after Solidify; `LetterPlace` and UV1 run from 0 to 1 in each letter; a set
without parts gives the mesh and the package of before; parts that do not fit the curves are refused. A text in the converter: as many parts as letters that can be seen, the same numbers
as the points of that text, only attributes that are read in the package. In the runtime: a word as faces, and a particle that is born on them and knows its letter.
