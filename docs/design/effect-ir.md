# The effect's language, its instruction IR and its binary form (#395, #225, #589)

Status: design, 2026-12-30, on main at bfee3c804a. Built since: P1, P2, P3, B1a, stages 1, 2, 3-CPU and 3-pixel, the first half of 3-GPU, 4 and 5 (section 6); what stage 2 changed is in section 1.4, and the saved file in 1.5. The decisions are in the skill `liberafx-design-decisions`,
`references/runtime.md` (2026-12-29); this page says how they are carried out.

Numbers are marked: **measured** (timed), **counted** (from source, samples or packages), **calculated** (from counts), **guessed**.

## In short

- **Carina is the effect**: the form that the author makes and the file keeps. The graph and the text are two views of it, and a package is its compiled form.
- **Pyxis is the compiler's instruction form.** It is made anew at each conversion, never saved, and never goes back into the graph. Section 2.1 says what each layer answers for.
- **One node is one call. Several nodes never become one instruction.** A test in CI keeps the account of every node.
- **There are two levels:** the *effect language*, Carina (what the author made, saved), and the *instruction IR*, Pyxis (what the optimiser works on,
  never saved). Today's three intermediate forms of the converter become the second one.
- **#225 is further than its issue says.** The 32-byte instruction, the constant pool and the typed registers are in. Its particle
  record has rows of 16 bytes and holds the named attributes. Open is only their time, which is not measured.
- **#589 is a change of the package only.** 65.5 % of the bytes of the sample packages are JSON (counted), and about a third of that is
  text that no game reads.
- **Users convert and export once** if all changes of the package and of the file reach them in one release. The parts may land one by one
  before that, in any order that section 5 allows.

## 1. The effect language and the file

The language is called **Carina** (user, 2026-12-30).

### 1.1 The file

A project stays one JSON file. Each graph has its text and its look:

```json
{
  "format": 1,
  "graphs": {
    "flow/update": {
      "code": [
        "place    = particle.position * 0.65",
        "flow     = curlNoise(place, seed: 17, octaves: 3, gain: 0.5)",
        "on update {",
        "  particle.write(velocity: flow)",
        "}"
      ],
      "layout": { "flow": { "x": 330, "y": 0, "title": "Curl Noise" } }
    }
  }
}
```

| Part | Holds | Rule |
| --- | --- | --- |
| `code` | everything that counts for the result of the graph | a list of lines, so that a change of one node is one line in Git |
| `layout` | places and an optional `title`, found by the name of the line | look only, but for the names of assets (section 1.5). A line without a place is arranged by itself; a place without a line is dropped |
| JSON beside it | curves, references, settings, GPU attributes, spawn shape, renderer settings, comment cards | what is no calculation |

- Child graphs are not nested. They stand in `graphs` under the path of line names, not of display names, so that renaming a card changes
  one `title` and nothing else. The exceptions are in section 1.5.
- CPU or GPU is a value of the card (#562), beside the graph. The grammar does not know it.

### 1.2 The grammar

The whole grammar, with examples that a test reads: [carina-grammar.md](carina-grammar.md).

| Form | Meaning |
| --- | --- |
| `name = call(argument, pin: value)` | one node; the name is its name in the file |
| `name = a * b` | one node for each of `+ - * /`. Everything else is called by name |
| `name = other` | a named reroute: a value with a name (`NamedValues.cs`) |
| `call(…)` | a node whose value nobody can read (a renderer, Life Time) |
| `name : input Scalar = 0` | an input of the graph, also a value that goes into a material |
| `name : capture Vector3` | an input that is fixed at the spawn |
| `signal Name : WorldPosition` | a Signal from the game |
| `output name = value` | an output of the graph |
| `on Name { … }` | what happens when a Signal comes |

- Values: `1.6`, `(0, 7.4, 0)`, `true`, `'text'`, `.Across` (a choice). Text has single quotes, as double ones become `\"` in JSON.
- A node with several outputs is read as `place.position`; without a name it is the first one.
- Types are written at inputs and Signals only. All others follow.
- **Order counts only inside `on`.** Outside, lines are values, and their order means nothing. All values that a program writes to a particle
  stand in one `particle.write(…)`.
- Nodes with state (Burst, Delay) stand inside `on`; their values may be read outside: `total = rate + initial`.
- Nested expressions are allowed in GPU kernels and code nodes. Each operation in them is a node all the same, with the line as its place.
- **What cannot be read stays as it is.** An unknown call or a broken line keeps its text, is a closed card, and stops only the export. The other
  lines of the graph open.
- **A code node** is a group, `fade = group('Fade', age: particle.age)`. Its text is in `graphs`, in the same language, and its settings say `"view": "code"`. Its operations are
  instructions of their own; the node is not one large instruction.
- **Not shut out:** a program that runs for each cell of a grid, reads its neighbours, writes a second copy and runs several times a frame.
  It needs a new kind of graph with calls for reading and writing cells. No rule above speaks of particles, except `particle.*`.

Counted in a trial with three samples: every node could be written, and the files went from 29.7 to 7.4 KB, 31.7 to 6.3 KB and
47.5 to 12.0 KB. Those texts were made by hand. Since stage 2 a printer makes them (section 1.4).

### 1.3 The identity of a node

Today a node has a GUID, and much depends on it: values that a game sets, the debugger, material links, ids that the converter derives.
[file-conversion.md](file-conversion.md) promises that ids that can be seen from outside stay. In the text a node has only a name.

- The package keeps 16-byte ids. For a new node, the id is made from the asset's id and the path of line names (as `NewId` does it).
- **A converted node must keep its old id.** Otherwise every value that a game stores by id is lost. So the file has a small table `ids`
  (path of the name → GUID) beside the graphs, only for nodes whose id is not the derived one.
- Renaming a line in the editor writes the old id into that table. Renaming it in a text editor makes a new node. See section 7, question 1.

### 1.4 What is built (stage 2, 2026-12-30)

`Converter/Compiler/Language`, a part of the library. Since stage 5 every project and module is written and read with it.

| File | What |
| --- | --- |
| `EffectLine.cs` | one line: its words, its forms, its errors with their column. It never calls itself, so no line is too deep |
| `EffectFile.cs` | the JSON around the code, and its one way to be written |
| `EffectCalls.cs`, `NodePins.cs` | names of calls and pins, all from the node definitions. A node can choose its name with `"call"` in its JSON; the others get it from their kind (`ImageNoise` is `image.noise`). Every built-in node has a short one; a node of a project has its namespace in front. The long name, such as `LiberaFx.Gpu.Fluid2D`, is always read too. An input whose id is one letter has a word with `"call"` in the same way (`clamp(value, min, max)`); its id is still read, and the word stands for the value on the card too. A word that was changed later stays in `"formerCalls"`: it is read and never written |
| `EffectReader.cs` | text → graph. All problems at once, each with graph, line and column |
| `CodeText.cs`, `LineParser.Code.cs`, `EffectReader.Code.cs` | a graph that is the text of a Code node (#612): several calculations in a line, comments. [code-node.md](code-node.md), section 11 |
| `EffectPrinter.cs` | graph → text. It reads its own text again before it gives it out, so what the language cannot say is an error and never a loss |

`Tests --effect-language` (counted): all 105 samples, and each node of the catalog alone, come back as the same graph, with nodes, wires, values, ids and places, and the
samples give the same package bytes. A second print is the same text. Damaged text is tried with a fixed seed.

**Signals, state and Spawnable Groups are in it already**, as every sample has them. For stage 4 remains what the graph model does not have.

**Where the design had to bend:**

- **The node of an event has its line**, `update = particle.stageEvent()`, and `on update { … }` is only its wire. One node is one line, and `on` alone could not hold its values and its place.
- **In an `on`, each line hangs on the Signal of the line before it**, and the first on the Signal that `on` names. A Signal has one destination in the graph, so this says all of it. Another
  output is `on sequence.then_1 {`; a second Signal pin is an argument (question 8).
- **Particle attributes are read from their node**, `attributes.velocity` of `attributes = particle.read()`, and not from a word `particle` that has no line.
- **Lines have the order of the nodes in the graph**, and 16 % of the wires (counted) read a line further down. An order by use would move lines when a wire changes.
- **`x: @`** says that the value stands in `data`: curves, tables, long text. What a wire hides is kept there too (`held`), so that it is back when the wire goes.
- **A value whose type is not that of its pin says so**, `mode: int 1`. Old samples have some, and also values for pins that are gone. The text shows them; the editor does not.
- **A name that is no plain word has backticks**, `` `Hit position (captured)` ``. Pins of a group have the name of their line in the graph inside, never an id.
- **Names stand in place of ids** (a preparation for stage 5; the saved project and its packages keep their keys). They come from the definitions: a pin of a node inside is
  `gone.directionU`, the word of that node, or the `Call` of a port, such as the case `End:` of an enum; a renderer is its call, `rendererType: 'particle.spriteRenderer'`; a node of an enum is
  `enumSelectScalar.LifecyclePhase`, its input `Phase : input LifecyclePhase`; an exposed value in `settings` names its `Line`. A name that could mean two things is not used, and that pin
  shows its id. A renderer or a pin that nobody knows keeps its id and its wires, and the reader says so.
  Still shown (counted in the 105 samples): `link` of a particle parameter (14) and `shared` of a point set of another file (2).
- **A named reroute is a name and no call** (user, 2026-12-30): `` `Flake noise` = noise.value ``, and the lines that read it say `` `Flake noise` ``. The cards that read it are no
  lines; they stand in `layout` under the reroute (`uses`: place, title, and the pins `to` which each leads). A reroute that has the name of the very line it reads is no line either
  (`reroute` in the layout of that line). Ids of these cards are not saved, as with comments. A card that no reroute belongs to, or that leads to a pin twice, stays a line, so nothing is lost.
- **A vector of values is `vector3(x, y, z)`**, and `(1, 2, 3)` is the constant one, which has the call `constantVector3` where a line needs one. One number is a **Scalar** in every word of the
  text, as on the pins of the cards: `input Scalar`, `randomScalar`, `selectScalar`.
- **The order of wires, polymorphic types and missing lists of parameters** were kept in a block `today` until stage 5. Now `EffectForm.Of` gives a graph its one form (section 1.5).
- **The state of a GPU particle is one value in `data`** until its kernels are nodes (#562).
- A closed line gives its text back unchanged. Its place in an `on` is kept, and it is read again as soon as its neighbours let it.

### 1.5 The saved file (stage 5, 2026-12-30)

| Member | Holds |
| --- | --- |
| `format`, `assetId`, `settings` | the number (1), the id of the effect, the settings of the effect that are not at their default |
| `module` | only in a `.lfxgroup`: name, revision, locked |
| `graphs` | by the path of line names: `code`, `settings`, `data` (what does not fit into a line), `layout`, `comments`, `ids`, `links` |
| `dependencies`, `history` | as before; the Undo states stay packed JSON graphs |

A member that this version does not know is kept and written back.

**One writer, one reader.** `ProjectDocumentWriter` writes projects and modules, `ProjectDocumentReader` and `GroupAssetLibrary` read them. The form before is refused ([format-versions.md](format-versions.md)).

**One form of a graph.** `EffectForm.Of` gives the form that is written: wires in the order of the node where they end, there the Signal first and then its pins in their order; every member of a polymorphic family as its base, typed by its wires; ids of
curve keys and comments from line and place. Two graphs are the same when these forms are.

**Which name counts.** Packages use the name of the line, and the title is look only, with one exception: the names of materials, textures, models, vertex animations, Spawnable Groups, particle systems and fluids are the names under which engines import and games
find them. There the line takes its name from the title, so renaming such a card changes its line, the lines that read it and the paths of its graphs. The id stays.

**Saving.** The printer reads its text again before it gives it out. The bytes go to a temporary file, are read back, and replace the old file only when they are the same effect. When either refuses, the old file stays and the message is shown.
Only the state is taken on the window's thread; the text, the check, the writing and the reading back run beside it, and opening reads beside it too. Files are opened and saved one after the other, in the order in which they were asked for.
A save that waits takes the state of the moment when its turn comes, and stands for every further one of that project until then. A tab and the program close after the saves that run. `Tests --project-save` checks it without a window.

**Lines that cannot be read** (`EffectReader.ReadToOpen`). The line is a closed card, an unknown node of its own kind, with the text and the reason. When the graph around it cannot stand without it, such as a particle without its Update, the card around it is closed as well,
until the rest is a graph. `GraphValidator` asks nothing of closed lines and of their wires, and nothing that seems to be missing beside one is added. Tried on 1062 projects with one damaged line each: all open in the editor, and each line is saved as it was.
A file that is no whole JSON does not open, and the message says at which line.

**Not in it:** the Undo states and the clipboard stay JSON graphs. States are packed as differences and have to open quickly, a pasted node has no line yet, and the conversion steps work on that form.

**Counted** (105 samples): 16.9 MB became 8.6 MB, and 169,144 lines. Of 309 packages 294 are the same bytes as before; the other 15, of five samples, differ only in the order of instructions and registers, and play the same particle values (241 frames in Core, no
record of 4.0 million differs).

## 2. The instruction IR

### 2.1 Levels

```text
 file text  ⇄  effect language  ⇄  graph in the editor
                     │  lower: one node → one or more instructions
              instruction IR  → passes (once, for all)
                     │  write: rules of the target
        LFXB (CPU)   LGPK (GPU)   PFX1 (pixel)   Vela (GPU, as text)
```

**What each layer answers for.** A question is settled in one layer, and the layers below take the answer as it is.

| Layer | Gets | Settled before it | Answers for | Leaves to the next |
| --- | --- | --- | --- | --- |
| **Carina** | what the author makes, in the graph or as text | nothing | what the effect does: nodes, wires, settings, names and ids, the order of actions | how a node is calculated |
| **Pyxis** | one list of instructions for each program (a stage of a particle, a Render Graph, a picture, an Effect Graph), after the converter's work on the graph | types, the target of each program, groups, reroutes, the times of Signals | which values are calculated, once and only if they are read; fixed numbers; the node of each instruction; registers, where a target has them | how one operation is calculated |
| **Vela** | the functions that the catalogue names, and, for a GPU Particle as a shader of its own, one statement for each instruction | which operations run, and in which order | the formula of an operation, the same on every engine; buffers and bindings | the machine's code |
| **The platform's compiler** | HLSL, GLSL or C++ made from Vela | everything that an author can see | machine registers and instructions. It may join and reorder within the tolerance that an operation states | – |

| Settled where | |
| --- | --- |
| **Signals** | Carina says what a Signal starts and in which order. The converter makes nodes of the times on the timeline before Pyxis. In Pyxis sending is an effect that no pass moves or removes. In play Core sends them |
| **Lifecycle** | Carina has the settings (duration, loops, finish). Core decides in play when something starts, ends and is freed. Pyxis and Vela do not know it |
| **Spawnable Groups** | Carina has the group. The converter makes a program of its own of each, before Pyxis. Core starts, counts and reuses the instances |
| **The border CPU / GPU** | the card's **Runs on**, in Carina. The converter carries it out before Pyxis, so a program has one target from its first instruction, and no pass moves work across. An operation that a target lacks is refused by name |

The way to Vela as a shader of its own is built, but no product plays it yet ([foundation-2.md](foundation-2.md), P7 and P8). Nobody needs to write Vela for a node.

It replaces three forms (counted):

| Today | Where | What it knows about its nodes |
| --- | --- | --- |
| `ProgramIr`: one plan for each node. **Replaced 2026-12-30**; what is left beside the instructions is the row of each node in the package | `Converter/Cpu/VfxProgram.Ir.cs` | one plan is one node |
| `KernelGraph`: nodes with text ids. **Replaced 2026-12-30** after its lowering (`GpuIr.cs`); it stays the form in which a kernel is written and saved | `Converter/Gpu` | each lowered operator has an owner |
| `PixelProgramValues`. **Replaced 2026-12-30** (`PixelIr.cs`, `PixelIrPasses.cs`) | `Converter/Cpu` | one step has one node |

**Built 2026-12-30** as a project of its own, `Converter/Ir`, which knows no graph, no packet and no operation by name. GPU particles, GPU Render Graphs, GPU
ribbons, Custom Topologies and CPU sprites that the GPU draws go through it, with the same packets as before. So do all CPU programs (particle stages, root, child, Render Graphs on the CPU), with the same packages
byte for byte. Pictures (procedural textures and materials) go through it as well,
without the joining of steps.

The CPU keeps its own way to give out words of the value block, as it frees the words of an operand only after the result has its own; `IrRegisters` can
put the result where an operand stood.

### 2.2 One instruction

| Field | Content |
| --- | --- |
| `Op` | a number of the one operation table, with its types |
| `Type` | the type of the result |
| `Inputs` | for each: a value, and which lane of it; or a constant; or a parameter |
| `Node` | the one node it comes from |
| `SharedBy` | further nodes that calculated exactly the same. Only the sharing pass writes it |
| `Words` | the settings in exact bits (slot, index of a table, constant). The target binds them after the unread values are gone, as its tables hold only what is read |
| `Region` | reads count as equal only inside one region |

The table is `Editor/Assets/Vm/Operations.json`: one entry per operation, with its types and a number for each target that has it. `Type` is one of its types. Flags of an operation: works lane by lane,
reads the particle, reads outside, has an effect. The passes ask these flags and never the name of an operation.

**Regions.** Values form pure regions. Between them stand writes, events, `on` blocks, branches, state and Spawnable Groups. They
are in the IR in their order, and no pass moves or removes them. World Fields, Point Sets, depth, fluids, sorting and constraints are
named calls. A pass does not look into them; an equal call to a pure one is made once.

### 2.3 Passes and rules of the targets

| Pass | CPU particles | Root, child, Render Graph on the CPU | GPU | Pixel |
| --- | --- | --- | --- | --- |
| Fold constants (new) | inside the content of one card | no | inside the content of one card | yes |
| Calculate an equal value once | yes | no | yes (new) | yes |
| Remove unread values | all | no | all | all |
| Read a lane directly | registers are lanes already | – | yes | yes |
| Give out registers | yes | yes | yes, at most 512 words | yes, at most 8 |

- Pictures fold any constants. CPU particles and the GPU fold only inside the content of one card, from numbers of that card (#648, `nodes-out-of-the-body.md`, section 4.2). The pass is one (`IrPasses.FoldConstants`)
  and takes the calculation from the target; for particles and the GPU, Core calculates (`CoreValues`).
- The second column stays without passes because games set parameters there by node.
- **Registers are given out for a straight list:** a value lives from its instruction to its last reader (`IrRegisters`). A jump, or a loop whose turns are known only in play, would need another way to find how long a value lives.
- No calculation can stop an effect (#581), on no target, so none stays only for an error. What does more than give a value stays: a call of a custom node, a Signal, a curve that is a table of the host.
- Multiply-add is an operation that the author places. On the CPU it rounds twice (`a * b`, then `+ c`), on the GPU it is held to a tolerance.
  No pass makes it from Multiply and Add. The same goes for Saturate, Dot and so on.

### 2.4 The owner rule and its test

The rule: **an instruction belongs to one node.** The reasons: every way to build a graph costs the same, and each instruction leads
back to its node for errors and for debugging.

A list of owners alone does not prove it, as a pass that joins two nodes could simply forget one. So the test keeps an account. For all
samples and all three targets:

1. Every instruction names exactly one `Node`. More names are allowed only in `SharedBy`.
2. Every node that was lowered is in exactly one of these states: *has instructions*, *unread*, *constant*, *shared with node X*, *is only a lane*.
   The pass that takes a node's last instruction away writes the state. A node without instructions and without a state fails the test.
3. For *shared with X*, the operation, the inputs and the constants of both are equal, compared before the pass.
4. For *has instructions*, the operations are those that this node gives when it is lowered alone. This finds a node that took
   over the work of another one.
5. A counter-test: two passes made for the test, one that joins Multiply and Add and one that forgets an owner, must both be refused.

**The test** is `--ir-owners` (`Tests/IrOwnerTests.cs`, all bundled samples); `IrTests` (`Converter/Gpu.Tests`) has the passes and twelve kinds of wrong ones that the account must refuse. How it does
what is above:

- `IrAccount` compares the instructions before and after the passes (points 1 to 3, and that nothing moved).
- Point 4 is asked where a node becomes operators: each node is translated or lowered again and sees nothing of its inputs but their types and plain numbers. Variables and
  the converter's own steps (spawn shape, goals, start values) are not asked; what such a step adds belongs to the step.
- The last state is *only a place*, wider than *only a lane*: also a reroute, and a node that passes a value on as it is.
- A value that the front end made once for two nodes is written down for both (`AlsoFor`) and taken away by the sharing pass.
- The owner is the node as the last graph has it. Steps before the kernel (Graph Groups in kernels, Facing, SDF Collide, a shape by name) make new nodes with derived ids; the
  way from those back to the author's node is not kept yet.

Counted: 939 kernels in 105 samples, 46,953 instructions. Of the nodes, 37,560 have instructions, 5,004 are constants, 3,768 shared, 10,059 places and 2,679 unread. No
instruction joins two nodes.

**A lane read** is the one case that needs a word. `Component` makes no calculation; the operand of its reader names the lane. This is in on the
GPU, and `Component` was 39 % of the GPU instructions (counted). By the letter of the rule, the reader now does what two nodes say.
This design counts it as *where an operand stands*, the same for every operation. It is listed as a state of its own, so it can be
taken back alone. See section 7, question 2.

**The CPU's part** (`CpuIrWatch`) asks the same of every CPU program of the samples. Each node is translated again with plain values as its sources and must become the
same instruction, with the same numbers and outputs. The bytes of the package are read too: each instruction stands at its own node. A joined Multiply and Add is found in the
program, in a pass and in the package. Counted: 2,601 programs (three engines), 90,201 instructions; of the nodes, 91,056 have instructions or a place that the host reads, 3,282 are
shared, 1,482 places and 834 unread. In Core, `liberafx_cpu_particle_batch_tests` holds that every node of a batched stage has its own step.

**Pictures (built 2026-12-30).** `--ir-owners` has them as well: 1,032 pictures of the samples, 13,761 times a node lowered alone. A step, a row of numbers and the pixel's UV are
instructions; a wired row reads outside, as a wire may write any number. Two rules came with them:

- **A value passed on** (`IrPasses.PassOn`, flag `passes on`): x + 0, x * 1, x * 0, Min(x, x), a Lerp by 0, a Saturate of what is from 0 to 1 already. The readers read the input itself, bit for bit
  the same, and the node is *only a place*. The account wants a direct input; a look through one node at the next is refused. So `1 - (1 - x)`, a Step that is inverted, stays two steps.
- **No other order of sums and products.** It gave a node inputs that its author never wired. A picture that needs more than 8 registers may try orders of its *steps*, which changes no step.

Only a Power (`PowerPositive`) still uses one of the seven steps that were made for joining, as one node asks for it.

Two places broke the rule, and both **are gone since 2026-12-30**. The lifetime colour (converter, `fuseLifetimeColor` in Core, operation `0x49`): no bundled sample had it, in the converter or
at load, and the fountain fixtures that had it give the same bits. The number stays unused and Core refuses it. `PixelProgramFusing.cs`: it joined steps, and its `Reorder` even
changed the last bits. Counted without them: 103 of 105
samples convert as before, the other two fail with and without; materials have 16 % more steps (7 % by estimated weight), textures 17 %
(2 %). None needs more than 8 registers, and six stand exactly at 8. **The time was not measured.** Of the 545 joined steps, 73 come from one
node (Power, Curl, Tiles, texture reads). Those may stay, as an operation that one node lowers to.

## 3. #225: the GPU format and the particle record

### 3.1 What is in

| Part | State in the code |
| --- | --- |
| A: 32-byte instructions, constant pool, typed registers in words, no barrier | **in** (batch 5). [vm-typed-values.md](vm-typed-values.md) has the format |
| A lane needs no instruction; unread values are left out | **in** (#395) |
| One definition `Editor/Assets/Gpu/Layout.json` and generated readers | **in** (stages 0 to 2 of [particle-layout.md](particle-layout.md)) |
| Unwritten named attributes are not stored | **in** (3a) |
| Named attributes by name in Render Graphs and material links | **in** (3b), on GPU ribbons since #507 |
| CPU particles uploaded with only the rows that are read | **in** (#394) |
| Custom0..2 leave the fixed list | **in** (3c) |
| Rows of 16 bytes, no word for Alive, at most 64 bytes for the fixed part | **in** (4), time not measured |
| Named attributes in the record; the buffer `CustomData` is gone | **in** (5), time not measured |
| Values that nobody reads are not stored | open (6) |

Memory of the samples' particles (calculated): 9.77 MiB, then 7.95 with stages 4 and 5, then 6.19 with stage 6. Measured was only the other direction: 16 bytes
**more** cost 6.4 % (Unity) and 11.1 % (Unreal) at 983,040 slots, and nothing that can be told apart in small scenes.

### 3.2 What the IR adds

- **The record is declared once, from the IR.** The set of written and read attributes is a result of the IR: `particle.write` names all writes, and reads
  are instructions with the flag *reads the particle*. Built as the head of a program (P3 of [foundation-2.md](foundation-2.md)): the GPU's record and the upload of CPU particles come from it.
- The converter writes the final word into each read and write, so nothing is looked up during play.
- The LGPK header has the layout word at byte 52 (built with part 4). Offset 24 (the table hash) no longer covers a fixed stride of 80 bytes.
- Core calculates the layout again from the packet and refuses one that does not match.

### 3.3 In which part of stage 3 each lands

The parts have the numbers of particle-layout.md; the stages those of section 6.

| Part | Lands with | Why there |
| --- | --- | --- |
| 3b on ribbons, then 3c (both **in**) | stage P3, **before** stage 3 | needs no IR, only shaders and glue. It frees the word that part 4 needs |
| 4: new rows | stage 3-GPU | the same code writes the instructions |
| 5: named attributes in the record | stage 3-GPU, after 4 | the same readers again; one round of engine runs less |
| The same record for CPU uploads | stage 3-CPU | the read set comes from the IR then |
| 6: unread values | after stage 3-CPU, and only if a measurement shows a gain | it needs the read sets of both |

Stage 3-GPU must be two changes that can be told apart: first the GPU on the new IR with **the same packets, byte for byte**, then the new record.
Otherwise a wrong picture has two possible reasons.

## 4. #589: no JSON during play

### 4.1 What is JSON today

Counted in the 309 packages of 103 samples and three engines, release 613: 36.0 MB, of it 23.6 MB JSON (65.5 %). By member, for one
engine, of about 12 MB:

| Member | MB | Read by a game? |
| --- | --- | --- |
| `proceduralResources[].definition` | 2.23 | yes: PFX1 or LFGP, but as base64 |
| `cpuParticles[].renderGraph` | 1.48 | yes, as base64 |
| `proceduralResources[].recipe` | 1.35 | **no reader** in Core or an engine; the converter and tests read it. Out of the package (P2) |
| `programs[].delivery.canonicalJson` | 1.19 | only to check its hash; Unreal and the C ABI passed it on as text. Out of the package (P2) |
| `cpuParticles[].gpuRenderGraph` | 0.73 | yes: 0.50 of it base64, the rest names and outputs |
| the rest | about 0.9 | yes |

**Without the two** (P2, counted over the same 309 packages): 36.04 MB became 27.47 MB, 23.8 % less, and 15.05 MB of it is JSON. Everything else in the packages is equal byte for byte.

As calculated before: 2.5 MB can go without a new format, and base64 adds another 1.1 MB: **about 30 % of a package** (calculated).

Time: 9 ms of a first play of 25 to 32 ms were JSON (measured once, Unity editor, one effect, no Prewarm, on a busy machine). A built
game was not measured.

### 4.2 Who reads it

| Reader (what is left since B2, 2026-12-30) | What | When |
| --- | --- | --- |
| Unity `LiberaFxEngineAssetIdentity` | GUID of an asset | **in the editor only**: a finished game does not have this code |
| `LbLiveGame`, `LbPreviewMessages`, `LiberaEditorConnection` | live preview | **allowed**: talk with the editor |

The render target slots in the glue are binary already ([slot-list-binary.md](slot-list-binary.md)).

### 4.3 The binary form

The LFXP container stays. Its three kinds of JSON blobs become blocks, and a list that belongs to the project becomes a file of its own:

| Block | Replaces | Written by |
| --- | --- | --- |
| `LFDR`, one for each scope (**built**) | render configuration, with births, tags, quality and slots in it | converter |
| `LFGE`, one for each scope with GPU work (**built**) | GPU programs, fluid programs, the ids of the GPU containers | converter |
| `LFGI` (**built**) | shared values of the project | Core, called by the importer or export of an engine and by the command line |
| `LFSH` (**built**) | shader list of the project | converter (`shaders --project`) |

The rules are those of the slot list, for a block with more than one kind of record:

- Header of 32 bytes: magic, version, total bytes, count of tables, offset of the names, bytes of the names, two words of zero. Then the directory: for each table its kind,
  record size, count and offset. Then the tables, the names, the data.
- Records have a fixed size and hold numbers, 16-byte ids, offsets into the names, and *offset + bytes* into the data. No pointers.
- Data holds the present binary forms as they are: LFXB, LGPK, PFX1, LFGP, LFTP. No base64.
- Little endian everywhere, floats as IEEE bits, GUIDs in RFC 4122 order as in the whole package. Tables start at a multiple of 16 bytes, so that a packet can be
  handed to a GPU buffer without a copy.
- **One definition**, `Editor/Assets/Package/Blocks.json`, and a generator beside `Write-GpuLayout.py`. It writes the C# writer, the C++ records with a `static_assert`
  for each offset, the reader with its checks, and the byte swap. C# writes and C++ reads, so without it two lists would have to agree by hand.

**Checked at load, once:** magic, version, total size, each table inside the block, record size, each offset, choices in their range, sums without overflow, ids that must exist. After that, playing
code trusts the block. A refusal gives a reason and the place (*table 3, record 12, field material*), and leaves what was loaded before unchanged.

| Found | Answer |
| --- | --- |
| Magic in reverse order | "made for the other byte order", a reason of its own |
| Another version | "unsupported version, export again" |
| `{` where a magic belongs | "made by an older tool, export again" |
| Anything else | "damaged", with the place |

- **Versions:** until the RC every format stays at version 1 ([format-versions.md](format-versions.md)). So the number cannot tell an old package from a new one;
  the third row does. No reader for the JSON form stays behind.
- **Core fills the same structures as today** (`RenderDescription`, `ScopePayload`). The engines notice nothing. Unreal had a reader of its own
  for the render configuration; it asks Core now, as Unity and Godot do. Using the block in place, without these structures, is a second step and needs a measurement.
- **`canonicalJson` and `recipe` are not written** (built). The value `LIBERA_GPU_STRING_CANONICAL_JSON` has
  left the C ABI, and its number 3 stays free. While a scene is compiled, `recipe` still stands in it, because a renderer's copy of a material is made from it (`WithoutRecipes`).
- **`contentHash` is of what runs** (#572, decided and built 2026-12-31): SHA-256, written by `Converter/Gpu/GpuProgramHash.cs` and calculated again by Core at the load (`LbGpuPayloadProgram.cpp`). In it, in this
  order: a name with the version of the rule, the capacity, the bytes of a particle, the Spawn and then the Update kernel (id, packet, numbers and full names of its operators), the resources (id, kind) and
  the numbers of the Constraints. Each text, packet and list has its length in front, so two programs cannot give the same bytes. The operators' names are in it because a packet has only a number for an operator of a
  project's own shaders. Not in it: drawing (flow, renderers, topologies), because the hash is of the simulation; the paths of textures, because no kernel samples one; the spawn rate, a value of each
  instance; the program's id, a name; the hashes of the node packs, which Core compares by themselves; what connects the simulation with
  the rest of the effect: the names of World Fields, Point Sets and events, and the lists `eventSpawn`, `fieldSource`, `particleFields` and `pointSetPublishes`. So **it is no key to share programs by**: two
  systems with the same hash can publish to other Fields and Point Sets, and take their births from another event. It says only that the kernels are the ones that this version wrote. Another hash is refused with "an older version wrote this program, or the file is damaged: export the effect
  again". No pool of particles is chosen by the hash: Core compares the packets, the capacity and the layout themselves.
- **As built** (2026-12-30, `LFGE`): `Tools/Write-PackageBlocks.py` writes `LbPackageBlocks.generated.h` (records, offsets, what a check needs) and `PackageBlocks.generated.cs` (the
  same for the writer). One reader for all blocks, `LbPackageBlock.h/.cpp`, checks a block against that table; the byte swap (`blocks::swapped`) uses it too. The directory lists only tables with
  records, and a block has one valid form: a name twice, a gap or an unused byte is refused. A scope without GPU work has no block. The C# writer refuses a key that the definition does not know.
  The numbers of a sprite animation that several scopes share are entries of the package's library (kind 4).
  Counted over the 309 packages of the bundled samples: 27.47 MB became 25.19 MB (8.31 to 8.06 with deflate); the 51 with GPU work 4.41 MB to 2.14 MB (0.97 to 0.73).
- **As built** (2026-12-30, `LFDR`): the same definition file, generator, reader and writer, with 43 tables. The compiler keeps its JSON; the writer makes the block when a package is saved, and
  the tools get JSON again when they read one. In the block, an entry of `drawLevels` is a mask of tiers, the bands of each tier and `offAt`; a Vertex Animation is the key of its library entry, and
  the numbers of a sprite timeline lie in the block or are the library's kind 4, as in `LFGE` (kind 1, a timeline as text, is gone). Core checks the blocks of a package when it loads it, and the plan of
  an effect opens each once for the births, tags, stops and draws. `cpuParticleVersion` and `proceduralVersion` are gone: the block has one version.
  The same 309 packages: 25.25 MB became 21.30 MB (8.12 to 6.67 with deflate).
- **As built** (2026-12-30, `LFGI` and `LFSH`): the same definition, generator and reader. `LFGI` holds the globals of `project.lfxsettings`. Core writes it
  (`convertGlobalList`, `LbGlobalListConvert.cpp`), so its rules stand once: an entry that is wrong is named when the file is imported, not when the game starts. Unity keeps it in the imported asset, Unreal in
  `ULiberaProjectAsset`, both beside the block of the render target slots; Godot's export writes `<project file>.globals`; own engines use `libera_global_io_convert_list` or
  `LiberaFxConverter globals-list`. A game no longer gets the project file itself. `LFSH` holds the list of a project's own interpreter, with the shader text for Godot
  ([shared-contracts.md](shared-contracts.md) 8.7). Unity compares the hash of the shipped shader with `LiberaGpuParticle.hash.txt`, a file of the shader generator with nothing else in it.
- **For people** (not built): `LiberaFxConverter inspect <file>` prints a package as JSON, from the same definition. Tests that compare JSON today use it.
- **The guard** (built): `Tools/Test-JsonReaders.py` searches the files of Core and of the plugins that are in a finished game for a JSON reader (`LbJson.h`, `FJsonSerializer`,
  `JsonUtility`, Godot's `JSON`). `Tools/json-readers.json` holds the readers that stay, with their count: the talk with the editor, what runs in an engine's editor only, and Core's
  JSON reader for these two. A file that is not in it fails, and so does a count that is not right. It runs in the suite `docs-links` and on GitHub. A search for `"name":` in a text, made by hand, is not found.

## 5. One export, one conversion

### 5.1 What makes users act

| Change | A project must be converted | A package must be exported again |
| --- | --- | --- |
| File form (section 1) | yes, by itself at opening | no |
| Joining removed; operation `0x49` gone | no | yes |
| Custom0..2, new rows, named attributes in the record | only links by number, which are refused already | yes |
| Binary blocks | no | yes |
| The relaxed check of the instruction table (section 5.2), with multiply-add | no | yes, this once |
| **A new GPU instruction** after that | no | no. An older runtime refuses a package that uses it, and names it |
| Code node | no | no, if it uses existing instructions |
| New IR with the same packets | no | no |

### 5.2 The rule

**All rows that say "yes" reach users in one release.** Our own samples and fixtures are exported at each step on the way; that is cheap.

- So nothing of section 3.3 or 4.3 may be in a public release alone. The work lands on the branch of the batch, or on main while no release is made.
- **Multiply-add comes with it** (built, operation 89). Others may come later, because of the last rule here.
- The new file form may be released before or after. Better is the same release: people then see one report, once.
- **The check is now** *the runtime knows every instruction of this package* instead of *the hashes are equal* (**built 2026-12-30**, [shared-contracts.md](shared-contracts.md) 8.6). New operations are added at the end of the
  table, and a new instruction asks nobody to export again.

## 6. Stages

Sizes are guessed: S is about one work session of an agent, M two or three, L more. They say nothing about waiting for engine runs.

| Stage | What | Size | Needs | Proof |
| --- | --- | --- | --- | --- |
| P1 (built) | JSON guard with today's exceptions | S | – | the guard fails for a new reader |
| P2 (built) | `recipe` and `canonicalJson` out of the package | S | – | same pictures; packages 23.8 % smaller (counted) |
| P3 (built) | Ribbons read names; Custom0..2 leave the list (layout 3b, 3c) | M | – | ribbon samples in three engines |
| 1 | Library without UI: reader, IR, passes, writers. **Built 2026-12-30** (`Converter/Compiler`, one-vm-source.md section 3.0) | L | – | a test of its references; same packages, byte for byte |
| 2 | Graph ⇄ language. **Built 2026-12-30** (section 1.4) | L | 1 | all samples there and back: equal graph, equal package bytes |
| 3-GPU | GPU onto the IR, with the owner test (**built 2026-12-30**); then the new record (layout 4 **built 2026-12-30**; 5 open) | L | 1, P3 | first equal packets, then equal values and pictures in three engines, then timing |
| 3-CPU | CPU particles onto the IR; lifetime colour goes (**built 2026-12-30**, time not measured) | M | 1 | equal bits; time of the samples |
| 3-pixel | Pixel programs onto the IR; joining goes (**built 2026-12-30**, pictures in engines and time not checked) | M | 1 | pictures within one step of 8 bits; time of the largest |
| B1a (built) | Definition, generator and `LFGE` | L | P2 | equal structures from both forms, for all samples; cut at each length, swapped, wrong offsets |
| B1b (built) | `LFDR`; Unreal's own reader of the render configuration went first | L | B1a | the same |
| B2 (built) | `LFGI`, `LFSH` | M | B1b | table of the guard has only what stays |
| 4 | Signals, state and groups in the language (**built 2026-12-30**, with 2 and 5) | L | 2 | all samples can be written |
| 5 | The file form changes; a conversion step. **Built 2026-12-30** (section 1.5) | M | 4 | every sample and past asset converts and gives equal packages |
| 6 | Multiply-add with the relaxed table check (**built 2026-12-30**); code node (open, after the release) | M | all of 3 | parity test; standard modules measured before and after |
| Release | all of it at once | S | 5, 6, B2 | one report, one export |

**Side by side:** P1, P2, P3 and stage 1 can start at once. After stage 1, stage 2 and the three parts of 3 each have their own files, but those three share the passes, so the first of them (3-GPU) fixes the
form of the passes. B1 touches the writers of the package and Core's readers, and not the optimiser, so it can run beside all of stage 3. Only the record's metadata meets
3-GPU; B1 takes the definition as 3-GPU leaves it.

**Not side by side:** 3-GPU and P3 (the same shaders). 4 and 5. B1 and #574 where both change the readers in Unreal.

**When it is stopped halfway:** each row leaves a working state. After 3-GPU alone, the CPU and pixels keep their own forms, as today.

**Speed.** The rule of #225 stays: no measured case may get slower. The removal of the joining may cost time in pixels, which is accepted by decision, but it is timed, and
multiply-add in the standard modules (6) should win back a part. How much is not known.

## 7. Open choices

**Decided (user, 2026-12-30): 1 to 3 as recommended.** The others go as recommended unless the work shows a reason against it. **U** marks what users would notice.

| # | | Question | Options | Recommendation |
| --- | --- | --- | --- | --- |
| 1 | **U** | How does a node keep its identity when a line is renamed? | (a) table `ids` for ids that are not derived; (b) an id at each line; (c) the name alone | (a). Text stays clean, games keep their values. (b) is noise in each line; (c) breaks values that games set |
| 2 | | Does reading a lane directly agree with the owner rule? | (a) yes, as the place of an operand; (b) no, `Component` is an instruction again | (a). (b) costs up to 39 % of the GPU instructions (counted before the pass) |
| 3 | **U** | Release the package change and the file form together? | (a) one release; (b) package first | (a). (b) is ready earlier, but asks twice |
| 4 | | Drop `canonicalJson` and its C ABI value? | (a) drop; (b) keep in a debug export | (a). `inspect` shows the program |
| 5 | | Check of the instruction table | (a) all instructions known; (b) equal hash as today | (a). With (b) each new instruction means exporting again |
| 6 | | Structures or in place, in Core | (a) fill today's structures; (b) read in place | (a) first; (b) only after a measurement |
| 7 | | Limit of a particle's record | (a) 512 bytes; (b) 256 | (a). A test program needs 412 bytes today |
| 8 | **U** | A second Signal pin of a node | (a) an argument, `stop: name`; (b) a line for each pin | (a): one node, one line |
| 9 | **U** | The same calculation written twice | (a) stays two nodes; (b) becomes one | (a). Calculating it once is the optimiser's work |
| 10 | **U** | A constant | (a) as a node or directly as an argument; (b) only one of them | (a). Written directly, it is the value in the field of the card |
| 11 | | Values that nobody reads (stage 6 of the layout) | (a) only if a measurement shows a gain; (b) always | (a) |

## 8. Risks

- **Six materials stand at 8 of 8 registers** without the joining. A small change of the order can push one over. The register pass must be tested with those six first.
- **Ids.** Anything that derives an id, an order or a random number from a node's id changes a picture when the id changes. Stage 1 lists these places.
- **GPU kernels in today's files keep places for source text that is not saved.** The names of their values are lost, so the conversion gives them new names.
- **The spawn rate is stored twice** in today's files. The conversion must say which one counts, and report files where they differ.
- **The generator is new code for refusing bad input.** It needs the tests of the slot list: fixed bytes, swapped bytes, a cut at every length.
