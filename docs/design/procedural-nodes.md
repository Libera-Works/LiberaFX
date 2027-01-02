# Procedural nodes: one graph for textures, materials and, later, geometry (#114, #192)

Status: plan, 2026-12-20. Stages 1 and 2 are built. Section 8 has the questions for the user and the answers; only P5 and
P7 have no recorded answer. Stages 3 and 4 and the limits are designed anew in
[Procedural textures 2](procedural-textures-2.md).
Builds on [procedural resources](../procedural-resources.md), [node availability](node-availability.md),
[shared contracts](shared-contracts.md) (one operation table, node packs) and
[Point Sets & Attributes](point-sets-attributes.md).

## In short

- A Procedural Texture or Material stops storing a private list. It **owns an ordinary graph**, as renderers,
  Custom Topology and Point Attributes already do.
- **Stack** and **Nodes** are two displays of that one graph. There is nothing to convert and nothing to keep equal.
- Maths operations are **the ordinary maths nodes**, run by the **one shared operation table**. The private table
  of 51 pixel operations goes away.
- A project adds its own operation through a Graph Group or a node pack. There is no separate way for textures.
- #192 uses the same owner graph, the same two displays and the same maths. It adds one wire type, Geometry, and
  one evaluator in Core that works on whole meshes.

## 1. What exists today

Read in the source at `3d57a5dd9`. Section 9 lists what was not checked.

### Storage

| Fact | Where |
| --- | --- |
| The whole stack is one JSON **string** in the hidden node parameter `proceduralState` (64 KiB at most) | `Editor/Models/Graph/ProceduralResourceSchema.cs` (`ProceduralRecipe`) |
| A pixel operation has a kind number, two inputs given as **earlier row numbers**, and 12 values. Compose hides its third and fourth input inside the values | same (`ProceduralPixelOperation`) |
| So the data is already a graph, but only of two-input rows in a fixed order. Moving a row renumbers the others | same |
| Every value exists twice (recipe and `stage_<id>_<block>` parameters), and every value always has an outside pin `stage_<id>_p<i>` | same |
| 24 shapes, 13 modifiers, 51 pixel kinds (0 to 50), numbered by hand in C#, C, C++ and the shader | same, `Renderer.h`, `PixelInterpreter.lsl` |
| Limits: 32 operations, 16 modifiers, 4 textures, 1024 x 1024 | same |

Bundled files use this a little, not a lot. Samples and modules hold 253 procedural nodes in 69 files, but only 73 of
them, in 30 files, were ever changed (42 textures and materials, 31 models). Frozen past assets hold 228 nodes, 57
changed, in 25 files (35 and 22). The others have no saved recipe and use the built-in default. The project file also
keeps its edit history, so each node is stored a second time there. The longest program has 6 operations. About a third of all operations are plain maths (Multiply,
Saturate, Invert, Channel).

### Evaluation

| Path | How | Where |
| --- | --- | --- |
| Compile | Maps RGBA outputs, removes unused rows, writes the "PFX1" binary (4096 bytes at most) | `Converter/Cpu/ProceduralPixelCompilation.cs`, `ProceduralDefinitionWriter.cs` |
| GPU, texture | Compute shader, loop over the rows, every value is a float4 | `Core/Shared/Shaders/Procedural/Procedural.lsl`, `PixelInterpreter.lsl` |
| GPU, material | The same loop runs **in every pixel** that is drawn, in all three engines | generated from the same source |
| CPU, pixel | A **second, hand-written copy** of the shader. Used by editor previews, and in games by Point Texture | `Core/Source/Procedural/LbProceduralPixel.cpp`, `LbPointRule.cpp` |
| CPU, model | Plan, stages, welds and normals in Core. Keeps the part that does not change. Same vertices in every engine | `Core/Source/Procedural/`, `Renderer.h` |

Two facts limit growth:

- Unreal and Godot pack the kind into 6 bits, so there is room for 64 kinds and 51 are used. The maths list of #114
  does not fit.
- Add, Multiply, Lerp and others exist here **and** in the shared operation table, with different edge rules (for
  example, how Power treats negative input). That is the duplicated system to remove, not to extend.

### Cache

- Textures and models that depend on nothing live are shared by their content
  (`Core/include/liberafx/engine/Procedural/LbProceduralCache.h`). Names and ids are not part of the key.
- Materials share a program in Unity. In Unreal and Godot that is a later stage of
  [shared materials](shared-materials.md).

### Editing and tests

- `Editor/Views/Procedural/ProceduralWorkspaceView.cs` is a private screen: cards, add menu, drag to reorder, one preview per
  stage. Undo works. There is **no** copy and paste of stages, no search, and no MCP tool except writing the whole
  string.
- Tests: `Tests/ProceduralResourceTests.cs`, `Tests/ProceduralTexturePreviewTests.cs`,
  `Core/tests/Procedural/ProceduralResourceTests.cpp`, and smoke tests in the three engines (feature `procedural-resources`).

### What can be reused as it is

| Part | State |
| --- | --- |
| Owner node with an ordinary `ChildGraph` | Used by renderers, Custom Topology, Point Attributes |
| Node canvas (`Editor/Views/Graph/GraphEditorView*`) | Undo, copy and paste, search, comments, reroutes, groups, missing nodes are kept |
| "Which node is usable where" (`places` in node JSON) | Menus, search, red frames, compile errors, MCP and docs all follow it |
| Cards drawn from an ordinary graph (`Editor/Views/Graph/LayerFlowView.cs`) | Used by Field, Topology and Attribute. Good pattern; the procedural cards need their previews |
| MCP graph tools | Work on child graphs |
| Maths nodes | Most exist (Add to Normalize, vector forms, Break, Compose). Remap did not (built with #464), and Step, Cross and Dot need checks against the table |
| GPU instruction body (`GpuInterpreterCore.lsl`) | Takes values that are already loaded, so another loop can call it |

## 2. Proposal for #114

### 2.1 One data model

The Procedural node owns a graph. The recipe string, row numbers and double values are removed.

| Today | New |
| --- | --- |
| Row | Node |
| Row number as input | Wire |
| Output row + RGBA mapping | One **Result** node with Color, or R, G, B, A |
| Resolution, blend, emission, double-sided, receive fog | Ordinary parameters of the owner node |
| `stage_..._p<i>` pins | Only the inputs the user exposes (P1) |
| Positions | Node positions. Display only: they never change the output |

Why not keep the list and add a converter to nodes? Two formats need two sets of undo, copy, checks and tests, and
every new operation has to be taught to both. The other owners have shown that an ordinary graph works.

**Stack display.** Cards in the order of the wires, then unused nodes at the end, marked "unused". Adding a card
after another one puts it on that wire. Dragging a card rewires it. If a node feeds two places, the card shows both
names, as today.

**Calculation chip.** A node definition says if it is a **card** (Ring, Noise, Warp UV, Color Ramp...) or a **calculation**
(Add, Sin, Split...). This is data in the node JSON, so a pack can choose too. Connected calculations between two
cards are drawn as one chip, "Calculation (N nodes)", with a small picture of the result: grey for one value, red and
green for two. Clicking it opens Nodes with those nodes highlighted. A calculation that feeds more than one place
gets a "shared" mark.

**Switch.** "Stack / Nodes" is saved on the owner as an editor setting. It is not part of the compiled data or the
cache key. The code is written for "an owner with a card graph", not for textures, so #192 gets it without new code.

### 2.2 Operations and types

- **All pixel operations become rows of the one operation table** ([shared contracts](shared-contracts.md), #318).
  Image operations (Ring, Cellular, Texture Sample, Depth Fade...) get names such as `libera.nodes.image/Ring`. Maths uses
  the rows that exist: `libera.nodes.gpu/Add`.
- **Maths list:** Constant, Add, Subtract, Multiply, Divide, Lerp, Clamp, Saturate, Remap, Power, Abs, Min, Max, Step,
  Smoothstep, Fract, Sin, Cos, Dot, Cross, Length, Normalize, Swizzle, Append, Split. They are the existing nodes, made
  usable in the new place. Where a name of #114 is an existing node (Append is Compose, Split is Break, Swizzle is Mask),
  the node keeps its name and the search finds both words. Missing ones (Remap as a node) are added for **every** graph.
  **Built so far in the graph of a picture:** Constant, Add, Subtract, Multiply, Lerp, Saturate, Power, Min, Max, Smoothstep, Invert,
  Channel, Compose for 2, 3 and 4 values, Divide, Clamp, Remap, Abs, Step, Fraction, Sin, Cos, Dot, Cross, Length, Normalize,
  Mask and Break, and Graph Groups (2027-01-01, #542: `PictureGroups` puts their nodes in their place before anything else reads the picture). Remap is a node of every graph (#464): `RemapLowering` makes Subtract, Divide, Multiply and Add of it before anything compiles, so there is no instruction for it. The node file of the later ones names the
  node that it is in the other graphs (`"sharedNode"`): the name, the pins' names, the values and their defaults come from there.
  They are made of the operations that a pixel program had, none was added: a Length of 4 channels is 5 steps, a Dot of 4
  is 5, a Cross 7 and a Normalize 6 or 7. A step has no limit inside, so Length needs no scaling for large vectors.
- **Types:** Float, Vector 2, 3, 4 and Color, with the rules that other graphs use. Built 2027-01-01 (#464, `PictureTypes`):
  the node files name the type of each pin, and the output of a maths node has the widest type of its inputs. A value still has four channels while
  the picture is computed, so a type changes no pixel. All pictures of the samples and groups were looked at before a wire was refused: 69 wires join one number to a UV and 37 a
  colour or four numbers to a UV, on purpose. So only a direction (Normal) refuses, and only one number or two. The picture on a card does not use the types yet. Any value joined to Result is shown as
  it is today: one number fills RGB.
- **Edge rules** (divide by zero, negative power) become those of the shared table. A few old pixels may change. The
  stage that does this lists them.
- **Places:** one new place for textures and materials. Operations that need a drawn pixel (Depth Fade, Camera Fade,
  Particle Color, Sprite Flipbook) are marked material-only, with the same error and menu rules as today's places.

### 2.3 The evaluator

| | Choice | Good | Bad |
| --- | --- | --- | --- |
| A | Add maths kinds to today's pixel loop | Small | A second operation table for ever; kinds do not fit; pack operations never work here |
| **B** | **Pixel programs use the instruction form of GPU particle programs. The pixel loop has its own registers and calls the shared operation body** | One table, one compiler back end, pack operations work | Must be proved fast enough in materials |
| C | Generate shader code for each material | Fastest pixel | Shader building per effect, no change at run time, against the fixed rule that graphs never carry shader text |

**B is proposed**, after a trial (stage 3). C can be added later behind the same data, when packs can bring shader code
(#326), because the graph does not know which one runs it.

What the trial must answer:

1. Time per pixel against today, for the 6-operation sample and for 32 operations.
2. Shader build time. Calling a big operation body in a loop has cost minutes before (#195).
3. How Unreal and Godot materials carry the program. Their program data is a **float** texture today, and whole-number
   bits do not survive in every float format. Either an integer texture or 16-bit halves.
4. Normal Map. Today it runs the program again around each pixel inside the loop. Proposal: the compiler repeats the
   height part with shifted UV, so the loop needs no special case.

If B is too slow in materials: keep only the operations that a pixel can use in that shader's body, still generated from
the one table. The data model does not change.

**CPU side.** Previews and Point Texture must give the same answer. Proposal: build the C++ version **from the shader
source**, as the reference for GPU particles already is (`Core/Source/Gpu/GpuReference.cmake`), and commit the generated
file, because exported engine plugins carry no shader source. The 410-line hand copy is deleted.

### 2.4 How a project adds its own operation

| Need | Way | When |
| --- | --- | --- |
| Reuse a combination | Graph Group asset, usable in the new place | Stage 2 |
| A named operation in the menu, made from others | Node pack with `graph` (#323) | When #323 lands; nothing extra here |
| New shader maths | Node pack with `lsl` (#326, #327), with a CPU form (#328) | When they land |
| New geometry operation in C++ | One new C interface, section 3.5 | #192 |

A pack says where its operations are usable with the same `places`. No step is special to textures.

### 2.5 Editing and MCP

- Undo, copy and paste (also between two Procedural nodes), search, comments and missing nodes come from the ordinary
  graph. Loops are refused, as elsewhere.
- MCP: the existing graph tools edit the graph. One tool is new: the **preview picture of a node's result**, so an agent
  can see what it made. The whole-string edit goes away.
- Node view shows Texture 0 to 3 and exposed inputs as input nodes.

## 3. What #192 needs

### 3.1 The picture

```
Grid ─ Bend ─┐
             ├─ Merge ─ Noise ─ Geometry Result ─→ Model pin of a renderer
Sweep ───────┘                                  ├→ Point Set ─→ Topology, Constraint, particles
   ↑ curve                                      └→ same mesh in all engines
```

### 3.2 Geometry between nodes

Core already has a structure for points, triangles and named columns: the Point Set geometry
(`Core/include/liberafx/engine/PointSets/LbPointSet.h`). **A Geometry wire carries that structure**, so a result becomes a Point Set
without a copy or a second model of a mesh.

| Part | Content |
| --- | --- |
| Points | Position, Normal, Tangent, UV0, UV1, Color, and named columns |
| Primitives | Triangles. Curves are lists of points in order, as in [curve Point Sets](spline-point-sets.md) |
| Groups | A named 0/1 column on points or primitives. Modifiers take an optional group name |
| Two change numbers | One for **shape of the mesh** (which points join), one for **values**. A bend changes only values |

Columns are shared until a node writes to them, so Bend copies positions and normals but not UVs. Corners with their
own UV stay split points, as now. Units are metres in the effect's own space.

### 3.3 Evaluator

| | Choice | Result |
| --- | --- | --- |
| A | Run geometry nodes in the particle VM | Refused: the VM works on one point at a time and cannot make points |
| **B** | **A small plan in Core: one step per node, each step works on whole columns** | Today's shapes and modifiers become steps |
| C | Run on the GPU | Later, only for value steps. Point Sets and limits need the result on the CPU |

**Per-point maths** is a Point Compute node that owns a value graph. It is the same thing as Point Attributes
(`LFRG`, 32 points at a time) with more outputs: Position, Normal, UV, Width. So #114's maths nodes work there and
nothing new is compiled.

### 3.4 When it is built, and how results leave

| Inputs | Built |
| --- | --- |
| All fixed | At export. The package holds the mesh |
| Depend on engine values that are set once | Once at load |
| Change while playing | When an input changes. Only the changed node and those after it |

- **Order in a frame:** after Topology is updated, before drawing. A geometry that reads a Point Set made later in the
  order gets the previous step's value, as Constraint does. A geometry that reads itself through Point Sets is refused
  at compile time.
- **Engines:** the result leaves through `Instance::view` of the [geometry plan](geometry-plan.md), in one place for every
  engine (`LbProceduralAdapter.h`).
- **Point Sets:** the result is named in the Attribute graph as a Procedural Model is now. One gap to close: a
  Procedural Model with connected inputs is refused there today (`Converter/Cpu/PointSetTable.cs`).
- **Into geometry:** Copy to Points and Sweep read a Point Set by name, so particles, curves and engine meshes work at
  once.

### 3.5 Project geometry nodes

Groups and Point Compute cover most needs without code. For the rest: a C interface with "columns in, sizes out,
columns out", compiled into the game as custom nodes are now. The present custom node interface carries only single
values, so it cannot be used. It comes **after** the built-in nodes use the same inside interface for a while.

### 3.6 First nodes, in order

1. All 24 shapes and 13 modifiers of today, as nodes. Nothing lost; "branch and reuse" becomes possible.
2. **Merge**: several shapes in one draw.
3. **Copy to Points**: petals, debris rings, ice circles.
4. **Sweep** (width and twist along a curve): tornado, trails, tubes.
5. **Point Compute**: movement and colour by formula.
6. Revolve, Scatter on faces, Extrude, then normals, UV and vertex colour tools.

After 3, the petals sample of #192 can be built. After 4, the tornado. After 5, the shockwave ring and hit shield.

### 3.7 What #114 must decide now

| Decision | So that #192... |
| --- | --- |
| Owner graph, display switch and card flag are generic | gets both displays free |
| Exposed inputs are nodes in the graph (P1) | knows which input changes what |
| Operations are named `pack/op`, never by private number | can be extended by packs |
| Cache key = compiled content + live inputs, never positions or names | can keep one result per node |
| Preview is asked **per node** (texture now, mesh later) | shows a mesh on each card |
| No fixed 4096-byte program | is not blocked by size |

## 4. Cost

Known numbers are from earlier notes. **Nothing was measured for this plan.**

| Where | What we know | Where it could be slow |
| --- | --- | --- |
| Texture, fixed | Built once and shared | No concern |
| Texture, live | Once a frame, per texture | 1024 x 1024 with many noise steps |
| **Material** | The loop runs in every drawn pixel | **The main danger.** Large soft sprites on top of each other |
| Maths nodes | Each is one more loop step | 20 small nodes can cost more than one Noise |
| Geometry values | 54 to 56 ns a particle for a sprite graph in blocks ([speed note](cpu-particle-speed.md)) | 16,384 points is about 0.9 ms a frame at that rate |
| Geometry memory | 72 bytes a vertex; 65,536 vertices is 4.7 MB | Ten nodes that each keep 16,384 vertices: about 12 MB if nothing were shared |

How cost is kept down:

- **Compiler, always:** fixed parts are calculated at export, unused nodes are removed, equal nodes are merged, Multiply
  followed by Add becomes one step. Display nodes (reroute, comment) cost nothing.
- **Textures:** a rebuild only when an input changed, as now.
- **Geometry:** one kept result per node, but only where a fixed part meets a changing part; other steps work in place.
  No memory is taken while playing after the first build.

Limits. All go into `Editor/Assets/Limits/Limits.json` with a message at the node:

| Limit | Today | Proposal |
| --- | --- | --- |
| Nodes in a texture or material | 32 | 128 compiled steps for textures; materials by the trial (P5) |
| Values alive at once | 33 | 32, reused by the compiler |
| Fixed mesh | 65,536 vertices, 131,072 triangles | Same |
| Changing mesh | 16,384 vertices, 32,768 triangles | Same |
| Rebuilt vertices per frame, all effects | None | New. Over it, a mesh keeps its last shape for a frame, with a counter |

How to measure (quiet machine, through the local CI's `measure`, always ms per frame):

1. One full-screen material: no effect, today's loop, new loop; with 1, 6 and 32 steps; three engines.
2. Shader build time, cold, three engines.
3. Export time and preview time of a 256 x 256 texture.
4. Geometry: 1,000, 4,000 and 16,384 vertices; nothing changes, one late value changes, the first value changes.

## 5. Formats and existing projects

- Before the first official release, formats are rebuilt at version 1 with **no reader for the old form**.
- Changes: the node's saved data (recipe to graph), the pixel part of packages, and the Point Attributes part that holds
  a texture program. Model data changes later, with #192.
- A one-time script rewrote `.lfxproj`, `.lfxgroup` and `.lfxmodule` files. It kept
  names, values and wires to pins, and it also converted the graphs in the file's edit history. It was run on the bundled samples.
  (Deleted 2026-12-22: the user decided that nothing saved with a preview version is carried over.)
- As built in stage 1: node ids are unique in a document, so every copy gives image nodes new ids (a hash
  of the owner's id and the old one). A Particle Param also has a hidden `link` value, the id that renderer links name it
  by. It stays the same in a copy of the material, so a particle wired to the copy keeps its links. From stage 2 on,
  copying a Particle Param **inside one** graph gives the copy its own link. The recipe in a render configuration keeps the link
  too (`linkId`, only where it differs from the id), because the renderer links are put into the material there (#527).
- A build stops when a draw or a GPU program names a Procedural Material, Model or Texture that the package does not hold
  (`PackageReferences`, #527). The message names the node.
- **What a project must do:** make the old parts again, export again. Old packages do not load.
- The editor says "saved by an older preview" and what to make again, instead of a JSON error.
- Frozen past assets are never edited without the user's word: P4.

## 6. Stages

Each lands alone with its tests. Docs (English and Japanese) are part of each stage.

### #114

| Stage | Content | Tests | Meets work in flight |
| --- | --- | --- | --- |
| 1 | **Data.** Owner graph, new place, image nodes as node definitions, Result node, exposed inputs, script, samples. The compiler reads the graph and writes **the same bytes as today**. Today's card screen edits the graph | Byte-equal programs for every sample before and after; undo, copy; script run twice changes nothing | `Tools/test-features.json` (#315, #318); none of the GPU files |
| **2** | **Nodes display: the first thing the user sees.** The switch, node canvas, input nodes, Graph Groups, highlights, preview on each node | UI tests: switch, edit in one and see it in the other, undo, unused nodes, copy between owners | `GraphEditorView*` only |
| 3 | **Trial of the shared evaluator** in one engine, then the other two. Measured; nothing replaced. The result is written here | Same pixels as today, from a table of programs | After #225 and #318. Shader folder `GpuShared`, `operators.json` |
| 4 | **Switch.** Image operations in the one table, compiler back end, CPU version from the shader source. Delete the old kinds, the hand copy and the 6-bit form | Every operation: CPU against shader source, and captures in three engines | After #319. Table files, engine procedural shaders, material files (#300) |
| 5 | **Maths nodes** in textures and materials, chips in the stack, result pictures | One test per node; a chip test; one sample | Little |
| 6 | Pack operations in textures, the preview MCP tool, cost hints on nodes | Pack sample in three engines | After #323 |

If the user wants maths **before** #225 and #318 are in: not recommended. It would mean choice A of 2.3, which stage 4 then
deletes.

### #192

Starts after stage 2 and does not need stages 3 to 6. The two lines can run at the same time.

| Stage | Content | Tests | Meets |
| --- | --- | --- | --- |
| G1 | Model data becomes a graph: shapes and modifiers as nodes, both displays. One line only, same mesh as today. The recipe class is deleted | Equal vertices for all shapes and modifiers | Nothing in flight |
| G2 | Geometry plan: branches, **Merge**, groups, shared columns. First the library in Core, then the converter that writes plans and the callers that read them; the old procedural model functions go | Equal on every engine; no memory taken after the first frame; not slower than the old model | New Core files need the Unreal wrapper files |
| G3 | **Copy to Points** and Point Sets as input and output, connected inputs allowed. Built ([geometry plan](geometry-plan.md#copy-to-points)), except that a model with connected inputs is still no Point Set | Petals sample; loop refused | Point Set files. Check #193 |
| G4 | **Sweep** along a curve ([design](#sweep-g4)); all paths that stand still are done | Tornado and vine samples | Core's curve code (#105), read only |
| G5 | **Point Compute** | Shockwave sample; bits equal to Point Attributes | `LbPointRule.cpp` (also touched by stage 4) |
| G6 | Three times of building, frame limit, counters, measurements | Each case built when it should be; over-limit test | Limits file, engine statistics |
| G7 | **Revolve** ([design](#revolve-g7)): built. Scatter, Extrude, tools for normals, UV and colour; hit shield sample (made with #348 as HitShield, from Tiles instead of a cut model) | One test per node | None |
| G8 | C interface for project geometry nodes | One node compiled into a test game | Custom node files |

### Files shared with work in flight

| Work | Files | What we do |
| --- | --- | --- |
| #225 (particle layout) | `GpuShared`, `Converter/Gpu`, `GpuReference.cmake` | Stage 3 waits |
| #318, #319 (operation table) | `Converter/Gpu.Nodes/operators.json`, `Editor/Assets/Vm/Operations.json`, `GpuRenderGraph*.cs` | Stage 3 after #318, stage 4 after #319 |
| #309 (engine GPU particle files) | Engine GPU folders | Only stage 4, other files of the same plugins |
| #315 (scripts to Python) | `Tools/`, test lists | New scripts are Python; small conflicts in lists |
| #300 (material parameters) | Engine material files | Stage 4 waits until it lands |

#### Stage 2 as built

Each answer is in one place: P1 in `ProceduralResourceSchema.IsOuterPin`, P2 in the node JSON (`"calculation": true`), P3
in `CardGraph.OpensAsNodes`.

- **Expose as pin** is the same pin button in both displays, right of a value in the Inspector. Hiding a pin removes its
  wire in the same undo step. Exposed inputs have no input nodes of their own: the value's own row shows the pin.

- **Where a chip stands.** Connected calculations become one chip only if the same number of cards comes before them.
  Without this rule a chip could need a card that needs the chip. So a calculation before a card and one after it are two
  chips, also when a wire joins them. Used and unused calculations are never in one chip.
- **Unused steps stand below Result**, without an arrow.
- **Texture inputs need no new node.** Texture Sample with its slot is the input node.
- **The owner's settings** (resolution, blend) are in the Inspector while no node is selected; the plan had no place for them.
- **Layout.** A wire over several columns runs along the row of its source, and the nodes between leave that row free. It is
  used when a whole graph is laid out (a preset, the script); a single added node goes right of its source.
- **Pictures** use a white particle at half of a life of one second with the seed 0.5 (a common "seed - 0.5" is then no offset), white in an empty slot and no depth fade. A result without any alpha shows its values around grey.
- **Single values** (2026-12-23) are shown as an opaque grey; a click on the picture switches that one, and a setting of the user chooses the first look. All ports
  are FloatX4, so each output of a node file says when it is one number (`"singleValue"`). Pixels that happen to be equal do not count. A Constant or a
  Color Ramp with four equal channels counts as a number: that is how masks are made, and a click shows it as a transparent grey.
- **Undo** of a switch also shows the display it brings back.
- **Graph Groups** inside an image graph open only as Nodes: the stack writes the graph again from its rows and would lose the group.
- **Not in yet:** adding or dragging a card in the
  stack still works on rows and does not rewire as 2.1 says. Pictures on nodes are drawn at time 0. Chips have no colours
  by value type until stage 5.

#### The first geometry graph (G1 with Merge and Copy to Points)

This is what the user gets first. All three parts of the order below are built: the graph with Shape, the modifiers,
Merge and Copy to Points from a geometry (`ProceduralGeometryGraph`, `Editor/Assets/Nodes/Geometry*.json`), and points from a Point
Set (`Converter/Cpu/GeometryPointSetBinding.cs`). The Core part: [geometry plan](geometry-plan.md).

A Procedural Model opens like a texture or a material: as **Stack** or as **Nodes**, with the same switch, undo and "Expose
as pin" (P1). Its graph has these nodes. All wires between them are of a new type, **Geometry**.

| Node | Inputs | Values |
| --- | --- | --- |
| **Shape** | None | What the first card has today: one of 27 shapes, segments, size, caps, pivot |
| **13 modifiers** (Twist to Solidify) | Geometry | As today. Each is its own node. Noise also shows its Octaves: without it, its Roughness does nothing |
| **Merge** | Geometry 1 to 8; a new input appears when the last one is wired | None. The pivot is the first input's |
| **Copy to Points** | Geometry, Points | Along normals, Scale from and to, Rotation from and to, Seed. Points from: *Geometry* or *Point Set* (then a name, and the Points input goes away) |
| **Geometry Result** | Geometry | None |

**Geometry Part** and **Geometry Keep Part** (#192) are Group and Keep of Core. They have no group names, and the modifiers have
no setting for a group: a Part selects, and the nodes after it in the same line change only that part, up to the next Part or a
node that joins, copies or keeps. So a stack reads from top to bottom, and no name can be wrong. `GeometryPart.Selected` has the rule.

**In the stack,** a model of one line looks as it does today. Nodes that do not reach the result stay in the graph and are
shown in Nodes only. A Merge or a Copy to Points is a card that names the steps it
reads, as a card with two inputs does in a texture. Edits in the stack keep the branches:

- A modifier added below a card goes into the branch of that card.
- A Merge or a Copy to Points added there reads the card, and a new small Shape as its second input.
- Removing a Merge or a Copy to Points keeps the first input and removes what was only there for the others.
- A card can move to another branch. A Shape starts a branch and does not move.
- Two edits are refused, and the error names the other step: removing a Shape that a step needs, and moving a step to a place
  that is only there for it (such as the points of the Copy to Points that moves).

An input "that appears when the last one is wired" is the field `after` of an input port in the node's JSON: the id of the input
that must be wired first. The editor hides the port until then. The converter reads it like any other.

| Limit | Value |
| --- | --- |
| Steps that reach the result | 64 (today 16 modifiers) |
| Vertices and triangles | As today: 65,536 and 131,072, or 16,384 and 32,768 for a model that changes while playing. They hold for every step, so the error names the node |
| Values that can be pins | Those of the modifiers, as today. Not those of Shape, and not yet those of Copy to Points |
| Point Sets that can be read | By Copy to Points: those with a fixed number of points that stand still: a Procedural Model, an Engine Mesh that is not skinned, a spline. By Sweep: a spline. Up to 8 in one model |
| A model with wired pins as a Point Set | Still refused, as today |

| Error | Text |
| --- | --- |
| Nothing is wired to the result | Wire a geometry node to 'Geometry Result'. |
| An input is empty | 'Copy to Points' needs a geometry in its 'Points' input. |
| A circle | 'Bend' reads its own value: the geometry nodes are wired in a circle. |
| Too much memory | The 90 nodes of the model keep 33.9 MiB, most of it the points that change while playing; a model can keep 32 MiB. Use fewer segments or fewer nodes. |
| Too many vertices | 'Copy to Points' makes 81,920 vertices; a model that changes while playing can have 16,384. |
| No Point Set chosen | 'Copy to Points' needs a Point Set: choose one from the Attribute Graph. |
| Unknown Point Set | 'Copy to Points' reads the Point Set 'Ring', which this effect does not have. |
| Point Set that moves or changes | 'Copy to Points' cannot read the Point Set 'Sparks': its points are particles, and their number changes. The end says why: also for events, topology, a skeleton, a Constraint, points from the game or from another effect, and a model that changes while playing |
| A Point Set node on points without triangles | 'Point Set' cannot start from the Point Set 'Path': it is a spline and has no triangles. Use a Fill, a Sweep or a Revolve. For a Skeletal Mesh: a skeleton moves it. Draw the engine's model instead; an emitter can follow it |
| Point Sets whose models read each other | The Point Sets 'Petals' and 'Leaves' are in a circle: each needs the other one first. |
| A Point Set whose model reads itself | Point Set 'Petals': its Procedural Model reads 'Petals' itself. |

Two messages come while playing, in the log of the engine, once each:

| When | Text |
| --- | --- |
| The Point Set has no points yet | The Procedural Model 'Flowers' draws nothing until the Point Set 'Path' has points. |
| With its points the model is too large, or cannot be made | The Procedural Model 'Flowers' is not drawn: with 5000 points of the Point Set 'Path' it has too many vertices or triangles, or takes too much memory. |

**Sample: petals** (`DirectPetals`). A Leaf is laid down, bent and repeated around a middle by a radial Array. A small Sphere is
merged in: one flower. Copy to Points puts a flower on each point of a Sphere with few segments, standing along the normals.
Scale and turn vary a little. The bend is a pin that opens all flowers. The petals of one flower are an Array and not copies,
because a copy turns its +Y the shortest way to the normal: around a ring, some petals would lie flat and others stand on
edge. `procedural_resources` and its twins in Unreal and Unity draw the sample.

**How it is built.** One evaluator and one packet, as now:

- The graph becomes steps of the packet, one for each node. The converter makes them in one place; the preview uses the same.
- `LbProceduralAdapter.h` asks for a Point Set by its index in the scope, beside the values it asks for, and hands
  them to the plan. Core answers that itself (`SpawnableHost::pointSet`); an engine only passes the question on.
- The converter does not know how many points an engine mesh has. So the packet may say 0, which means "as many as the Point Set
  has"; the adapter puts the number in before it creates the plan. The limits are then checked when the points arrive, and the
  message names the model.
- A model with points from a Point Set is built at the first update that has them, and draws nothing until then, as with a missing
  Engine Mesh. One message names the Procedural Model and the Point Set. Points that arrive after Play make the model appear.
  While it waits, the adapter gives an empty mesh and no error; the waiting state is in the adapter. The C ABI got one new
  function, `libera_procedural_adapter_message`, so that Unity can log the text. No function of before changed.
- **The points are read once.** A Copy to Points does not follow points that move, and a Point Set that gets other points later
  does not change the model. Play starts again with the new ones.
- **What the points are.** The vertices of a mesh, where vertices at the same place are one point with the middle of their
  normals. The knots of a spline, with the normal of its frame there ([spline Point Sets](spline-point-sets.md)), so a copy
  stands at a right angle to the spline, on its upper side. With weights, only points with a weight
  above 0. They are taken in the space of the effect as they are.
- **Sharing.** A model that reads a Point Set belongs to its effect instance and is not shared (the simpler one of two ways).
  A model without one keeps today's way and cost: ready right after it is created, and shared by its definition.
- **Memory.** Waiting models of an effect share the part of its 64 MB that is left. The statistics and budgets of an engine count
  such a model as if its Point Set had one point.
- The local preview has no effect around it and so no Point Set: it says that in place of a picture.
- `enabledWhen` of a parameter in a node file is now also there for an input port: the Points input is there only while the points
  come from a geometry.
- The saved recipe of a Procedural Model goes away, as it did for textures and materials. The same script converts projects.

**Order of work:** (1) the graph replaces the recipe with the same geometry from every model, Shape and modifiers only; (2) Merge
and Copy to Points from a geometry, with the sample; (3) points from a Point Set. Each lands alone. All are built.

**Past assets:** 18 of them hold an edited Procedural Model, and step 1 changes them. 11 are among the 18 files of #114 and may be
converted (P8). 7 are not: CpuMeshSurface, CpuPointAttributes, CpuPointSetField, CpuPointSetFieldTopology, CpuPointSetTopology,
DirectRubberBand and FieldWebLines. The user allowed these 7 too (P8). No other past asset may change.

#### Sweep (G4)

The user decided P9 to P12 in section 8 on 2026-12-20, all as recommended. **Built:** every path with both
sections and both curves, and the spline that the game moves.

**What the user gets.** **Sweep** moves a cross-section along a path and makes one skin from it: a tornado, a tentacle, a tube, a
flat trail. It is one node, and one card in the stack. It starts a branch, as a Shape does, and every modifier, Merge and Copy to
Points works after it.

| Group | Values |
| --- | --- |
| **Path** | Path from (P9): *Line* (Length), *Circle* (Radius; closed), *Helix* (Radius from and to, Height, Turns) or *Spline (Point Set)* (the name of a spline in the Attribute graph). Segments: 1 to 256 |
| **Cross-section** | Section (P10): *Round* (Sides 3 to 128, so 3 is a triangle and 4 a square; Sweep of the circle in degrees, 360 is closed) or *Strip* (flat, Sides 1 to 128 across). Cap ends, for a closed Round on an open path |
| **Along the path** (P11) | Radius, with a curve from start to end. Twist in degrees, with a curve from start to end. Start and End: the part of the path that is drawn, 0 to 1 |
| **Texture** | U goes around the section, 0 to 1. V goes along the path: *Stretch* (0 to 1) or *Tile* (metres for one repeat) |

Rules that need no choice:

- **The rings stand at equal distances** along the part that is drawn. Their number is Segments + 1, whatever the path is. So the
  number of points is fixed, also when the path or its part changes.
- **Frames** are those of a spline Point Set ([spline Point Sets](spline-point-sets.md)): carried along without extra roll, with
  the roll and up direction of the knots on top. A circle has no jump where its ends meet. The scale of a knot multiplies the
  radius.
- **The line goes up** (+Y) from the origin, as a Cylinder with its pivot at the base. The helix turns around +Y. The circle lies on
  the ground. A spline stays where it is. The pivot is the origin of the path's coordinates: the base of a line, the middle of a
  circle or helix. So a Taper or Twist after a helix works around its axis.
- **A strip** faces +Z on a line and lies flat on a circle. Its width is twice the radius.
- **Normals** follow the skin, also where the radius grows. The editor does not mend a skin that goes through itself: that happens
  when the radius is larger than the bend of the path. The docs say it.
- **A twist on a closed path** must end on a whole step of the section (a square: 90 degrees), or the last ring does not meet the
  first. A Strip and a Round that is open need whole turns. This is a note with the nearest fitting numbers, not an error,
  because it can be wanted.
- **The ends of a circle are one ring** only if the whole path is drawn, Start and End have no wire, the radius curve has the same
  value at both ends, and the twist fits (a wired radius or twist: the twist curve has the same value at both ends). Otherwise there are two ends, and Cap ends closes them.
- **Tube shapes of today stay.** Coil, Torus and Cylinder have their own cards. They are not turned into a Sweep.

**What can change while playing.** Radius, Twist, Start and End can be pins ("Expose as pin"), so a beam can grow and a tornado can
tighten. The two curves are fixed at export. *Tile* with a wire on Start or End changes the V column too. With a wired pin the limits are those of a model that changes while playing.

**A path from a Point Set.** Only a spline can be a path: a Procedural Spline, or an Engine Spline from the game (P12). Until the game
gives the spline, the model draws nothing, and one message names the model and the Point Set. A Procedural Spline stands still, so the
model reads it once. An Engine Spline is followed (P12): the model is made again in each update in which the game gave another
curve, so it has the limits of a model that changes while playing. Without a curve it keeps the last one. Whether the ends meet is
fixed by the first curve, because the index list never changes. Particles are not a path: a Ribbon
draws those, with any number of points.

| Limit | Value |
| --- | --- |
| Segments, Sides | 256, 128 |
| Vertices | (Segments + 1) x (Sides + 1), and the caps. The limits of every step hold: 65,536, or 16,384 when the model changes while playing. A tornado with 64 segments and 32 sides has 2,145 |
| Sets of points and paths in one model | 8 together, as today for points |
| Knots of a path | Those of a spline Point Set. The model shares its data, so there is no limit of its own |

| Error | Text |
| --- | --- |
| Unknown Point Set | 'Sweep' reads the Point Set 'Path', which this effect does not have. |
| Not a spline | 'Sweep' cannot use the Point Set 'Disk' as its path: it is not a spline. |
| Nothing to draw | 'Sweep' has Start 0.8 and End 0.2: End must be larger. (A pin that does this while playing draws nothing.) |
| Too many vertices | As for every step; it names the node |

**What Core needs.**

- **One new step, `Sweep`,** without an input, with its own record: the path, the section, radius, twist, start, end, texture, and
  65 numbers of each curve, evenly over the whole path, with straight lines between them. (The plan said one number for each ring. But
  the rings move along the path when Start or End changes, so the numbers must belong to the path.) The converter reads the
  two curves, so Core gets numbers and no curve: 0.6 KB of the 12 KB packet for each Sweep.
- **One way to walk a path.** Line, circle and helix become knots of a curve set inside Core, and the code of the spline Point Sets
  (`LbPointSetCurve.cpp`) gives the frame at each ring, for them as for a spline. It uses the deterministic maths already, so every
  engine gets the same bits. Measured with 8 knots a turn: a circle of 2 m is at most 0.008 mm off its radius and
  0.012 mm off its place along it; a helix of 1 m is 0.004 mm and 0.18 mm off.
- **A path from outside** goes the way that part 3 makes for points: the adapter asks for the Point Set and hands it over. The plan
  keeps the curve set, whose copies share their data. Whether the curve is closed is known only then: the adapter puts it into the
  step, as it does with the number of points. Two plans of the same curve data have one identity. A spline that moves goes to
  `Instance::evaluate` at every update; the same curve data does nothing. Nothing of a curve that moves is in the identity of a plan.
- **The rest of the plan stays.** The index list, the welds and the UV columns never change while playing. *Tile* keeps that: V runs from 0 to 1 inside
  the plan, and each vertex knows the Sweep that it comes from. The number of repeats is multiplied in at the end, so a group by UV
  sees 0 to 1. The counts for the limits are those of a Cylinder.
- The sizes are in two places, as for the shapes: the layout in Core and `GeometryBudget.cs`. A test compares them for this step.

**Engines** change nothing for Line, Circle and Helix: they get a mesh, as now. For a path from a Point Set they hand over the
whole Point Set (part 3 handed over its places), and the adapter takes the places or the curve.

**Parameter type `curve`.** The two curves are values of the node: a list of keys with `time`, `value`, `in`, `out` and `interpolation`. The
stack, the Inspector and the GPU editor use one curve control (`Editor/Views/Controls/CurveKeysEditor.cs`).

**Sample: tornado** (`DirectTornado`). A line of 4 m, a radius curve that is narrow at the ground, a twist, then a Noise along the axis
that moves with time. End grows it out of the ground. A second, wider Sweep with the same Noise is around it. Both skins are Masked
(#343): they write depth, so there is no order of triangles to see, the inside shows through the mouth, and a noise cuts the rim and
leaves streaks of the wider layer. The twist turns the corners of the section: 48 segments with 24 sides show teeth of 0.8 pixels in an
outline 720 pixels high, 96 with 48 show 0.2, and more segments alone are not enough. A CPU Particle is the dust at the foot. The model tests of the three engines draw it. They also draw one model of five
Sweeps (`SweepShapes`, the last one along a closed spline) and compare every vertex of the mesh in the engine with that of Core.

**Sample: vine** (`DirectVine`). A Procedural Spline with the name Path. A Sweep along it, thick at the start and thin at the end, and a
Leaf on each knot: two nodes of one model read the same Point Set. End grows it.

**Test graph: tube on a spline of the game** (`Tests/SplineBeamFixture.cs`). An Engine Spline with the slot Path, and a Sweep along it with
*Tile*. The tests of the three engines give it a spline, move its knots while it plays, and compare every vertex with that of Core. It was the
sample `DirectSplineBeam` until #368. The sample `CpuSplineBeam` is a ribbon that faces the camera now: a tube cannot be brightest in its middle from every
view, because a material does not know the view angle.

**Tests.** Core: a line with a constant radius has the points of a Cylinder; a circle has those of a Torus within a given distance;
no jump at a closed end; part of a path; a scale and a roll from the knots; damaged packets; no memory taken after the first
evaluate. Converter: every field, the ring numbers of both curves. Editor: the card, the node, undo, every error.

**Order of work:** (1) Sweep with Line, Circle and Helix: Core, converter, node, docs, sample. Done. (2) The path from a Point Set: first a spline that stands still, then one
that the game moves. Done. Each landed alone, with a test of equal vertices in the three engines, a sample and the docs.

#### Revolve (G7)

**Built** (2026-12-26). **Revolve** turns a profile around the up axis. It is a node and a card of its own and starts a branch, as a Sweep does.
In Core it is a section of the Sweep step ([geometry plan](geometry-plan.md#revolve)), and in the editor it is the same record (`GeometrySweep.Revolves`).

| Group | Values |
| --- | --- |
| **Profile** | *Upright* (Height; the radius curve is the distance from the axis), *Flat* (Inner and Outer radius; the curve is the height) or *Spline (Point Set)* (the radius is a factor) |
| **Around** | Segments around the axis 3 to 128, Angle, Cap ends (not Flat), Flip faces |
| **Along the profile** | Segments 1 to 256, Radius (Flat: Height, Spline: Radius scale), Twist, Start, End, Texture: those of a Sweep |

- Bend, Twist and Taper were modifiers already, so Revolve was the only one of the first shapes that was missing.
- No drawn profile in the card yet: the radius curve is the drawing for Upright and Flat, and a spline has its own card.
- Not built: sides for a slice of less than 360 degrees, and hard edges at a corner of the profile.

**Sample: dome burst** (`DirectDomeBurst`). A flat wave with a crest, and an upright dome that End lets rise. The model `SweepShapes` of the engine
tests has one Revolve of each profile.

#### Fill (#651)

**Fill** makes a flat surface inside closed lines and starts a branch, as a Sweep does: [design](fill.md). In Core it is the step of a Point Set whose mesh is made from
lines, and in the editor the record of the Point Set node with one part more (`GeometryMesh.Fill`).

## 7. Considered and refused

- **A new "Complex" node.** Already refused in #114.
- **Two saved forms with a converter between them.** See 2.1.
- **A private canvas for procedural graphs.** GPU kernels have one; it cannot share new features of the main canvas.
- **A separate mesh format for #192.** Two mesh models in Core would need copies at every border.

## 8. Questions for the user

**P1. Which values get a pin on the outside of a Texture or Material node?**

| | Option |
| --- | --- |
| **(a) recommended** | Only those you expose ("Expose as pin"). The script exposes those that are connected today |
| (b) | Every value, always, as today |

Why: with nodes there can be a hundred values, and only exposed ones tell us what can change while playing.

**Answered on 2026-12-20: (a).** An image node keeps its choice in the hidden parameter `exposed` (parameter ids with
commas). The script exposes the values that have a wire. Procedural Models follow the same rule since they are graphs (#192).

**P2. In the stack, are Multiply, Saturate and Invert cards or calculations?** They are cards today.

| | Option |
| --- | --- |
| **(a) recommended** | Calculations, shown as a chip. Only image operations are cards |
| (b) | A calculation on the main line stays a card; side ones become a chip |

Why: one rule that anybody can guess. The cost: some stacks of today show fewer cards and need one click more.

**Answered on 2026-12-20: (a).** Maths is a small chip in the stack; detailed editing is mostly done in Nodes.

**P3. Which display opens for a new Texture or Material?**

| | Option |
| --- | --- |
| **(a) recommended** | Stack, then remember the last choice on each node |
| (b) | Nodes |

Why: most effects need six steps or fewer, and a stack is quicker for that.

**Answered on 2026-12-20: (a).**

**P4. The 25 frozen past assets with changed procedural nodes (18 of them with textures or materials): may the script
convert them once?**

| | Option |
| --- | --- |
| **(a) recommended** | Yes, once for #114 and once for #192, as was done for GPU operation names. Recorded results must stay equal |
| (b) | Yes, but wait and do both at one time. The test stays off for them until then |
| (c) | No. Remove them from the test |

Why: they are the best proof that the change lost nothing.

**Answered on 2026-12-20: yes.** The 18 files with textures or materials are converted
([past assets](past-assets.md)). The answer covers these files and this change only.

**P5. What happens when a material has too many steps?**

| | Option |
| --- | --- |
| **(a) recommended** | A cost mark on the node from a measured number, and a hard stop at a high limit |
| (b) | Only a low hard limit (32, as today) |
| (c) | No limit |

Why: the cost depends on how much of the screen is covered, which only the author knows.

**P6. Is the order Merge, Copy to Points, Sweep, Point Compute right for #192?**

| | Option |
| --- | --- |
| **(a) recommended** | Yes: petals first, tornado next |
| (b) | Sweep first (tornado), then Merge and Copy to Points |
| (c) | Point Compute first (free movement), shapes later |

Why: Merge and Copy to Points work with every shape of today, so they give the most new looks for the least work.

**Answered on 2026-12-20: (a).** Merge and Copy to Points first, then Sweep, then Point Compute.

**P8. May the script also convert the Procedural Models in the 18 past assets of #114, once?** (asked for step 1 of the first
geometry graph)

| | Option |
| --- | --- |
| **(a) recommended** | Yes, once, as for #114. The packages made from them must have the same bytes before and after |
| (b) | No. Remove them from the test |

Why: a second way to read a model, only for these files, would stay in the editor for ever.

**Answered on 2026-12-20: yes.** Only these files and this change, and the packages made from them must have the same bytes before
and after. The question said that all edited models are in these files. That was wrong: 11 of the files have one, and 7 more files
with one are outside. Asked again the same day, the user answered **yes for those 7 too**, under the same condition. These 18 files
are all past assets with an edited model. Any other file needs a new answer.

**The condition changed the same day:** the bytes of these packages may change, as long as the intended shape comes out.
Why: what counts is to move on to geometry graphs (SOP), and the modifiers get new ids. What must hold for all 18 files: the
same geometry (equal LFGP packets, or an equal evaluated mesh where a packet differs) and the results in `expected.json`.

**P7. After stage 2, what comes first?**

| | Option |
| --- | --- |
| **(a) recommended** | #192 (G1 to G3) and the evaluator trial (stage 3) side by side |
| (b) | All of #114, then #192 |
| (c) | #192 only; maths in textures later |

Why: they touch different files, and the trial has to wait for #225 and #318 anyway.

**P9. Where does the path of a Sweep come from?**

| | Option |
| --- | --- |
| **(a) recommended** | Choose it on the Sweep itself: Line, Circle, Helix, or a spline from the Attribute graph |
| (b) | Only a spline from the Attribute graph |
| (c) | A separate Path node with its own kind of wire into the Sweep |

Why: a tornado or a ring needs no second graph then, and the stack still shows one card. With (c) two sweeps can share one path, but
every simple case needs two nodes and the user has one more wire type to learn. It can be added later without changing (a).

**Answered on 2026-12-20: (a).**

**P10. Which cross-sections does the first version have?**

| | Option |
| --- | --- |
| **(a) recommended** | Round with a number of sides (triangle, square, tube, half tube) and a flat strip |
| (b) | Also an outline that you draw yourself, as a second spline |

Why: these cover tornado, tentacle, tube, beam and trail. A drawn outline needs rules for its size, direction, corners and caps. It is
on the list of #192 and can follow.

**Answered on 2026-12-20: (a).** Round with N sides and a flat strip come first.

**P11. How do width and twist change along the path?**

| | Option |
| --- | --- |
| **(a) recommended** | A curve for each, from the start to the end of the path, as the width of a Ribbon has |
| (b) | Only a start and an end number |

Why: a tornado is narrow, then wide, then open. Two numbers give only a cone. The curves themselves are fixed at export; the
numbers they multiply (Radius, Twist) can be wired.

**Answered on 2026-12-20: (a).**

**P12. When the game moves an Engine Spline while the effect plays, does the Sweep follow it?**

| | Option |
| --- | --- |
| **(a) recommended** | Yes. The number of rings stays the same, only the points move |
| (b) | No. It is read once, when it arrives, as the points of a Copy to Points are |

Why: a spline that the game owns is mostly wired because it moves (a rope, a tentacle, a beam that bends). The cost is the lower limit
of 16,384 vertices for such a model, and the work for the skin in each frame in which the spline moves. A Copy to Points is
different: there the number of points can change, and with it the size of the mesh.

**Answered on 2026-12-20: (a).** Such a model has at most 16,384 vertices.

**Can start without answers:** most of stage 1 (the owner graph, node definitions and the compiler; P1 is needed for the
pins, P4 before it lands), G2's Core part as a separate library with its own tests, and stage 3 once #225 and #318 are
in. Stage 2 needs P3 before it lands. Stage 5 needs P2 and P5. The order from G2 on needs P6.

## 9. Not verified

- No build, test, engine run or timing was made for this plan. Every "faster" or "slower" for the new loop is a guess
  until stage 3.
- The engine sides (Unity, Unreal, Godot procedural code) were searched, not read in full. The 6-bit and float-texture
  facts come from that search.
- Read only in part: `LbProceduralPixel.cpp`, `ProceduralLowering.cs`, `LayerFlowView.cs`, `RenderGraphCompilation.cs`.
- Not proved: that Godot's material language can hold the shared operation body; that a C++ file made from the shader
  source builds inside every engine plugin; that Point Set geometry covers the welds and smooth normal groups of
  today's models without an extra column.

## 10. Row order from the wires (checked 2026-12-20)

Stage 1 promises today's bytes, so the compiler must find today's row order without row numbers. The rule: walk back
from Result; before a node, write its inputs, first input first; write each node once.

Checked with a read-only script that does today's RGBA step and clean-up, throws the row numbers and the list order
away, and rebuilds the rows. It did not run the real compiler; the stage 1 test will.

| Files | Textures and materials | Same rows |
| --- | --- | --- |
| Samples and modules | 222 | 218 |
| Past assets | 206 | 206 |

The four others are the textures "LogoA logo" and "LogoB logo" in `CpuLogoMorph` and `GpuLogoMorph`. Their Alpha Mask reads
the colour first and the mask second, but the mask rows were made first. No rule of "which input first" fits every file:
the soft-particle materials use the same operation the other way round. The two orders are the same graph with the same
values, so the result is the same; only the order of independent rows changes.

Other orders that were tried (last input first, by depth, longest branch first) miss more nodes.
