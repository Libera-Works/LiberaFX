# Opening files of earlier versions: the chain of steps (#564)

Status: decided 2026-12-26. Built: the frame, opening in the editor, and `upgrade` (items 1 to 3 of the order of work); no step yet. The interface is agreed with the author of the first step (#562).
What a file holds and which numbers it has: [format-versions.md](format-versions.md).

## In one paragraph

A step turns a file of version N into one of version N+1. Each step is its own small library that works on the raw JSON and knows
nothing of the editor. The frame reads the version of a file, runs the steps that are missing, one after the other, and hands the
result to the normal reader, which knows only today's form. The file on disk changes when somebody saves it, or when somebody asks
the command line to convert a folder.

## Parts

| Part | Where | What it does |
| --- | --- | --- |
| Contracts | `Conversion/LiberaFx.Conversion.Contracts` | what a step is built against |
| Frame | `Conversion/LiberaFx.Conversion` | has the list of the steps (`ConversionSteps`), finds the steps to run, walks through the file, collects the report |
| Step | `Conversion/Steps/<Name>/`, one project and one DLL each, `LiberaFx.Conversion.<Name>` | converts one node at a time, in its graph |
| Callers | `ProjectDocumentReader`, `GroupAssetLibrary`, the Point Set library, paste, the command line, MCP | give bytes, get bytes and a report |

The frame and the steps reference neither the editor nor the converter, and no step references another one. A test checks the
references of the built DLLs. What a step needs to know about nodes, it carries as a frozen table in its own folder.

## What a step sees

```csharp
public interface IConversionStep
{
    string Id { get; }                 // "gpu-kernels-to-nodes"
    string Title { get; }              // one line for the report
    bool IsOldForm(JsonObject node);   // the nodes that this step converts
    void Convert(GraphLevel level, JsonObject node);
}
```

`GraphLevel` is one graph at any depth:

- `Nodes` and `Connections` as `JsonArray`, free to change; `Owner` is the node that holds this graph, or null at the top.
- A step gets its nodes one by one, so that one that fails does not take the others with it. When a sealed card is tried again (see
  below), the nodes around it are already in a newer form.
- `NewId(oldId, role)` makes the id of a new node. The same input always gives the same id, so the states of the Undo history and
  the copies of a linked module still agree with each other.
- `Report(node, kind, text)` with the kinds *changed* and *please check*. The frame adds the path of names, and writes a line with the
  title of the step when the step says nothing.
- `throw new CouldNotConvertException(reason)` when a node cannot be converted. Any other exception does the same.

For a GPU particle the step reaches the node, the program in its `gpuState` and its child graph, and may replace all three.

## What the frame promises

1. **Every graph is visited once, inner levels first:** the project, nested graphs, the states of the Undo history that
   somebody goes back to (see below), the graph of a `.lfxgroup`, the copy of a Point Set library that a card holds as a text, and the clipboard.
2. **Graphs that a step creates are not visited again** in the same step. The next step sees them.
3. **"Could not convert" seals the whole node** as it was before the step, with its inner graphs. The rest of the file goes on.
4. **Order is kept** (nodes, connections, kernels), and fields that nobody knows are kept.
5. **Ids of nodes and of pins that can be seen from outside stay.** The frame compares them before and after, and
   treats a node as not converted if one is gone without a report line. With a line, a step may join two nodes; the one that is gone
   is not converted again, also when it was an old node or a sealed card itself.
6. A node that cannot be converted is a sealed card in an Undo state, too. Only a state that cannot be read at all is left out, and
   the report says how many. The project opens in any case.

## A node that could not be converted: the sealed card

The file gets the new version number when it is saved, but this node still has its old form. The normal reader could not read it, and
no step would look at it again. So the frame puts a sealed card in its place:

```json
{ "Id": "<as before>", "Name": "<as before>", "X": 0, "Y": 0, "Kind": "Unconverted:<id of the node>",
  "Parameters": [{ "Id": "sealed", "Type": "Json", "Value":
    { "version": 1, "step": "gpu-kernels-to-nodes", "reason": "…", "node": { "the raw JSON, untouched": "" } } }] }
```

- **It is an "unknown node" (#117)** for the reader, the card of a node whose definition is missing. That one already keeps its
  parameters as they are, gets its pins from the wires, can be moved, copied, deleted, replaced and undone at every depth, and stops
  the export. The kind contains the id, because unknown nodes of one kind share their pins.
- **New is only what it says:** "could not be converted", the reason and the version it stems from, instead of "definition is missing",
  on the card, in the export error (with the node's name) and in MCP. It is not listed as a missing node pack.
- **It cannot run and stops the export.** Leaving it out is the author's choice: delete or replace the card. There is no option that
  exports without it.
- **Each opening tries it again.** The frame puts the raw node back, with the name, position and id that the card has now, and runs the
  steps from the version of the card up to today, on this node only. If the id is another one because the card was copied, the
  ids inside are made new with `NewId`. If it works, the report says so, and the project is marked as changed. If not, the card stays
  exactly as it was, and the project is not marked as changed.
- **Steps leave sealed cards alone.** A step never gets one to convert, and a step that moves nodes moves the card as a whole.
- **A step can be repaired after its release.** Its old pairs of test files stay, new ones are added.

## Which steps run

**After the release** the version number decides. `FormatVersion` 1 in a tool of version 3 runs 1→2 and 2→3. A number above the
tool's own is refused with "made with a newer version of LIBERA FX", and nothing is touched.

**Until the RC the number stays 1**, so a number cannot say whether a file has the old form. Therefore:

- A step of this time has a name and no number, and is in a list of *practice steps* in the frame.
- It recognises the old form by the content of a node (`IsOldForm`). For #562 that is a GPU particle whose program has Spawn or
  Update kernels; fluids, which use the same state type, are excluded. A second run must find nothing, and the frame's test checks
  that for every practice step.
- It runs in the same places as a numbered step, also when the editor opens a file. That practises the whole way before the release.
  The price is a second parse of each file. Measured on the largest sample (ElementHits, 1.0 MB, 1612 nodes), parsing and looking at
  every node take 32 ms the first time and about 12 ms after that; a GPU sample of 26 KB takes 0.3 ms. When nothing is old, the reader
  gets the bytes of the file, and nothing is written again.
- On the day of the RC our own files are converted for the last time with `upgrade`, their Undo histories too, the past assets are converted once and frozen again as version 1,
  and the practice steps are deleted. A test then makes sure that no file of ours has a sealed card. From then on only the number decides.

## The change to text (#395, built 2026-12-30)

Projects and modules became JSON around the code of the effect ([effect-ir.md](effect-ir.md) 1.1). This is not a step of the chain, as it changes no node: `EarlierForm` runs the chain on the old bytes, reads them,
takes out values that nothing reads any more, and reports the file as converted. So it opens, asks to be saved and keeps its original like every other old file.

- **The steps still work on raw JSON of nodes.** For a file that is text, `EarlierForm.Steps` gives them the graph in that form after it was read, and only when the chain has steps. A step for a text file therefore needs its
  old nodes to be readable as unknown nodes. Whether steps should see the text itself is decided before the RC, with the frozen list of nodes (accepted 2026-12-30).
- **What the text does not hold is reported.** Values of the list `Gone` are named with node and value as *changed*. A member of the JSON that this version does not know is named as *please check*. The original has both.
- **The window with the report opens only when there is more to say** than that the file is text now.
- **Undo states and the clipboard stay JSON graphs.** A state is packed as the difference to the one before and has to be opened quickly, a pasted node has no line yet, and the steps work on that form anyway.
- **Point Set and Sprite Animation libraries stay JSON.** They hold no graph.

## Opening and saving

- The frame works in memory. The project is marked as changed, and a window lists the report: first *could not convert*, then
  *please check*, then a count of the rest.
- Saving writes the new form. The first time, the original is kept beside it as `<name>.v<N>.lfxproj~`; an existing one is never
  written over.
  - *Why `~` and not `.bak`:* Unity would import a `.bak` file and put a `.meta` file beside it; it skips names that end with `~`.
    Unreal and Godot import only the extensions that they know, and this is none. Checked 2026-12-26: Unity 6.3 makes a `.meta` file for a `.lfxproj` and none for a `.lfxproj~`; Godot 4.8 makes nothing; the folder watcher of Unreal takes only the extensions of its factories, and there is none for this one (read in its source, not run).
  - No tool of ours takes it for a project: `upgrade`, `batch`, the catalogs and the file windows look for the extension `.lfxproj`
    exactly. A test for `upgrade` and `batch` covers it.
  - It does not belong in version control, which has the original anyway. The manual suggests the lines `*.lfxproj~` and `*.lfxgroup~`
    for the ignore file.
- A linked `.lfxgroup` is converted in memory, too. The file in the shared folder changes only when somebody saves the module or
  converts the folder, because a teammate with an older tool can no longer read it afterwards.
- A game never sees any of this: packages are exported again, as today.

## The Undo history

The current state is the project's own graph and is converted with it. The other states wait: **a state is converted when the author goes
back to it.**

- **Each packed block says the version of its graphs** (nothing for version 1). A block from an earlier version stays packed, and saving
  writes it as it is, with its version. So one file may hold blocks of several versions; new states always have today's.
- Undo unpacks the raw JSON up to the wanted state, converts it, and gives it to the reader. A state that fails holds a sealed card,
  and a damaged one is left out, as for a file.
- The list of the History panel needs no graph: names, times and branches stand beside the blocks.
- *Save as* into another folder changes the paths of Effect nodes in all states. Only when there are such paths, old blocks are
  converted at that moment, with a progress display when it takes long.
- **Price:** opening and saving cost nothing for any length. Going back costs one graph: about 20 ms for the largest sample (1612 nodes).
- *Not chosen: converting everything at opening.* 1000 states of that sample, each with an old node, took 30 to 50 s on a busy machine;
  nearly all of it is for states that nobody looks at. *Not chosen: converting equal nodes once.* A step may read and change the nodes
  around the one that it converts, so equal nodes with equal wires are not enough, and comparing the states costs as much as converting.
- **The price of waiting:** the steps have to read old states for as long as such files exist, which is so for the files anyway.
- **At the RC the practice steps go, and no history is dropped in silence.** Before that, everybody with projects of a preview version
  runs `upgrade` once. It converts all old blocks for good and reports how many. This belongs on the list for the RC.
- **A file that comes later with such a block** opens and keeps its current state. One line says that its Undo history is from a preview
  version and cannot be used. The block stays in the original, `<name>.v<N>.lfxproj~`.
- Tests for item 2: a jump over many entries, a branch and a pinned entry in the History panel, each into an old block.

## Command line and MCP

```
LiberaFxConverter upgrade <file or folder> [--check] [--report <file.json>]
```

Projects and groups below the folder are converted and saved in place, each through a temporary file and with the kept original,
and each result is opened once in memory before it is written.
All old blocks of the Undo history are converted too, and the report says how many.
`--check` writes nothing and ends with 1 when something is old. A file with sealed cards is written as well, because nothing is lost;
the report names each card, and the program ends with 1. MCP gets the same call.
`convert` and `batch` run the chain in memory and never change their input.

## Tests

- Each step has pairs of small files, input and output, in its own folder. The frame's test runs all pairs of all steps. After a
  release these pairs do not change any more.
- The frame has a small step of its own that only the tests use. It shows each promise above, one by one.
- Sealed cards: a step that fails, then save, open again (the card and its raw JSON are the same bytes), rename, move and copy the card,
  save, and open with the repaired step: the node, its wires and its inner graphs are converted, the copy has ids of its own.
- `Tests/PastAssets` runs through the chain and is then compared as today, so a step that changes how an effect plays is found.
  Pictures of GPU particles are not compared there ([past-assets.md](past-assets.md)); #562 brings its own comparison.

## Order of work

1. The frame with its test step, the walk, the report, and the runner for pairs. #562 can build on this commit.
2. Opening: the editor, groups, the kept original, the window with the report.
3. `upgrade` in the command line, MCP.
4. #562's step, and our samples converted with it.
5. Old forms that the reader still handles by itself move into a practice step, so that the reader knows only one form:
   `PastFluidForms` and `ParticleEmission.Migrate` are two that are known; a search for more is part of this item. Before the RC.

The frozen list of nodes for each version, and steps that are made from it automatically, are parts 1 and 2 of #564 and come after this.
Custom nodes of a project (extensions) get steps in the same form after the RC, with the version number of the extension.

## Known risks

- **Local steps only.** A step sees one level. A change that needs several levels at once, such as a new pin on a group and on all
  of its uses, does not fit. #562 does not need that; the first step that does would get a second method for the whole file.
