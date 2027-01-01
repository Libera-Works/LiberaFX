# An effect as text for AI tools (#642)

**Status:** design, 2027-01-01. Nothing is built, and nothing is before foundation 2 is done ([foundation-2.md](foundation-2.md)) and the old forms are gone from the reader (#564). The numbers come from a trial over all 107 bundled samples, which was not kept.

An assistant reads and writes a graph, or the whole effect, as the lines of Carina that the file has already ([effect-ir.md](effect-ir.md), section 1). It is a view for tools. People get no text of a whole effect; a [Code node](code-node.md) is the text for them.

## 1. What it saves

Characters, all samples together:

| | Characters |
| --- | --- |
| `libera_graph_read` today, the outermost graph only | 3,537,982 |
| The code of these graphs | 88,191 |
| `libera_graph_read` with `childGraphs` | 15,037,459 |
| The whole effect as text, with data and settings, linked groups as their call only | 2,054,013 |
| Of that the code | 1,130,623 |
| The file without what only its history needs | 8,240,936 |

- In the middle sample the whole effect as text has **a seventh** of the characters. An effect of 2,467 characters of code (`CpuFountain`) takes 22,683 today.
- How many samples can be read whole:

| At most | Today | As text |
| --- | --- | --- |
| 10,000 characters | 5 | 52 |
| 25,000 | 25 | 91 |
| 100,000 | 63 | 103 |

- It is not always shorter. `FluidFire` has 149 characters of code and 8,574 of data; today's tool gives 1,040 for its one visible level. So long data is not written out (section 3).

## 2. The form

Plain text, no JSON around it. Each graph begins with its path, as the file has it:

```text
version 41
=== main ===
Fountain = particles(emitterMatrix: ownerMatrix, Material: `Glow material`, capacity: 4096, burst: 0, rate: 300)
ownerMatrix = ownerMatrix()
=== Fountain/update ===
velocityGravity = particle.integrateMotion(position: particleAttributes, acceleration: (0, -9.81, 0), delta: particleAttributes.stepDelta)
fadeOutCurve = curve(time: normalizeAge)
data fadeOutCurve: {"Curve":{"Keys":[{"TimeSeconds":0,"Value":1},{"TimeSeconds":1,"Value":0}]}}
```

**Two tools** (recommended):

| | Takes | Answers |
| --- | --- | --- |
| `libera_effect_read_text` | `path` (one graph; empty for the open one; `main` with `all` for the whole effect) | the text with `version` |
| `libera_effect_write_text` | `text`, `version`, `rename` | what became of it: lines new, changed, renamed, gone, with the ids of the new cards |

- A write has the graphs that it names. **A graph that it does not name stays as it is.** A graph that it names is written whole: a line that is missing there is deleted. A group goes when its line goes.
- A new line that needs a graph has it in the same write.
- **All or nothing, and one undo step.** A text with a mistake changes nothing. The answer has every mistake with graph, line and column, as the file's reader says them.
- **`version` is needed.** The text replaces whole graphs. If somebody moved a slider after the assistant read, an old text would take that back without a word. So a write on another version is refused, and the answer says which graphs changed since.
- One line is one node, as in the file. `b = a * 2 + 1` is refused with "give each calculation a line of its own", since each card needs a name. Only a Code node takes calculations inside others.

**One reader and one printer.** The tool takes the file form that `EffectPrinter` makes, and writes its parts one below the other. Back, it puts them into the same file form and gives that to `EffectReader`. It has no language of its own; only the headers and the words `data` and `settings` are new.

## 3. What is not a line

| | In the text | When it is left out of a write |
| --- | --- | --- |
| Curves, tables, other data of a card | `data name: {…}`, as in the file. Above 1,000 characters: `data name: … 9,300 characters` | stays, as long as the line stays. Sent back with the "…" it stays too |
| Settings of a graph and of the effect | `settings name: {…}` | stay. To take one away: `settings name: none` |
| Groups with a graph | the line, and a graph of its own under its path | stays |
| Linked groups of the library | the line only, with a note behind it that the group is locked or linked | its graph cannot be written. To change it, detach it first |
| Code nodes | header `=== path (code) ===`, and the lines are their text | stays |
| Signals, `on … { }` | lines, as in the file | – |
| Places, titles of cards, ids, comment frames | not in it | stay (section 4) |

Comments hold 257,223 characters, an eighth of the whole. They explain a graph well, so `comments: true` adds them as `// Title: text` above the graph, for reading only.

## 4. What stays at a card

The text says nothing of ids, places, titles, links and comment frames. They come from the open effect, by **path and name of the line**.

- **A line with the same name is the same card**, whatever else changed in it. It keeps its id, place, title and everything that points at it: a Signal from outside, a value shown at the group, a mute in the preview.
- **A comment frame** holds the cards that lie in its area. A card that stays at its place stays in its frame. Nothing has to be done.
- **A new line** is a new card. The reader arranges these today among themselves, below all others, which is outside every frame. Recommended for the tool: beside the first card that reads it, where there is room, and in the same frame when all its neighbours are in that one. `libera_graph_apply_plan` has an automatic placement for new cards; whether it can be asked for one card in a frame has to be looked at.

**Another name.** For a reader a renamed line is one line gone and one that came. Tried with a random line of each sample, renamed in every line that reads it:

| Rule | Renamed only | Renamed, and a value changed too | One line deleted and another of the same call written: wrongly taken for a rename |
| --- | --- | --- | --- |
| The line is the same but for names, and there is one such line only | 268 of 309 | 46 of 309 | not possible by the rule |
| Else also: the same call between the same neighbours | – | 257 of 309 | 61 of 184 |

Of three names changed together the first rule found 497 of 612, and none wrong.

**Recommended:** the first rule, and **`rename`** for the rest: `{"Fountain/update/drag": "airDrag"}`. The assistant knows that it renames, so nobody has to guess. The second rule would hand the id and the place of a deleted card to a stranger one time in three.
What the first rule misses are twins, such as two lines `time()`, or a line that changed as well. Without `rename` they are a deleted card and a new one, and the answer says so. The way inside a renamed group follows its new name.

## 5. What the trial showed

- **There and back:** for 107 of 107 samples, effect → text → effect gives the same file to the letter, with all ids, places and frames. `EffectLanguageTests` shows already for the same samples that the same file gives the same package bytes.
- **One number changed** in up to four random lines of each sample, 371 in all. In each case only that card changed, and every other kept its id and its place. In three of them the new number was the old one, and nothing changed.
- **Empty lines** count: they belong to the text of a Code node, so the parts are divided by their headers only.
- Not tried: a model that writes such a text. How often it is right, compared with a plan in JSON, has to be measured before the older tools are described as the second choice.

## 6. Order

| | Piece | Size | Needs |
| --- | --- | --- | --- |
| 1 | Read: one graph, the whole effect | S | – |
| 2 | Write with names, `version`, all mistakes, one undo | M | #564 |
| 3 | `rename`, and the rule for lines that are the same but for names | S | 2 |
| 4 | New cards beside their neighbours | S | 2 |
| 5 | Operator skill, page; measured with a model | S | 2 |

Tests: the trial of section 5 as a suite (there and back, one number, names); a damaged text changes nothing; a write on an old version is refused; a locked group is refused.

## 7. Decisions (by recommendation, 2027-01-01)

| | Question | Decided |
| --- | --- | --- |
| 1 | Which tools go? | `libera_graph_set_code` goes into the new one, as a Code node has a path too. `libera_graph_read` and `libera_graph_apply_plan` stay until piece 5 is measured. The list of tools has room for 107,500 bytes only |
| 2 | How does an assistant name a card for the other tools, which want an id? | they take `path/line` too. The text has no ids, as 2,457 graphs need 1.5 million characters for them |
| 3 | Is a whole effect written at once, or a graph at a time? | both with the same tool; the skill says to send only the graphs that change |
| 4 | Does a write go through when an assistant deletes many cards? | yes, as it is one undo step. The answer names them |
| 5 | Rename by rule at all, or only by `rename`? | the strict rule too: it was never wrong, and an assistant forgets |
