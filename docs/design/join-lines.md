# Join Lines: several lines in one Point Set

**Written 2027-01-02, not run in an engine yet.** The card: `PointSetJoinLines.json`, `Converter/Cpu/JoinedLines.cs`. The smooth rule: `smoothHandles` in `Core/Source/PointSets/LbPointSetCurve.cpp`.

## Why

A Procedural Spline is one line. Whatever works on several lines together needs them in one set: a Fill with a hole, one Sweep for all strokes of a sign, Branches on a few lines, Distance to Lines.
Without such a card each of these readers needs several choices, and a model reads at most 8 sets.

## What it does

| | |
| --- | --- |
| Takes | Procedural Spline, Text with curves, Branches, another Join Lines; up to eight, the next input shows when the one before is wired |
| Gives | one curve set with a strip for each line, in the order of the inputs |
| Open or closed | as each line is |
| Kind of curve | one source alone: as it is. More than one: Bezier, and smooth lines get their handles from Core |
| Attributes | those of all. A line without them has 0, and 1 for `Width` and `Span`, so it is drawn as it is and is there from the start to the end |
| Parts | letters and branches stay parts. Lines without parts that come in one after the other are one part, so a Fill makes a hole in the one with the other |
| Refused | nothing connected; points, a model, a spline of the game; two sources with different values of one name; more than 65,536 knots |

## Which places it touches

- **Core** knows nothing of the card: a set with several strips exists since the curves of a Text. One function is new, and it was there before as a part of `configureCurve`: the handles with which a Bezier
  curve goes where the smooth curve goes. `libera_point_set_curve_handles` gives it to the converter. Branches had a copy of this rule in C#; it is gone.
- **The converter** has one class, as a file, a Text and Branches have (`IBakedPointSource`). `PointSetTable.Alone` gives a source card the cards on all its inputs, not only on one.
- **The package, the plugins and the runtime** do not change.
- **Fill** lost its four choices, the list of sets in the plan and the list in the C function.

## Later

Splines of the game. Their lines are known only while playing, so the joining must then happen in Core, for a set that changes.
