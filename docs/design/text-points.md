# Text as points (#116)

Status: design, 2026-12-23. Stages are in section 8; section 9 has the questions for the user.
Builds on [Point Sets](point-sets-attributes.md), [baked data](bake.md), [shapes](shape-attribute.md) and
[Particle Goal](particle-goal.md).

## In short

- **Text is one more source card in the Attribute Graph**, beside Procedural Spline and Engine Mesh. Its result is an ordinary
  Point Set, so particles, Goal, Field, Topology and Copy to Points read it without knowing that it was a text.
- **The editor turns the letters into points. The exported effect holds points, no font and no outline.**
- **The project keeps the outlines of the letters it uses.** So it opens, changes size and exports on a PC that does not have
  the font, and gives the same bytes there.
- No new library: the editor already ships the parts that read fonts.
- The part that carries the points is shared with [#115](https://github.com/Libera-Works/LiberaFX/issues/115) (points from files).

## 1. The contract

| | |
| --- | --- |
| Domain | Attribute. It makes points; it does not move, join or draw them |
| Takes | the settings of the card, and the stored outlines of its letters |
| Gives | one Point Set: Position, Normal, UV0, Color (white), and the columns of section 3. Outlines also give lines |
| When | at export. In the game the set is there before the first particle, like a still shape |
| CPU, GPU, engines | the same points everywhere: they are data in the package (table source 8, baked points) |
| Empty text, or spaces only | an error at export that names the card. A Point Set of no points would only hide a mistake |
| A letter that no chosen font has | an error that names the letter. Never a box in its place |

**What it opens.** Emission from letters; Goal to letters (gather, scatter, morph between two texts or a text and a model);
Field and Topology from letters; ribbons along outlines; copies of a model on each point. Nothing of this is new code.

## 2. What the author sets

| Setting | Values | Start value |
| --- | --- | --- |
| **Text** | several lines, up to 256 letters | `LIBERA` |
| **Font** | an installed font, or empty for the font of the editor | empty |
| **Second font** | used for each letter that the first one lacks: Latin from one font, Japanese from another | empty |
| **Weight** | 100 to 900, as far as the font has it | 700 |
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
| `Along` | Float | 0 to 1 along its outline; 0 for inner points | light running along the line |

- The columns are ordinary user columns (#107), read with **Read Point Attribute**. A text needs no Point Attributes card for them.
- **Only columns that something reads go into the package.** A column costs 16 bytes a point.
- **Order:** letter by letter as one reads; in a letter first its outlines, each one round, then the inner points from top to
  bottom. So "write a word" is one particle for each index as time goes on, and a random order is a random index.

## 4. From text to points

```
letters --font--> outlines (whole numbers, 1/4096 of the size) --layout--> places --> points
          editor, once, when text or font changes    |            converter, at every export
                              stored in the project -+
```

**Reading the font** happens in the editor only, with the libraries that Avalonia already brings (SkiaSharp, MIT). They read
TrueType, OpenType with cubic curves, collections and fonts with a variable weight: all that a Japanese system has. A reader of our
own would be about 1,000 lines that must stand broken files, and would gain nothing.

**The outlines are stored with the card**, in whole numbers, in a hidden setting. Reasons:

| Without it | With it |
| --- | --- |
| A PC or a build server without the font cannot export | it can, also with the command line |
| Another version of the font, or another system, gives other points | the same input gives the same bytes |
| Changing Size needs the font | it needs only the stored letters |

A Latin letter takes about 200 bytes, a kanji 500 to 1,500. Each letter is stored once.

**Everything after that is one piece of C# in the converter**, with whole numbers, `+ - * /` and square root only. These give the
same bits on every system. No engine and no plugin has any code for text.

- *Outline:* each curve is cut into short straight parts, and points are put on the line at equal distances. The distance is rounded so
  that a whole number fits each outline. A corner stays a corner only as closely as the Spacing allows.
- *Fill:* rows of points, every second row moved by half a step. A point counts as inside by the winding number of the outlines, the
  rule that fonts use, so overlapping parts of a letter do no harm. The rows start at the letter, so equal letters get
  equal points.
- *Outline and Fill:* the inner points keep 0.6 of the Spacing away from the outline, so that no two points clump.

**Japanese.** No special case in the code: a letter is one user-perceived character (also with a combining mark), taken from the first font that
has it. A kanji at size 1 with Spacing 0.03 gives a few hundred points. Vertical writing is a later stage: it needs the
vertical forms of small letters and brackets, not only another direction.

**Pairs of letters** ("AV") are not moved together in the first stage. Stage 3 does it, with the shaping library that Avalonia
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
- **The saved form does not change:** the card gets one more setting ("Letters the game may use") and the stored outlines simply hold those
  letters too. Text, sizes and columns stay as they are.

## 6. Licences

| What | Licence | Comment |
| --- | --- | --- |
| SkiaSharp, HarfBuzzSharp | MIT | already shipped with the editor and named in the notices |
| Inter, the font of the editor | OFL 1.1 | already shipped and named. It is the start value of the card and has no Japanese |
| Letters in a sample | from fonts with the OFL | the OFL says that a document made with the font is not under it |

- **An exported effect holds points.** No font, no outline, no name of a font.
- **A project file holds the outlines of the used letters**, as a drawing program does when it turns text into shapes. Most
  licences allow this, some do not. The author chose the font, so the page says it in one sentence.
- No font file is added to the repository (question 1).

## 7. How it meets what exists

- **One carrier for baked points.** A frozen Point Set (#110) already travels in the package: positions, normals, colours, UV, lines or triangles.
  It gets **named columns**. A text and a point file (#115) are both "a card whose points the converter knows", behind one interface;
  the table of Point Sets has one branch for them.
- **Procedural Model.** Text is not a 25th shape: its form is data, not a formula, and the steps of a model carry no letter number. Letters to
  bend, to make thick and to draw come through *Point Set as the first step of a model* ([shapes](shape-attribute.md), step 6), which imported
  models need as well. What a text must add for it is the choice **Surface** (triangles).
- **Emit from Shape:** Points always; Edge (anywhere along the line) for Outline. Inside and Surface are grey until there are triangles, with
  the usual reason.
- **Morph:** from letters to a model or another text with Point Set Count and Index, unchanged.
- **Point Set library** (`.lfxpts`): refused at first with a clear message. The file would need the columns by name.
- **Freeze** works on a text, but the frozen set has no columns, as for every set today. It is never needed: a text is baked already.

## 8. Stages

| | Content | Tests | Lands alone |
| --- | --- | --- | --- |
| 0 | **Named columns** in baked points: file form, reader, package, the interface in the table | round trip; broken counts, names and lengths refused; a particle reads a column | yes; #115 builds on it |
| **1** | **The Text card**: all of sections 2 to 4, card and viewer, MCP through the ordinary settings, sample **letters that gather, stand and burst one by one**, docs | points on a square letter by hand; holes; same bytes twice and after a round trip; a missing letter; no font needed at export; three engines play the sample | yes |
| 2 | **Surface**: triangles, so particles are born anywhere on a letter, and letters can be drawn once step 6 of the shapes is there | area against the outline; no triangle turned over | yes |
| 3 | **Pairs and joined scripts**, vertical writing, a ribbon for each outline (a strip for each `Outline`) | "AV" closer than "A V"; small letters in vertical text | yes |
| 4 | **Text from the game** (section 5 A) | same points as the same text baked | yes, after a decision |

## 9. Questions for the user

1. **Ship a Japanese font with the editor?** Proposed: **no**. A good one is 5 to 10 MB, every Windows and macOS has several, and samples carry
   their letters. Without a shipped one, a new Japanese text needs an installed font to be chosen as second font.
2. **Keep the outlines of the used letters in the project file?** Proposed: **yes**, for the reasons in section 4. The other way is a file
   that exports only where the font is installed.
3. **Which way for text from the game, and when?** Proposed: **A, the list of letters, after the release candidate**, when a game asks for it.
