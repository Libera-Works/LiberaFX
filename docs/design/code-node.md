# Code node: a part of the graph as text (#612)

**Status:** design, 2026-12-31. Built on 2027-01-01: pieces 1 to 7 of section 8 (section 11). Open: turns with `sum`, `average`, `min`, `max` (8). The user saw a picture of the card and the open text on 2027-01-01 (section 1.1). It stands on [effect-ir.md](effect-ir.md) (the language Carina, Pyxis), [graph-group-inputs.md](graph-group-inputs.md) and the formulas in number fields (#621).
Marked: **decided** (the user, in an issue or a skill), **recommended** (this page), **tried** (run for this page).

## In short

**A Code node is a Graph Group whose inside is shown as text.** The text is Carina, the language every graph is saved in. Reading it gives ordinary nodes, so the converter, both VMs, the package and the engines get nothing new.

That answers most of the issue at once: it works on the CPU and the GPU because groups do, it knows its places, it can go into the group library, and each calculation stays a node with instructions of its own.
What has to be built is the language for several calculations in a line, the field to write in, and the way between text and cards.

## 1. What the user sees

- **Code** in the node list, everywhere a Graph Group of values can stand: Effect Graph, Spawnable Group, Spawn and Update on the CPU and the GPU, Render Graph, and the graph of a Procedural Texture or Material (section 2.3).
- The card shows its name, its pins and the first lines. A double click opens the text where a group opens its graph.
- **The Inspector has its inputs and outputs** (the user, 2027-01-01; section 1.1), also when the card is only selected.
- Pins come from the lines `x : input Scalar = 0` and `output y = …`. An edit in the Inspector writes such a line. So the text is the only place that says what the pins are.
- **A mistake** is underlined at its place, with the message below and near names proposed. The last text without a mistake plays on (recommended; proposed for #621 too). Pins and wires stay while the text is wrong.
- **Completion** is the one of #621, with the inputs and lines of this text added.
- Right click on cards: **Turn into code**. Right click on a Code node: **Turn into nodes**.

### 1.1 The Inspector

**Decided** by the user on 2027-01-01, with the picture at hand: inputs, outputs and any parameter that is needed later belong in the Inspector.

- The list beside the text in the picture is the Inspector panel itself. The code view has no list of its own.
- Selecting the card in the graph, without opening it, already shows its inputs and outputs there: name, type, value, add, rename, change type, reorder and remove.
- Opened by a double click, the text takes the place of the graph, and the same Inspector stands beside it with the same content.
- An edit in the Inspector changes the lines in the text, an edit in the text changes the Inspector. There is one Undo for both.

Beside each line of the open text stands its value now, calculated with the values of the inputs in the text, as the picture has it.

### Example

An ember on a Particle card glows up fast, fades and flickers:

```text
// How bright one ember is
Age  : input Scalar = 0
Life : input Scalar = 1

t       = clamp(Age / max(Life, 0.001))
flicker = 0.8 + 0.2 * sin(Age * 40)
fade    = t * 8 * (1 - t)

output Brightness = clamp(fade * flicker)
```

In the graph around it: `embers = group(Age: particle.age, Life: particle.life)`, and `embers.Brightness` goes on to the colour.

**Tried** with today's converter: the same calculations as a Graph Group, one per line, in the Update of `CpuFountain`, once on each side.

| | CPU | GPU |
| --- | --- | --- |
| Converts, with today's code | yes | yes |
| Instructions of their own for each calculation | yes, also `Multiply` and `Add` of `0.8 + 0.2 * …` | yes |
| Owner named in the listing of Pyxis | `Fountain/update/embers/flicker` | **lost**: `update00022` |

The last line is the one thing that is missing below the language (section 5).

## 2. The language

Carina as it is, with these additions. All but the first two are for the text of a Code node only.

| Addition | Becomes | State |
| --- | --- | --- |
| Calculations inside others, brackets, a minus in front | one node for each. `EffectExpression` reads and writes them | built for #621 |
| `node.parameter` | the same value, read | in work for #621 |
| `// text`, on its own line or at the end of one; empty lines | nothing; kept as written | new |
| `a > b`, `<`, `>=`, `<=` | Compare | new |
| `not a`, `a and b`, `a or b` | Not, And, Or | new |
| `c ? yes : no` | Select on a Bool | new |
| `sum 8 { … }`, `average`, `min`, `max` | the calculations of each turn, and what joins them (section 2.2) | built |

- **No `let`.** The issue asked for it on 2026-12-29; on the next day `name = value` was decided for Carina. A line that begins with `let` gets the message that it is not needed.
- **No line changes a name that has a value.** Order means nothing, as everywhere in Carina.
- **Every node that gives values and can stand in this place** can be called: noise, curves of maths, random, Point Set Sample, World Field. No list of its own: `NodeAvailability` decides, as for cards.
- **Not in the first version:** Signals, `on`, variables, writing attributes, cards with a graph or a table inside (F-Curve, groups). They stay outside and come in by a pin. The message says which card to use.
- Int, Bool, Color and Matrix pins as on groups. Types are written at inputs only; all others follow.

### 2.1 Choices calculate both sides

`c ? a : b` gives the value of one side, but both are calculated, as with the card Select (`value-logic.md`). A division by zero on the other side is ignored. The page for users says it once: a choice saves no time.

### 2.2 Several turns, one value: `sum`, `average`, `min`, `max`

**Decided** by the user on 2027-01-01: the purpose is the name. **Built** on 2027-01-01, in the graph of a picture too. `CodeTurns` joins the lines of a block and has the words, `LineParser.Turns` writes the turns out. To know the type of a turn's value, the reader reads the text once with the first turn only.

![A blur with average, an outline with max, waves with sum and the distance to the nearest point with min, and what they cost](../images/code-node-sum.png)

```text
Height = sum 4 {
    n = index + 1
    sin(Age * n) / n
}
```

- `sum N { … }`, `average N { … }`, `min N { … }`, `max N { … }`. N is how many turns there are, and `index` is 0 in the first one.
- The last line inside is the value of the turn. Lines before it may have names of their own (`name = value`), which nobody outside sees. Two blocks can both have an `offset`.
- Inside, everything outside can be read: inputs, other lines, the result of another block.
- A block is a value like a call: `max 8 { … } - own.alpha` is a line too. A line break or `;` stands between two lines inside.
- No line changes a name that has a value, and no turn reads the one before it. So order means nothing here either.

**What becomes of it.** The converter writes the turns out, and the VMs and the written shaders get no loop:

```text
n#0 = 0 + 1      turn#0 = sin(Age * n#0) / n#0
n#1 = 1 + 1      turn#1 = sin(Age * n#1) / n#1      …
Height = turn#0 + turn#1 + turn#2 + turn#3
```

`min` and `max` join the turns with Min and Max, and `average` divides the sum by N. One turn is its own value. There is no first value that somebody would have to choose.

**One node keeps its own instructions.** Each calculation of each turn is a node of its own, and its owner is the line, the calculation in it and the turn. No pass merges the instructions of several nodes, of several turns neither.
Only a value that two nodes calculate exactly alike is calculated once, as everywhere ([effect-ir.md](effect-ir.md), section 2.2).

**Types**

| The turn gives | `sum`, `average` | `min`, `max` |
| --- | --- | --- |
| Scalar | Scalar | Scalar |
| Vector2, 3, 4 | the same, part by part | the same, part by part, like the nodes. So the result can be a vector that no turn gave |
| Color | Color, part by part with the alpha | the same |
| Int | Scalar | Scalar |
| Bool | a mistake: write `x > 1 ? 1 : 0`, and the sum counts | a mistake |
| Matrix | a mistake | a mistake |

Add, Min and Max take Scalar and vectors today, and refuse a Color and an Int (tried). So a Color goes through Color to Vector4 in each turn and back once at the end, and an Int becomes a Scalar. `index` is the plain number of the turn, as if it stood there, so it fits an Int input such as `sampleIndex` too.

To find the nearest of several points, and not only its distance, `min` is not enough. That needs the general form below.

**How the reader does it**

- **`max 8 { … }` beside `max(a, b)`:** clear after two words. A name, then a number, is a mistake in every line of today ("'8' is too much here"). So `max` and `sum` stay free as names: `max = 3` and `max + max(1, max)` still read as they do now.
- **Names inside fit.** A calculation inside a line has a name that nobody can write (`waves#2`), and its owner is the argument of the line that it ends in. A calculation in a turn is `waves#1.0.2`: the block of the line, the turn, the calculation. The same rule finds its owner. A line that nothing reads belongs to the block. Changing 4 to 5 adds the nodes of one turn, and those of the others keep their ids.
- **Lines from `{` to its `}` are joined first,** and a place in them is a line and a column again. While the `}` is missing, the block ends at the latest before the next input or output, so the pins stay. The pins in the Inspector, the list of words and the names of a text with a mistake all take the joined lines.

**Messages**

| Somebody writes | Message |
| --- | --- |
| `max 8 (…)` | The turns stand in curly brackets: `max 8 { … }`. |
| `sum { … }` | How many turns? Write `sum 8 { … }`. |
| `sum n { … }`, `sum 2.5 { … }`, `sum 100 { … }` | The number of turns is a plain number from 1 to 64. |
| `sum(a, b)` | There is no call `sum`. `a + b` adds two values, `sum 8 { … }` adds turns. |
| the last line is `d = …` | The last line in the brackets is the value of the turn. Write `d` below it. |
| nothing in the brackets | The brackets are empty. Write the value of a turn. |
| no `}` | The `{` of line 3 is not closed. It marks line 3, not the end of the text |
| `input` or `output` inside | Inputs and outputs stand outside the brackets. |
| a name from inside, read outside | `offset` stands in the brackets of line 3 and counts only there. |
| a name inside that an outer line has | The name `offset` is taken by line 2. As everywhere, so nobody has to know which one is meant |
| `index` outside | `index` counts only in `sum`, `average`, `min` and `max`. |
| one inside another | One of these cannot stand inside another yet. |

A mistake names its line once, not once for each turn. Only when a single turn has it, the message says which: `Line 5, turn 3: …`.

**Limits**

| | | Why |
| --- | --- | --- |
| Turns | a plain number from 1 to 64, no name and no calculation | the converter has to know it when it exports |
| Calculations | 1,024 in a Code node, after writing out. 64 turns have room for 16 each | as without turns |
| World Fields | at most 4 reads in all turns together | FXC took 105 s with 5 |
| In each other | not for now | two meanings of `index`. A second block can read the first |
| Ending early | no | a particle that stops early saves nothing in a block of 32 on the CPU |

**What it costs.** It grows evenly: N turns cost N times one turn. Nothing is saved against the same lines written by hand, and nothing is lost.

The line above, written out by hand, in the Update of the sample CPU Fountain, once on the CPU and once with Runs On: GPU (2027-01-01):

| | Without | 8 turns | 64 turns | Each turn |
| --- | --- | --- | --- | --- |
| VM of the CPU: instructions of the Update | 30 | 76 | 412 | 6 |
| VM of the GPU: instructions of the Update | 17 | 57 | 337 | 5 (a constant is none) |
| VM of the GPU: register words of a particle (at most 512) | 15 | 24 | 136 | 2 |
| VM of the GPU: bytes of the kernel | 1,680 | 2,992 | 12,176 | 164 |
| Written shader: statements | 23 | 69 | 405 | 6 |
| Written shader: instructions of FXC | 701 | 1,061 | 3,569 | 45 |
| Written shader: time of FXC, one run beside other work | 0.3 s | 0.5 s | 2.1 s | 0.03 s |

What stands in the brackets decides, not the number: a Curl Noise in each of 16 turns took FXC 8 s ([foundation-2.md](foundation-2.md), P7). **Time in play is not measured.** It needs a quiet machine, and is open.

**What somebody sees**

- Beside the line of the block stands its result. Beside a line inside stands its value in the first turn, as `0: 0.565`.
- The card shows the lines as they are written, with the number of calculations: `4 turns, 24 calculations`.
- A random number is the same in every turn, as it hangs on its Sample Index and not on the node. For another one in each turn: `randomScalar(sampleIndex: index)`. The page for users says so.
- **Turn into cards** writes the turns out as cards. The way back gives lines, no block.
- **The page for users** begins with what it is for, and has the four examples of the picture, each with its own: blur, outline, waves, nearest point. Only then come the rules. It says that the number of turns is fixed at export and that no turn ends early.

**Possible later: the general form.** `waves = repeat 4 from 0 { waves + … }`, in which the name of the line is the value of the turn before. It could do what the four cannot: a product, octaves that fold a position, the nearest point itself. The user found it too special: it does not say what it is for. It is not built.

**Other ways:** a real loop in the VMs would make a short kernel, but the instructions that run are the same number, both VMs and the written shader would need jumps, and an owner would no longer say which turn. `for` with lines that change a name would make order mean something, as nowhere else in Carina.

### 2.3 In the graph of a picture

Reading a texture around a pixel, for a blur or an outline, is to be a main use of section 2.2. So a Code node has to work in the graph of a Procedural Texture or Material first.

**Built** on 2027-01-01 (piece 7). Before that a Code node was refused there, because every sign, plain number and call without `image.` was a node that a picture does not have.

| | |
| --- | --- |
| Signs and numbers | become Image Add, Multiply …, and Image Constant. A number has all four channels; `(1, 0.5, 0)` has 0 in the fourth |
| Calls | `sin(x)`, `max(a, b)`, `vector2(x, y)` mean the image node of the same name. `image.` may stand in front, and is needed for what only a picture has: `image.uv()`, `image.textureSample(uv: …)`, `image.lastPicture()`. A node without inputs needs no brackets |
| Values by their place | as in an ordinary text: `clamp(x, 0, 1)`, `step(x, edge)`, `smoothstep(x, 0.1, 0.4)`. In a picture these are fixed numbers on the card, so a calculated one is a mistake that says so, and for `lerp` how to write it: `a + (b - a) * x` |
| One part of a value | `s.red` … `s.alpha`, `s.x` … `s.w`: Image Channel. An output or a value of the node with that name goes first |
| `a > b`, `c ? a : b` | there is no image node that chooses. Refused with a message that names `step` and `lerp` |
| The value beside a line | Core calculates the line as a picture of its own. "–" when its program reads the UV, a texture, the last picture, the surface or a particle, as each pixel has its own then |
| Mistakes | with their line, as everywhere |
| Last Picture | only in a Procedural Texture that repeats, and it reads whole cells there: no blur with half a pixel |

- **Which kind a text is,** says its place. A file has `"picture": true` for a shared asset, as nothing stands around it. A text that is pasted into the other kind is read again there; what it cannot say there is a mistake with its line, and a wire that no longer fits is gone.
- **Pins of the picture's card** (a value of an image node that is an input of the Texture or Material) keep their wires when the node becomes text and back, as the node keeps its id.
- **One number into a pin of one number** takes no Image Channel any more, so a picture as text has the program that it had as cards. `--code-pictures` turns each of the 144 different bundled pictures without groups into texts and back: the program is the same to the byte. Color Ramp with keys, Curve, Distance to Lines and Particle Parameter stay cards beside the text.
- An Image Constant with a pin for one channel has four numbers in its type, also when they are equal at first.
- **A card between the chosen ones** that is not chosen itself is refused when cards become text, in every graph: the text would need its own value.

**Cost of the two examples.** Written out by hand with image nodes in a Procedural Material, compiled today:

| | 4 turns | 8 turns | 16 turns | 64 turns | Each turn |
| --- | --- | --- | --- | --- | --- |
| Blur: reads of the texture per pixel | 4 | 8 | 16 | 64 | 1 |
| Blur: steps per pixel | 12 | 24 | 48 | 192 | 3 |
| Blur: bytes of the program | 528 | 976 | 1,872 | 7,248 | 112 |
| Outline: reads of the texture per pixel | 5 | 9 | 17 | – | 1, and one of its own |
| Outline: steps per pixel | 18 | 34 | 66 | – | 4 |
| Outline: bytes of the program | 720 | 1,296 | 2,448 | – | 144 |

- The directions are numbers, so their `sin` and `cos` cost nothing. A radius that changes with the age adds 10 steps for 8 turns.
- **Limits of a material:** at most 3 of the 8 registers are used, 4 with the changing radius. The limit of 32 operations that #356 names is gone from the compiler; a program has 65,536 rows. The 4 texture slots do not matter here, as every turn reads the same slot. The part of #356 that matters is the last one: the card has to say how heavy a material is, as 16 reads for each pixel of a large sprite are much.
- A Texture Sample can stand in a Procedural Material only. A blur in a Procedural Texture is not possible.
- Time on a graphics card is not measured, nor the programs in the three engines.

## 3. Text, cards and files

**The text is the truth of a Code node; its nodes are made from it.** A formula in a number field (#621) is the other way round: its text is made from the nodes. *Why different:* one line has nothing to lose, while a text of twenty lines has comments,
empty lines and an order that belong to its author. There is still one truth, because nobody can touch the nodes: they are not shown.

| | |
| --- | --- |
| In the file | the text stands line by line in `graphs`, under the name of the card, like every graph. `"view": "code"` in its `settings` says that it is shown as text. No `layout` |
| In memory | the group's child graph as always, and beside it the text. Reading the text is the only way to change it |
| A line `a = x * y + z` | the node `a` is the last calculation, the `+`. The inner ones belong to its pin, with the same mark as a formula in a field (`ExpressionOwner`) |
| Ids | from the card and the name of the line, and inside a line its number: `flicker`, `flicker#2`. Editing a line touches no other line, and the card can get another name. An id that does not follow so (of a copy, a renamed pin) stands in `ids`, as everywhere |
| Names of pins | a renamed input or output keeps its wire when exactly one input went and one of the same type came in the same edit. Otherwise the wire goes, with a message and Undo |
| A file with a mistake in it | opens. The lines that can be read give the pins; the card says what is wrong; only the export stops, as for every line that cannot be read |
| Undo | while typing: the letters. When the field is left or after a pause: one step of the document |
| Group library | as other groups, with versions and locks. A locked one shows its text for reading |

**Turn into code** takes the selected cards, makes a group as **Group selected nodes** does, and prints it. Names of cards become names of lines; a value that is read once goes into the line that reads it when it has no name of its own.
Cards that text cannot hold are named, and nothing changes. **Turn into nodes** is always possible: inner calculations become cards, the graph is arranged, and the comments become one comment card. Both are one Undo step, and both give the same package values.

## 4. Mistakes

`LineSyntaxException` has a column; a graph read from a file has all its mistakes at once (`EffectReader`). The field needs both for one text: line and column in the text **as the author wrote it**, also for what comes later:

| Found by | Points at |
| --- | --- |
| Reading | line and column |
| Types, places, cycles | the line and the call in it |
| Running on the GPU (**built**, section 11) | the line, in the text, the Inspector, the card and the message of the export |
| Converting (a limit, a texture that is missing) | the node's id → its line and column. A table from id to place is made when the text is read |
| A value that is wrong in play (division by 0, #581) | the same table, when #581 is built |

## 5. What it needs of the foundation

- **P4 is not needed to begin.** The note on this issue feared that the lowering would be written twice. It is not written at all: a Code node is gone before lowering, as groups are.
- **The owner on the GPU is there without P4.** P3 gave each operation of a kernel the node that it comes from, and that id stays through the lowering of groups. So a mistake leads back to its line. Only the listings of a kernel still show names of their own (`update00022`) until P4.
- **P7 and P8** write one statement for each instruction with the name of its node beside it. A Code node then reads almost like its text in the shader. Nothing to do for it.
- **#621 step 5** (completion) comes first. It has to be made for a text with several lines, and say so in its interface.

**The rule of owners holds** by itself: `--ir-owners` sees ordinary nodes. A Code node is no owner of an instruction, and there is no operation "code". A test looks for exactly that.

## 6. Limits

The limits of the place count as for cards. A Code node of its own: 400 lines, 4,096 letters in a line, 64 brackets deep (as #621), 64 turns, 1,024 calculations after writing out the turns. The card shows the number of calculations, so that a loop is no surprise.

## 7. AI interface

`libera_graph_read` gives the text of a Code node instead of its nodes. One new tool, `libera_graph_set_code` (card, text), also as a step of `libera_graph_apply_plan`; it answers with all mistakes, each with line, column and near names, and changes nothing when there is one.
`libera_graph_create_node` makes an empty one. `libera_graph_describe_node_ports` names what can be called in a place already.

## 8. Order

| | Piece | Size | Needs |
| --- | --- | --- | --- |
| 1 | Language: a text of several lines with calculations inside, comments, ids, table of places; saving; converting on both sides (**built**) | M | – |
| 2 | Card, text field, list of pins, mistakes, Undo (**built**, section 11) | L | #621 step 5 |
| 3 | Compare, `and` `or` `not`, `? :` (**built**) | S | 1 |
| 4 | Turn into code, turn into nodes (**built**) | M | 1, 2 |
| 5 | AI tool, pages EN and JA, operator skill, a sample that reads well (**built**) | S–M | 2 |
| 6 | Owner on the GPU in messages (**built**, section 11) | S | – |
| 7 | **Built.** In the graph of a picture (section 2.3) | M | the old forms gone from the reader (#564) |
| 8 | **Built.** `sum`, `average`, `min`, `max` (section 2.2), with blur, outline, waves and nearest point as tests and on the page | M | 3, 7, #564 |

1 to 5 are the first version. Files: `Converter/Compiler/Language` (a new `CodeText.cs`, `LineParser.Expression.cs`), `Editor/Models/Graph` (`GraphSnapshot`, `EffectForm` in the compiler), `Editor/ViewModels/Graph` (`GraphWorkspaceViewModel.Code.cs`), a new view in `Editor/Views/Graph`,
`Editor/Services/Mcp`, `docs/site/carina.md`, a page `code-node.md`. No file of Core or of a plugin.

The editor has no text field with several lines, marks and line numbers (kernel text uses a plain box). **Recommended:** the box we have, with a layer for marks and numbers behind it, as the field of #621 needs the same marks; no new package. If selecting and scrolling
long texts turns out badly in piece 2, look at a ready-made control then.

**Tests**

- The example as code, as cards and as formula of a pack: equal values on both sides; code and cards also equal instructions.
- `--ir-owners` over a graph with code; no owner is the card itself.
- Every text goes to nodes and back; every sample group without Signals to code and back gives the same package values.
- Changing the name of a line changes no value (a random number hangs on its Sample Index, not on the id).
- Damaged texts with a fixed seed: never an exception that is no message, always a place inside the text.
- One engine question, for the example on both sides.

## 9. Decisions

| | Question | Recommended |
| --- | --- | --- |
| 1 | What is a Code node? | a Graph Group shown as text |
| 2 | Which language? The issue says "the one of the kernel text, made larger" | Carina, decided the day after the issue. Kernel text stays as it is |
| 3 | What is the truth, text or nodes? | the text, for Code nodes only (**agreed**, see below) |
| 4 | Where do pins come from? | from the text; the Inspector writes its lines (**decided**, section 1.1) |
| 5 | A wrong text while playing | the last good one plays on |
| 6 | Choice in a line | `c ? yes : no` (**agreed**, see below) |
| 7 | Loops in the first version? | no, piece 8. `sum`, `average`, `min` and `max` with a number of turns (**decided**, 2027-01-01, section 2.2); no general `repeat` |

**3 and 6 were put to the user** with the picture on 2027-01-01. The user went on to the details without an objection, so they count as agreed: the text is the truth, `condition ? a : b`, and the value beside each line. In 3 the price is that a Code node cannot be edited half as text, half as cards. In 6 the question was what an artist reads more easily: `Age > 2 ? red : blue` or `select(Age > 2, blue, red)`. The second needs nothing new, but the order is that of the card: False first.

## 10. Not in it

Signals, state and loops with an end that is worked out in play; HLSL, C++ or an engine's language in the graph (decided in the issue); a debugger that walks through lines; text for a whole stage in the place of its graph.

## 11. What is built

Piece 1 of section 8, without anything to see. `Converter/Compiler/Language`:

| File | What it does |
| --- | --- |
| `CodeText.cs` | `Read(text, card, before, place)` gives the graph, all mistakes and the place of each node in the text; `Write(graph)` gives the text of a graph, or names the cards that no text can hold. It does not know what is saved |
| `LineParser.Code.cs` | one line: an input, an output or a name, with calculations inside and a comment behind |
| `EffectReader.Code.cs` | these lines go through the reader of all other lines, so a node, a pin or a type is the same there. Beside it: circles, near names, what cannot be called |
| `NearNames.cs` | "Did you mean clamp?" |
| `EffectReader.cs`, `EffectPrinter.cs` | `"view": "code"` in the `settings` of a graph, the text in its `code` |
| `GraphSnapshot.Code` | the text beside the nodes that it gives |

- **The text is the truth** (question 3 of section 9). Only `GraphSnapshot.Code` and its few lines in the reader and the printer say so; `CodeText` reads and writes a text and does not know what is saved.
- **When nodes and text differ,** because something changed the nodes of a Code node without its text, the nodes are saved, as an ordinary Graph Group: they are what plays. The editor does not do this: the nodes of a Code node change only by its text.
- **A name of a line has no `#`,** as the calculations inside a line are called by it. An input and an output cannot have one name, as both are lines: when a group with two such pins is written, one of them gets a number.
- **A pin stays when only its value is wrong** (`Life : input Scalar = oops`), so the wires around the card stay too.
- **Nothing is read as one:** `sin(a) + sin(a)` is two calculations, and `time * time` reads the time twice. Whoever wants one gives it a name.
- **In the file the call is `group(…)`,** as the node is one; the view stands with the graph inside.
- Tests: `--code-text`, and `--ir-owners` for the owners. Text and cards give the same bytes of a package on both sides, and so does another name of a line.

### Piece 2, the card and the page

- **Pins while the text is wrong.** A pin whose line cannot be read stays with its id and its wires. The file keeps it in the settings of the graph as `"pins"`, a list of the lines they had; it is gone as soon as the text is right.
- **One way in.** `GraphWorkspaceViewModel.SetCode` takes every new text, from the page, the Inspector and the AI tool. It is one undo step; letters typed without a pause of a second are one step together. `CodePins` turns an edit of the Inspector into a change of the lines.
- **Wires.** One goes only when its pin goes or gets a type that does not fit; the status line says so. A line that is cut and put in again while typing has its wire back.
- **Views.** `CodeView` (the page), `CodeInspectorView` (inputs and outputs), `CodeCardLines` (the card). Words, colours and messages are those of the number field (`CompletionPopup`, `FormulaCompletion`, `FormulaInk`, `FormulaMessages`). `CodeInk` draws a long text line by line and makes only the changed lines again.
- **The value beside a line** is calculated by Core with the values of the inputs in the text (`CodeValues`), at most for 100 lines.
- **A text with a mistake is not converted**, so the engine keeps the last package.

- **The page has the text and the values, nothing else** (the user, 2027-01-01). Lists, buttons and parameters, also later ones, go into the Inspector.
- **The text that somebody typed is never written anew.** Only line ends become `\n`. An edit in the Inspector changes the lines of its pin and the names that read it, and leaves every other byte.
- **One name for a type:** the one of the pins, so `Int`. The files of the graphs say `Int` too, and still read `Int32`.
- **The input method:** while a word is being composed, no list takes Enter.

### Pieces 3 to 5

- **Signs** (`CodeSigns`): `<` … `!=` are the card Compare, `and` `or` `not` the cards And, Or, Not, `c ? a : b` the card Select with a Bool. Text and cards give the same package. Order: `? :`, `or`, `and`, `not`, comparisons, `+ -`, `* /`, minus in front. `a < b < c` is a mistake with the right form in its message.
- **A number on a pin that takes only a wire** (`x > 1`) becomes a constant node, which belongs to its line.
- **Nodes ↔ code** (`GraphWorkspaceViewModel.CodeCards`): a name that somebody gave a card becomes the name of a line; a card without one that is read once goes into the line that reads it. Cards that no text can hold are named, and nothing changes.
- **Values beside conditions:** the editor's own calculation has no Compare, so `CodeValues` puts Steps in its place. Only for the numbers on the page; the effect has the Compare.
- **AI:** `libera_graph_set_code` and `code` in a plan. Reading a graph gives the text, the pins and the mistakes of a Code node, not its nodes.
- **Sample:** `CpuTextReveal`, Letters ▸ Spawn ▸ When it lets go.

### Piece 6, a mistake that only the GPU has

- `GpuRenderGraph` marks the exception with the node that it cannot translate (`NodeAvailability.Mark`). `CodeText.Find` looks for that node below the card and gives its line; `CodeText.Where` writes it into the message: `'embers', line 8: …`. A node that stands in no text changes nothing.
- It is asked on every edit, as for cards (`RunsOnProblems`), so the line has its wave, the page and the Inspector say it, and the card outside names the Code node and the line. The export and `libera_graph_set_parameter` name it too (`line`).
- The text stays right: it has no mistake of its own, so it can be turned into nodes and plays on the CPU.
- The first mistake of a card on the GPU is the only one known, as the translation ends there. The next one comes when it is repaired.

### As a shared asset

A Code node is saved, placed again, updated, locked and detached like every Graph Group; its text goes into the library and comes back to the letter. The commands work on the card of the open text as well (`GroupInHand`), so the Inspector has the same blocks in both. An update finds the lines of the other version by their names.

`--code-node` tests the way of somebody in real windows; `LIBERAFX_CODE_PICTURES=<folder>` writes its pictures.
