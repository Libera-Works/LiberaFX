# Pairs, joined letters and vertical writing in a Text (#540)

Stage 4 of [text as points](text-points.md). A text is laid out once, in the editor, when it is typed. The engines and Core know nothing of it.

## What reading a font gave until now, and what is missing

| | Until now | Needed |
| --- | --- | --- |
| Source | SkiaSharp: one glyph for each code point, its outline and its width | the layout tables of the same file |
| Pairs (`AV`) | none. Skia gives no pairs that come from the table `GPOS`, and most fonts have only these | `GPOS`, `kern` |
| Joined letters | refused: the glyph of a code point is the one that stands alone | `GSUB` (first, middle, last form; two letters as one), `GPOS` (marks), the order from right to left |
| Vertical writing | none | `GSUB` feature `vert` (the forms of `、。ー「」っゃ（）…`), `vmtx` and `VORG` (place and step downwards) |

**The library:** HarfBuzzSharp 8.3.1, MIT, with HarfBuzz in it (its own permissive licence). Avalonia draws the text of the editor with it, so it is **already in
the editor and in the notices: 0 bytes more**. (On Windows it is 1.8 MB of native code and 0.1 MB around it.) A reader of our own for these tables would be thousands of lines. HarfBuzz reads
the tables from the typeface that Skia has open, so a font is opened once, and a collection or an installed font needs no path.

**Seen with 10 faces of one PC (2027-01-02):** `AV` is 0.01 to 0.09 of the size closer in six of them; the four others have no pairs. All seven Japanese font
files have vertical forms for `、。ー「」っゃ（）…～：`. None has one for `—`, so that is turned. Opening a font and laying out a few lines takes 8 to 24 ms, and up to 0.3 s the first time that the system looks for a family.

## What the author sees

Two switches in the dialog, below *Weight*:

| | | New Text | Saved ones |
| --- | --- | --- | --- |
| **Pairs** | letters that fit into each other stand closer, as the font says | on | off: no point of a saved text moves |
| **Vertical** | lines go down, and from right to left | off | off |

- Scripts whose letters join, and those from right to left, need no switch: they are right as soon as one types them.
- **Vertical:** kanji, kana and full-width letters stand. Punctuation, small kana, brackets and `ー` take the form that the font has for it. Latin words and half-width
  numbers are turned to the right as a whole, with the middle of their capitals on the middle of the line. A number that shall stand is typed full-width (`１２`).
- *Align* goes along the line: Left is the top, Right the bottom. *Line spacing* is the distance of two columns. The middle of the columns stands at the origin.
- **On a PC without the font** the letters that the card has can still be moved and repeated. A line that stays as it is keeps everything. A pair or a joined letter that the card does not have yet
  needs the font: the pair stands at its plain distance, the joined letter is named as new. Switching *Vertical* or *Pairs* counts as such a change.

## What counts as a letter

**One shape that a reader sees is one letter.** `Letter`, `Line`, `LetterPlace`, `LetterCenter` and the limit of 256 go by it.

| | `Letter` |
| --- | --- |
| A letter with its marks (`が` of two codes, `é`, an Arabic letter with vowels) | one |
| Joined letters that keep a shape each (Arabic `س` and `ل`) | one each. They touch, and each can still move alone |
| Two letters that the script makes one shape of (Arabic *lam* and *alif*, an Indic cluster) | one together; the next one has the next number |
| Ornamental ligatures (`fi`, arrows from `->`) | not used, so `f` and `i` stay two. *Why:* a text is here to move letter by letter |

- **The order is the order of reading, not the place.** In Arabic letter 0 is the one on the right; in vertical writing it is at the top of the right column. So *one after the other* works in every script.
- `LetterCenter` is the middle of the shape as it stands, also of a turned one. `LetterPlace` goes from left to right and from bottom to top of what one sees.
- *Letter spacing* leaves no gap inside a joined word.

## How it is kept

The card holds the same curves as before, each shape once. A shape that is not the plain glyph of its letter has a `Form` (the numbers of its glyphs; `~`: turned), so one `、` can be there twice. For each
letter of a line there is a place: which one along the line, its offset, its step, and whether it joins the next. **A text without pairs, joined letters or vertical writing has none of it, and its bytes are those of before.**

Places: the font (`TextShaping`, editor), the saved letters and their layout (`TextCurves`, converter: the preview uses the same), the card, the dialog. Core, packages, plugins: nothing.

## Not in it

- Numbers of two digits that stand side by side in a column, small readings beside kanji, and Japanese line breaking: nobody asked, and there is no box to break lines in.
- Text with both directions in one line follows a short form of the Unicode rules (strong letters, numbers, what stands between). Nested quotations of three levels may come out in another order.
- A font with a variable weight: the distance of a pair is that of its normal weight; the widths are right.
