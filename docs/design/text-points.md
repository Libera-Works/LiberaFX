# Text as points (#116)

Status: design, 2026-12-23, third version: the letters are curves that the author adds in a dialog (the user's idea), and no font but the
editor's own is shipped. Stages 1 and 2 are built; 3 is [letters as shapes](letters-as-shapes.md), 4 is not built. Stages are in section 8, decisions in section 9.
Builds on [Point Sets](point-sets-attributes.md), [baked data](bake.md), [shapes](shape-attribute.md) and
[Particle Goal](particle-goal.md).

## In short

- **Adding a Text to the Attribute Graph opens a dialog: type the text, choose the font, OK.** From then on the card holds the letters as closed
  Bezier curves, the same curves that a Procedural Spline has. The font is not needed any more, on any PC.
- **Points are one thing that one gets from the letters** (outline, fill, both). The result is an ordinary Point Set, so particles, Goal,
  Field, Topology and Copy to Points read it without knowing that it was a text. The curves themselves and a closed shape with thickness follow.
- **The exported effect holds only what is read:** points when points are read, curves when something needs curves. Never a font.
- **The dialog shows what the font file says about its licence.** Whether a font may be used in a game is between the author and its maker.
- No new library: the editor already ships the parts that read fonts.
- The part that carries the points is shared with [#115](https://github.com/Libera-Works/LiberaFX/issues/115) (points from files).

## 1. The contract

| | |
| --- | --- |
| Domain | Attribute. It makes points; it does not move, join or draw them |
| Takes | the curves of the letters, which the card holds, and its settings |
| Gives | one Point Set: Position, Normal, UV0, Color (white), and the columns of section 3. Outlines also give lines. Later: curves, faces |
| When | at export. In the game the set is there before the first particle, like a still shape |
| CPU, GPU, engines | the same points everywhere: they are data in the package (table source 8, baked points) |
| Empty text, or spaces only | an error at export that names the card. A Point Set of no points would only hide a mistake |
| A letter that no chosen font has | an error that names the letter. Never a box in its place |

**What it opens.** Emission from letters; Goal to letters (gather, scatter, morph between two texts or a text and a model);
Field and Topology from letters; ribbons along outlines; copies of a model on each point. Nothing of this is new code.

## 2. What the author sees and sets

1. **Add → Text** in the Attribute Graph opens the dialog **Text**.
2. The author types. Several lines are possible.
3. The author chooses the **font**: a list of the installed families with a search field, each name drawn in its own font, and **Choose a font file...**
   for a font that is not installed: a font under contract often lies in the folder of the project. Beside it stands the typed text in that font, and
   below it the maker and the licence text that the font carries (section 6). *Second font* is folded away; it is used for each letter
   that the first one lacks: Latin from one font, Japanese from another.
4. Letters that no chosen font has are listed at once, in red.
5. **OK** makes the card with the letters in it. **Cancel** adds nothing.
6. The card shows the text, the font and the number of points. **Edit text...** opens the same dialog again.

Adding, or a change in the dialog, is one undo step. A tool (MCP) sets `text`, `font`, `secondFont` and `weight` like any other setting, without the dialog; the letters follow in the same step.

| In the dialog | Values | Start value |
| --- | --- | --- |
| **Text** | several lines, up to 256 letters | `LIBERA` |
| **Font** | an installed family, or a file: TrueType, OpenType, or one face of a collection | the font of the editor (Inter) |
| **Second font** | the same, or none | none |
| **Weight** | 100 to 900, as far as the font has it | 700 |

| On the card | Values | Start value |
| --- | --- | --- |
| **Size** | metres. The height of one em, about the height of a line of capitals with its accents | 1 |
| **Letter spacing** | added after each letter, as a part of the size | 0 |
| **Line spacing** | distance of two lines, as a part of the size | 1.2 |
| **Align** | left, centre, right | centre |
| **Points** | Outline, Fill, Outline and Fill | Outline and Fill |
| **Spacing** | metres between two points | 0.03 |

- **On a PC without the font** the card works as before: it holds the letters. The dialog opens too and says "This font is not here. The letters of the text stay as
  they are; a new letter needs the font." Letters may be removed, moved and repeated; a new letter, or another weight, needs the font or another one.
- **A font file is only remembered to open the dialog again**, with its path from the folder of the project when it lies in it.
- **How dense, not how many.** The author sets a distance; the card shows the number of points that comes out. A number would
  change the look with every new letter. A particle system that needs one particle for each point reads **Point Set Count**, as
  the morph samples do. Fewer or more particles than points also work (Index, Fit).
- Line breaks are the ones that the author types. There is no automatic wrapping: there is no box to wrap in.
- The middle of the text stands at the origin: across by *Align* (left: the text starts there), in height always the middle.
- The text stands upright in X and Y and is read by somebody who looks along +Z. Another direction is a Transform, as for any set.
- Two fonts in one word that are **not** a fallback (one bold word) are two Text cards.
- At most 65,536 points. Above that the error says which Spacing would fit. All Point Sets of a graph together: 64 MiB in the package,
  which the converter checks (#458).

## 3. What each point carries

| Name | Type | Meaning | Example |
| --- | --- | --- | --- |
| Position, Normal | built in | Normal: out of the letter on an outline; towards the reader inside | burst outwards |
| UV0 | built in | place in the whole text, 0 to 1 | a picture across the word |
| `Letter` | Float | number of the letter, from 0, spaces not counted | one letter after the other |
| `Line` | Float | number of the line, from 0 | line by line |
| `LetterPlace` | Float2 | place inside the letter's own box, 0 to 1 | fill each letter from below |
| `LetterCenter` | Float3 | middle of the letter's box | turn or throw a letter as a whole |
| `Outline` | Float | number of the closed curve in the whole text, from 0; -1 for inner points | one line for each curve |
| `Along` | Float | 0 to 1 along its outline; 0 for inner points | light running along the line |

- The columns are ordinary user columns (#107), read with **Read Point Attribute**. A text needs no Point Attributes card for them.
- **Only columns that something reads go into the package.** A column costs 16 bytes a point.
- **The code of the letter is no column.** Other tools give the number of the letter and also its code, to sort shapes by letter. Here every point knows its
  letter, and no effect was found that asks "is this an A". It can be added without a change to saved files.
- **Order:** letter by letter as one reads; in a letter first its outlines, each one round, then the inner points from top to
  bottom. So "write a word" is one particle for each index as time goes on, and a random order is a random index.

## 4. From text to points

```
text + font --dialog, once--> closed Bezier curves in the card --layout--> places --> points      (later: curves, faces)
              editor           knots with two handles            converter, at every export
```

**Reading the font** happens in the dialog only, with the libraries that Avalonia already brings (SkiaSharp, MIT). They read
TrueType, OpenType with cubic curves, collections and fonts with a variable weight: all that a Japanese system has. A reader of our
own would be about 1,000 lines that must stand broken files, and would gain nothing.

**Parts that lie on each other are joined** when the dialog reads a letter. Many fonts draw the bar of an `A` or the leg of an `R` as an
outline of its own that crosses the rest. A filled letter hides it; points, tubes and ribbons along the outline show it. The union comes from the
same library (Skia's Simplify), for each letter by itself, always, without a setting.

- A letter without such parts keeps the curves of the font bit for bit. How it is known: the outline of a union is made of pieces of the given
  ones, so it is shorter exactly when something lay inside.
- Outlines keep the direction of the font, holes run the other way, and an outline comes before its holes. Each starts at its first knot in
  the font that is still there. `Letter` does not change; `Outline` counts what is left.
- The curves stay curves: only the crossings are new knots. If the joined letter had another box, the curves of the font are taken as they are.
- Seen on 31,290 letters of the 172 font families of one PC: 2,902 had such parts. Filled, all look as before. In 16, all of them bold, a small
  loop is left. The points leave out what lies inside there, as described under *Outline* below.

**One form of curves.** A Procedural Spline has knots with a position, a handle that arrives and a handle that leaves; between two
knots lies one cubic Bezier. A letter needs exactly this:

| A letter needs | The form of the Procedural Spline | Missing |
| --- | --- | --- |
| Closed curves | *Closed* | nothing |
| Corners | the two handles of a knot are independent | nothing |
| Straight parts | both handles are zero | nothing |
| The quadratic curves of TrueType | each is also a cubic one, without any loss | nothing |
| **Several curves**: a `B` has three, a kanji ten and more | **one curve for each Point Set** | several curves in one set |
| A letter number for each curve | user columns belong to knots | comes with several curves |

- **The card uses this form from the first stage**: a list of letters, each a list of closed Bezier curves with such knots. The converter gets
  the same object from a letter as from a spline. Only the writing in the project file is denser (whole numbers of 1/4096 of the size, not
  text): a kanji has about 100 knots, which would be 8 KB as text and is about 1 KB so. Each letter is stored once.
- **Several curves in one set** is work in Core, of middle size: where each curve starts in the table of segments, its own length, twist and
  *Closed*; a **Curve** number on Sample Curve, on the CPU and in the shader; the path of a Sweep that repeats for each curve. The Engine
  Spline does it today with one set for each spline. That does not carry a text: an effect has at most 64 sets, and `LIBERA` alone has ten curves.
  The Procedural Spline and the Engine Spline gain from it as well. It is stage 2.
- **The form of stage 2: strips.** A strip is a run of neighbouring points. A set stores one table of strip starts, and a strip ends where the
  next one starts. A strip may be empty, and the count may change while the game runs. Each strip has its own *Closed* and length. Moving points (#165)
  use the same table. A set without strips costs nothing and gives the bytes of today.
- **Lines with a width** use the same words: a 1-float column `Width`, the full width, linear between two points; a branch repeats the point it
  leaves from. The step that paints tapered lines into a picture keeps lines of its own, in parts of the picture, and has the only function for
  the distance to a line. Starts, *Closed*, positions and `Width` stay readable in the converter, so that it can take the strips of a set later.

**Everything after the dialog is one piece of C# in the converter**, with whole numbers, `+ - * /` and square root only. These give the
same bits on every system. No engine and no plugin has any code for text.

- *Outline:* each curve is cut into short straight parts, and points are put on the line. As many as fit at the Spacing: one in
  every corner (a turn of more than 15 degrees), the others at equal distances between two corners, the next one always where the distance is
  longest. An outline without corners has all at equal distances. With a wide Spacing a letter has at least its corners. Where two parts of a letter lie
  on each other, the line inside the letter gets no points.
- *Fill:* rows of points, every second row moved by half a step. A point counts as inside by the winding number of the outlines, the
  rule that fonts use. The rows start at the letter, so equal letters get equal points.
- *Outline and Fill:* the inner points keep 0.6 of the Spacing away from the outline, so that no two points clump.

**Japanese.** No special case in the code: a letter is one user-perceived character (also with a combining mark), taken from the first font that
has it. A kanji at size 1 with Spacing 0.03 gives a few hundred points. Vertical writing is a later stage: it needs the
vertical forms of small letters and brackets, not only another direction.

**Pairs of letters** ("AV") are not moved together in the first stage. A later stage does it, with the shaping library that Avalonia
also brings (HarfBuzzSharp, MIT); scripts whose letters join, such as Arabic, need the same step and are refused until then.

## 5. Text that changes while the game runs

A score or a player's name. **Decided against** (user, 2026-12-23): the text is fixed when the effect is exported, and this is not a later
stage. The two ways that were compared, for the reason only:

| | How | Cost |
| --- | --- | --- |
| A. A list of letters goes along | The author lists the letters that may come (`0-9`, `A-Z`). The package holds the points of each, once. Core puts them side by side when the game sets the text | about 150 points a Latin letter: 100 letters are about 1 MB. All 2,136 everyday kanji: about 40 MB |
| B. The engine's own font | the game's font gives outlines while playing | a bridge in each engine, other points in each one, and a font in the game |

- A is one implementation in Core, needs a call `set text` for a named slot in the three engines, and a new number of points while
  playing, which Points from the game already have.
- **Kanji names** are the case where A is heavy. A coarser Spacing helps (0.06 is about a quarter). If a game needs
  more, B can come later behind the same slot.
- **The saved form does not change:** the dialog gets one more field ("Letters the game may use") and the card simply holds those
  letters too. Text, sizes and columns stay as they are.
- **A list of letters is close to shipping a font.** The game can write any word with it, as with the font itself, and that is just what makers
  exclude (section 6).

## 6. Font licences

The parts that read fonts, SkiaSharp and HarfBuzzSharp, are MIT, already shipped with the editor and named in the notices. The question is the
**font that the author chooses**. This section reports what makers and licences say. It is not legal advice, and the editor gives none.

**What leaves the PC:** the project holds the curves of the used letters; the exported effect holds points (later perhaps curves or faces) of the text.
Neither holds a font file, a character table or the name of a font to load.

| Source (read 2026-12-23) | What it says |
| --- | --- |
| [OFL FAQ](https://openfontlicense.org/ofl-faq/) 1.1, 1.13 | Any design work, also logos and objects, needs no further permission. Artwork made with the font does not come under the OFL |
| the same, 1.20 | Who ships the **font** with a program adds its copyright line, notice and licence text |
| [Microsoft, fonts of Windows](https://learn.microsoft.com/en-us/typography/fonts/font-faq) | Pictures of a word, phrase or passage may go into a game. Fonts may not, nor a "bitmap font (where each letter is treated individually)"; converting to other formats is not allowed. The permission to embed in *documents* does not reach games |
| [Morisawa, commercial use](https://www.morisawa.co.jp/products/fonts/commercial-use/) (Japanese), Q.11 | Showing the fonts in a game is inside its licence. Data "such as images or outlines" that **work as a substitute for the font** and go into the game are outside. Q.5: outlines may not be handed to people without a licence so that they use the letters |
| [OpenType, `fsType`](https://learn.microsoft.com/en-us/typography/opentype/spec/os2#fstype) | Each font says how it may be embedded in documents: installable, editable, preview and print, or restricted; also "bitmaps only" |

So a fixed word is near to what these makers call a picture of a word, and a set of single letters is near to what they exclude. **For the curves of single
letters in a project file or in an effect no source above has a clear sentence**, and other makers have other rules.

**What the editor does.** It is kept light: people use the fonts that their project has a contract for.

- **The dialog shows what the font file itself carries**: its maker, licence text and link (entries 8, 13 and 14 of its name table; the copyright line, entry 0, when these are
  empty). Below stands one sentence: "Check that your licence allows use in games."
- No list of good licences, no mark, no filter, nothing blocked. The licence text of an open font says so itself.
- **No font comes with the editor for this**, and none is offered for download. Inter is there because the editor's own text uses it; it has no Japanese.
- **Samples use letters of fonts with the OFL only.** The first one uses Inter.

## 7. How it meets what exists

- **One carrier for baked points.** A frozen Point Set (#110) already travels in the package: positions, normals, colours, UV, lines or triangles.
  It gets **named columns**. A text and a point file (#115) are both "a card whose points the converter knows", behind one interface;
  the table of Point Sets has one branch for them.
- **Procedural Model.** The letters are closed curves, so a model can start from them: *flat* (faces with holes) or *with thickness* (front, back and
  sides), and then bend, twist and draw as any shape. The way in is *Point Set as the first step of a model* ([shapes](shape-attribute.md), step 6), which
  imported models need as well. What a text adds is the cutting of closed curves with holes into triangles, once, in the converter.
- **Along the letters.** The line from outline points is there in stage 1 (primitives of the set, and `Outline` and `Along`). The curves themselves, for a Sweep, Sample
  Curve and a ribbon that is smooth at any size, need several curves in one set (stage 2). *Points: Curves* gives them: one closed curve for each outline, in
  reading order. Up looks at the reader, so the Normal does too, and the Binormal lies in the plane of the text. The curves of a letter are a
  part with `Letter`, `Line`, `LetterPlace` and `LetterCenter` ([letters as shapes](letters-as-shapes.md)).
- **Emit from Shape:** Points always; Edge (anywhere along the line) for Outline and for Outline and Fill. Inside and Surface are grey until there are triangles, with
  the usual reason.
- **Morph:** from letters to a model or another text with Point Set Count and Index, unchanged.
- **Point Set library** (`.lfxpts`): *Curves* and points work, hard and soft. The file names the columns, so the attributes of the letters travel with
  the points (#447).
- **Freeze** works on a text, but the frozen set has no columns, as for every set today. It is never needed: a text is baked already.

## 8. Stages

| | Content | Tests | Lands alone |
| --- | --- | --- | --- |
| 0 | **Named columns** in baked points: file form, reader, package, the interface in the table | round trip; broken counts, names and lengths refused; a particle reads a column | yes; #115 builds on it |
| **1** | **The dialog and the card**, installed fonts and font files. The card holds the curves in the form of the spline; points from them; MCP; sample **letters that gather, stand and burst one by one**; docs | points on a square letter by hand; holes; same bytes twice; a missing letter; no font needed at export; one undo step, Cancel adds nothing; a font from a file; a PC without the font; three engines play the sample | yes |
| 2 | **Several curves in one set** (Core, shader, converter), for letters and for both splines: Sample Curve, Sweep and ribbons along letters. As built, the ribbon is the Sweep with the section Strip, which makes one for each curve; no card of its own | a set of two circles equals two sets of one; CPU and GPU the same; one curve gives the bytes of today | yes |
| 3 | **Letters as a shape**: faces with holes, thickness, first step of a Procedural Model; particles born anywhere on a letter | area against the curves; no triangle turned over; closed | flat faces yes; drawing them needs step 6 of the shapes |
| 4 | **Pairs and joined scripts**, vertical writing | "AV" closer than "A V"; small letters in vertical text | yes |

**What the dialog and the curves changed:** stage 1 grows by the dialog, and stores curves of the common form from the start, so nothing saved changes
later. Curves for other readers became a stage of their own, before faces. Nothing else moved.

## 9. Decided

**Decided by the user, 2026-12-23:**

1. A dialog adds the text: type, choose the font, OK. The card holds the letters as Bezier curves, so the project keeps them.
2. **No Japanese font comes with the editor**, and none is offered for download. People use the fonts of their project.
3. **A game does not change a text while it runs** (section 5). It is not planned as a later stage.
