# Text as points (#116)

Status: design, 2026-12-23, second version: the letters are curves that the author adds in a dialog (the user's idea), and section 6 is about
font licences. Stages are in section 8; section 9 has the questions for the user.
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
3. The author chooses the **font**: a list of the installed families with a search field, each name drawn in its own font. Beside it stands the typed
   text in that font, and below it **what the font says about its licence** (section 6). *Second font* is folded away; it is used for each letter
   that the first one lacks: Latin from one font, Japanese from another.
4. Letters that no chosen font has are listed at once, in red.
5. **OK** makes the card with the letters in it. **Cancel** adds nothing.
6. The card shows the text, the font and the number of points. **Edit text...** opens the same dialog again.

Adding, or a change in the dialog, is one undo step. MCP has one tool that does the same without the dialog.

| In the dialog | Values | Start value |
| --- | --- | --- |
| **Text** | several lines, up to 256 letters | `LIBERA` |
| **Font** | an installed family | the font of the editor (Inter, open) |
| **Second font** | an installed family, or none | none |
| **Weight** | 100 to 900, as far as the font has it | 700 |

| On the card | Values | Start value |
| --- | --- | --- |
| **Size** | metres. The height of one em, about the height of a line of capitals with its accents | 1 |
| **Letter spacing** | added after each letter, as a part of the size | 0 |
| **Line spacing** | distance of two lines, as a part of the size | 1.2 |
| **Align** | left, centre, right | centre |
| **Points** | Outline, Fill, Outline and Fill | Outline and Fill |
| **Spacing** | metres between two points | 0.03 |

- **How dense, not how many.** The author sets a distance; the card shows the number of points that comes out. A number would
  change the look with every new letter. A particle system that needs one particle for each point reads **Point Set Count**, as
  the morph samples do. Fewer or more particles than points also work (Index, Fit).
- Line breaks are the ones that the author types. There is no automatic wrapping: there is no box to wrap in.
- The middle of the text stands at the origin: across by *Align* (left: the text starts there), in height always the middle.
- The text stands upright in X and Y and is read by somebody who looks along +Z. Another direction is a Transform, as for any set.
- Two fonts in one word that are **not** a fallback (one bold word) are two Text cards.
- At most 65,536 points. Above that the error says which Spacing would fit.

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

**Everything after the dialog is one piece of C# in the converter**, with whole numbers, `+ - * /` and square root only. These give the
same bits on every system. No engine and no plugin has any code for text.

- *Outline:* each curve is cut into short straight parts, and points are put on the line at equal distances. The distance is rounded so
  that a whole number fits each outline. A corner stays a corner only as closely as the Spacing allows. Where two parts of a letter lie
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

A score or a player's name. **Not in the first stages**, and nothing here blocks it.

| | How | Cost |
| --- | --- | --- |
| **A. A list of letters goes along** (proposed) | The author lists the letters that may come (`0-9`, `A-Z`). The package holds the points of each, once. Core puts them side by side when the game sets the text | about 150 points a Latin letter: 100 letters are about 1 MB. All 2,136 everyday kanji: about 40 MB |
| B. The engine's own font | the game's font gives outlines while playing | a bridge in each engine, other points in each one, and a font in the game |

- A is one implementation in Core, needs a call `set text` for a named slot in the three engines, and a new number of points while
  playing, which Points from the game already have.
- **Kanji names** are the case where A is heavy. A coarser Spacing helps (0.06 is about a quarter). If a game needs
  more, B can come later behind the same slot.
- **The saved form does not change:** the dialog gets one more field ("Letters the game may use") and the card simply holds those
  letters too. Text, sizes and columns stay as they are.
- **A list of letters is close to shipping a font.** The game can write any word with it, as with the font itself, and that is just what makers
  exclude (section 6). An open font is the safe choice here, and the field in the dialog says so.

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

**What the editor does:**

- **The dialog shows what the font file itself says**: maker, copyright line, licence text and link (entries 0, 8, 9, 11, 13 and 14 of its name table), and its
  embedding flag in the words of the standard. An empty entry is shown as "The font says nothing about its licence."
- **Open licence** is a mark for fonts whose own entries name a licence we know: the SIL Open Font License, Apache 2.0, or CC0. The list can be
  filtered to them. **Every other font has the line "Check the licence of this font."** Never "allowed", never "forbidden", and nothing is blocked.
- One sentence for the risk stands in the dialog and on the page: "The shapes of the letters go into your project, and points made from them into your
  game; some font licences do not allow that."
- The card keeps the name, maker and licence line of its fonts, so somebody who opens the project later can still see where the letters came from.
- **Samples use fonts with the OFL only.** The first one uses Inter.
- The mark trusts the file. A font that names a wrong licence is marked wrongly; the texts beside the mark let the author see that.

### A Japanese font for everybody (question 1)

Measured from the files in the open collection `google/fonts`. All are OFL 1.1 by their licence file, all have embedding flag 0 (installable).

| Font | Weights | Kanji of JIS level 1 / level 2 | Size of the files | Only kana, symbols, level 1 (one file) |
| --- | --- | --- | --- | --- |
| **Zen Kaku Gothic New** | 5 files, 300 to 900 | all / all | **2.3 MB** each, 1.5 packed | 0.9 MB |
| M PLUS 1 | any, 100 to 900, in one file | all / 2,266 of 3,390 | 4.2 MB, 2.5 packed | 2.0 MB |
| Noto Sans JP | any, 100 to 900, in one file | all / all | 9.6 MB, 5.9 packed | 2.1 MB |
| BIZ UDPGothic | 2 files, 400 and 700 | all / all | 4.6 MB each, 3.0 packed | not measured |

- **Best fit: Zen Kaku Gothic New, Bold alone** (or Bold and Regular). It has every kanji of both levels, so also names, in the smallest file. Bold is the weight
  that points need: thin strokes hold no inner points. It reserves no font name, so a smaller version could keep the name; the whole file is small enough.
- **Bundled:** 1.5 MB more in the download for one weight. It works offline and at the first start, and its licence text goes into the notices.
- **On demand:** the font list ends with "Get a free Japanese font (1.5 MB)...". It shows the licence, loads one fixed file from our own release page only after a
  click, checks its SHA-256, and keeps it with its licence text in the editor's data folder, not in the system. It needs a network, a page that stays, and an error text for
  each way it can fail: more work than bundling, for 1.5 MB.

## 7. How it meets what exists

- **One carrier for baked points.** A frozen Point Set (#110) already travels in the package: positions, normals, colours, UV, lines or triangles.
  It gets **named columns**. A text and a point file (#115) are both "a card whose points the converter knows", behind one interface;
  the table of Point Sets has one branch for them.
- **Procedural Model.** The letters are closed curves, so a model can start from them: *flat* (faces with holes) or *with thickness* (front, back and
  sides), and then bend, twist and draw as any shape. The way in is *Point Set as the first step of a model* ([shapes](shape-attribute.md), step 6), which
  imported models need as well. What a text adds is the cutting of closed curves with holes into triangles, once, in the converter.
- **Along the letters.** The line from outline points is there in stage 1 (primitives of the set, and `Outline` and `Along`). The curves themselves, for a Sweep, Sample
  Curve and a ribbon that is smooth at any size, need several curves in one set (stage 2).
- **Emit from Shape:** Points always; Edge (anywhere along the line) for Outline and for Outline and Fill. Inside and Surface are grey until there are triangles, with
  the usual reason.
- **Morph:** from letters to a model or another text with Point Set Count and Index, unchanged.
- **Point Set library** (`.lfxpts`): refused at first with a clear message. The file would need the columns by name.
- **Freeze** works on a text, but the frozen set has no columns, as for every set today. It is never needed: a text is baked already.

## 8. Stages

| | Content | Tests | Lands alone |
| --- | --- | --- | --- |
| 0 | **Named columns** in baked points: file form, reader, package, the interface in the table | round trip; broken counts, names and lengths refused; a particle reads a column | yes; #115 builds on it |
| **1** | **The dialog and the card.** The card holds the curves in the form of the spline; points from them; what the font says; MCP; sample **letters that gather, stand and burst one by one**; docs | points on a square letter by hand; holes; same bytes twice; a missing letter; no font needed at export; one undo step, Cancel adds nothing; a known, an unknown and an empty licence entry; three engines play the sample | yes |
| 2 | **Several curves in one set** (Core, shader, converter), for letters and for both splines: Sample Curve, Sweep and ribbons along letters | a set of two circles equals two sets of one; CPU and GPU the same; one curve gives the bytes of today | yes |
| 3 | **Letters as a shape**: faces with holes, thickness, first step of a Procedural Model; particles born anywhere on a letter | area against the curves; no triangle turned over; closed | flat faces yes; drawing them needs step 6 of the shapes |
| 4 | **Pairs and joined scripts**, vertical writing | "AV" closer than "A V"; small letters in vertical text | yes |
| 5 | **Text from the game** (section 5 A) | same points as the same text baked | yes, after a decision |

**What the dialog and the curves changed:** stage 1 grows by the dialog and the licence texts, and stores curves of the common form from the start, so nothing saved changes
later. Curves for other readers became a stage of their own, before faces. Nothing else moved.

## 9. Questions for the user

Decided 2026-12-23: the project keeps the letters, as Bezier curves in the card.

1. **Should one Japanese font with an open licence come with the editor?** Proposed: **yes, Zen Kaku Gothic New Bold, bundled**. The first version of this text said no,
   because of 5 to 10 MB and because every system has Japanese fonts. The size is 1.5 MB, and the fonts of the system are just those whose licence is
   in doubt. It gives everybody a safe choice.
2. **Text from the game: which way, and when?** Proposed: **the list of letters (section 5 A), after the release candidate**, when a game asks for it, with an
   open font as the advised choice.
