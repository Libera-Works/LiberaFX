# Points from files (#115)

Status: all five stages are built, 2026-12-24. Baked animation (#351) uses the same reader of glTF. Stages are in section 9; section 10 has the decisions.
Builds on [Point Sets](point-sets-attributes.md), [baked data](bake.md), [units](units.md) and [shapes](shape-attribute.md).

## In short

- **A file is one more source card in the Attribute Graph: Point File.** Its result is an ordinary Point Set. Particles, Goal,
  Field, Topology and the cards after it do not know that it came from a file.
- **The editor reads the file once and keeps the points in the project.** The exported effect holds points. No engine, no
  plugin and no game ever opens the file.
- **First OBJ and PLY, then glTF, last FBX.** All four are read by small readers of our own, without a library.
- **Alembic and USD are not worth their size.**
- Named values of a file (a PLY can carry any) use the named columns that text (#116) adds to baked points.

## 1. The contract

| | |
| --- | --- |
| Domain | Attribute. The card makes points; it does not move, join or draw them |
| Takes | a file at authoring time, and the settings of the card |
| Gives | one Point Set: Position, Normal, UV0, Color and the faces or lines of the file; the named values that the author chose |
| When | in the game the set is there before the first particle, like a still shape |
| CPU, GPU, engines | the same points everywhere: data in the package (table source 8, baked points) |
| No file chosen | an error at export that names the card |
| File gone, or on another PC | nothing happens: the project has the points |

**What it opens.** Emission from a scanned cloud or a model without any engine; Goal to a file's points (gather, morph); Field and
Topology from them; ribbons along the lines of a file. All of it is there today for baked points.

**An engine's model still enters only through Attribute** (decision of 2026-12-22). This card keeps that rule: a file also enters as a
Point Set, and never as a model that a renderer or a Procedural Model takes directly. Drawing a file's model, or bending it, comes
through *Point Set as the first step of a model* ([shapes](shape-attribute.md), step 6), for every source at once. A model that
the game has anyway stays an Engine Mesh: that one follows the engine's asset, this one is the author's own data.

## 2. The formats

| Format | What it is good for | Reader | Cost | Verdict |
| --- | --- | --- | --- | --- |
| **OBJ** | every modelling tool writes it; faces, normals, UV, lines | ours, text | the SDF bake has a small one already; the new one replaces it | **stage 1** |
| **PLY** | scans and point clouds; colours and any named value | ours, text and binary | a few hundred lines | **stage 1** |
| **glTF / GLB** | the one format whose axes and unit are fixed by its standard; exact normals, UV, colours, parts placed in a scene | ours: JSON (part of .NET) and plain number blocks | a few hundred lines. Compressed files (Draco, meshopt) are refused by name | **stage 3** |
| FBX | what many game teams have on disk | ours: binary version 7, meshes and the scene they stand in | a few hundred lines. The text form and versions before 7 are refused with a message | **stage 5**, decision 1 |
| Alembic | caches of moving points | the Alembic library (BSD) with Imath (BSD) | two C++ libraries on three systems, for a use that we leave out (section 7) | no |
| USD | scenes of film pipelines | OpenUSD (a licence made from Apache 2.0, with a changed trademark section) with oneTBB | by far the largest: its repository is over 300 MB, and it brings plugins and data files that must ship along | no |

- The Autodesk FBX SDK is not free software and cannot be part of this repository. It is not considered.
- The sizes are those of the source files and repositories. The time to build Alembic or USD and the size of the result were **not
  measured**; the dependencies alone decide it.
- **Is going through glTF enough?** For models, yes: tools that open FBX, Alembic or USD also write glTF, and glTF loses nothing that a
  Point Set holds. For clouds PLY is the common exchange. It costs the author one export, and that is the honest price of
  leaving the others out. It is not enough for a team whose files are all FBX: that is why FBX is the last stage.

## 3. What becomes a point

**The vertices, together with the faces.** Nothing is thrown away, so the reader of the set chooses, as with a shape:

| Pick | Result |
| --- | --- |
| Points | one place for each vertex |
| Surface | spread over the faces by area. This is there today and costs no points |
| Edge | anywhere along the lines, when the file has lines and no faces |

- One corner used with two normals or two UVs becomes two points, as in every engine. A cube with hard edges has 24.
- A file without faces is a cloud: points only.
- **A fixed number of points on the surface** (one particle for each point, evenly spread) is another wish: a Goal and
  Topology count points. It is a choice of the card: *Points: Vertices / Spread over the surface*, with a count and a seed (below).
- **Clouds are thinned, models are not.** A scan can have many millions of points. *Most points* (100,000 at first, up to 1,000,000,
  the limit of Core) keeps an even choice, always the same one, and the card says "100,000 of 3,214,000". A model with too many
  vertices is refused with its number: leaving out vertices would tear holes.

### Spread over the surface (stage 4)

| Question | Decision |
| --- | --- |
| How even | **By area, exactly:** the surface is cut into as many equal shares as points, face by face, and each share gives one. **Without clumps:** of six places in its share, a point takes the one that is farthest from the points before it. By chance alone the nearest neighbour is half a spacing away; here it is about three quarters. Moving all points apart in many rounds would be a little more even and take many times longer; it is not done |
| How many | 10,000 at first, 1 to 1,000,000 (the limit of Core). *Most points* is for clouds and does not count here |
| Seed | A plain number, 0 at first, never the clock. The same file, settings, count and seed give the same bytes on every PC |
| What a point has | Normal, colour, UV and values, blended between the corners of its face. The value named `Rotation` comes from the nearest corner: between two rotations there can be a third that is neither. A UV seam stays sharp, because each side has corners of its own |
| Faces and lines | None: the set has points only. *Surface* on a spread set would mean nothing. Whoever wants the faces keeps the vertices |
| Order | Along the faces of the file, as the vertices |
| Size and origin | Those of the model, so that another count or seed does not move it |
| A file without faces | Refused with the reason, and the card keeps its points |
| Where | The editor, when the file is read. The effect, the converter, Core and the engines see ordinary baked points |

The count and the seed belong to the hash of the points only while they are spread, so points that were read before stay valid.

### Spread through the inside (#658)

For one body of metaballs without holes, and for particles that hold a shape from within.

| Question | Decision |
| --- | --- |
| What was there | The inside of a shape card (*Emit from Shape*, Inside) is a place by chance: it leaves clumps and holes, and a model of a file has none at all. One metaball with a shape (#489) fills a box, a capsule or a ring by itself |
| How even | Eight places for each point are drawn by chance inside. Then each point takes the place with the most room: the distance to the points before it, or twice the distance to the faces, as if a point stood behind them. In a cube the closest two points are 0.7 of a spacing apart, by chance alone 0.1 (a trial of this rule; the test measures it) |
| A small number | The order goes from coarse to fine, so the first points alone fill the model as evenly |
| Radius of the balls | 1.6 spacings (the cube root of volume ÷ count) leave no hole at an Iso Level of 0.5. Places by chance need 1.8 to 2.2, and their surface lies twice as far outside. The guide gives the rule; the card cannot know the radius |
| What is inside | What the SDF bake calls inside (most of three rays cross the skin an odd number of times), so an SDF Field and the points of one file agree. Two parts that overlap are outside where they do |
| What a point has | Normal, colour, UV and values of the nearest place of the skin |
| How many | 1 to 100,000. More balls nobody draws, and each point looks at some hundred places |
| Refused | No faces, or no inside: with the reason, and the card keeps its points |
| Where | The editor, as for the surface. Core and the engines see ordinary baked points, and no node, kernel or plugin changes |

Left out: the inside of an engine's model (its faces are only there in the game) and a spread inside of a shape card (its *Inside* is a formula without points).

### Names and types

| Point Set | OBJ | PLY | glTF |
| --- | --- | --- | --- |
| Position | `v` | `x y z` | `POSITION`, moved by its nodes |
| Normal | `vn`, else from the faces, else up | `nx ny nz`, else the same | `NORMAL`, else the same |
| UV0 | `vt` | `u v`, `s t`, `texture_u texture_v` | `TEXCOORD_0` |
| Color, linear | `v` with three more numbers | `red green blue alpha`, also `r g b a` and `diffuse_red …` | `COLOR_0` |
| Named columns | none | every other number of a vertex | names that begin with `_` |

- **Color:** whole numbers of a PLY, and the colours of an OBJ, are colours as a screen shows them and are made linear. PLY colours
  with a decimal point and glTF colours are linear already. White when there are none.
- **UV0:** V is 0 at the top, the rule of our materials (#375). OBJ and PLY count from the bottom and are turned over; glTF is not.
- Tangent and UV1 are not carried by baked points. Nothing asked for them; they read 0, as for every frozen set.
- **Named values:** a PLY value becomes a column with its own name (`intensity`, `confidence`), read with **Read Point Attribute**. The
  author sees the list, ticks which ones to read, and can give another name; a new file starts with none, because each costs room in
  the project. Values with one stem and `_x _y`, `_x _y _z` or `_x _y _z _w` are one value of 2 to 4 numbers, and `vx vy vz` are `v`. Only
  columns that something reads go into the package. The reader keeps the numbers of the chosen values only: a scan can have hundreds.
- **When a chosen value is missing:** Read Again of the same file is refused and names it, because particles read it. Another file is
  read, and keeps the values that it has too.

## 4. Axes and units

The rule of #367 and #375: LIBERA is X right, Y up, Z forward, in metres, and a value is converted **once, at the border**. Here the
border is the reading of the file. After it the file's axes are forgotten. No engine adds anything for a file.

| | Up | Front | One unit | Does the file say so? |
| --- | --- | --- | --- | --- |
| glTF | +Y | +Z | 1 m | yes, the standard fixes it |
| FBX | from the file | from the file | from the file | yes |
| OBJ | +Y | +Z | 1 m | **no**. The usual values are filled in, and the card asks to check them |
| PLY | +Z | -Y | 1 m | **no**. The same |

- **Front** is the side that a model shows, for example a face. It looks along +Z in LIBERA.
- All of these formats are right-handed, LIBERA is left-handed. So left and right are mirrored once and the corners of each face are
  turned, so that outside stays outside. **Mirror left and right** is there for files that a left-handed tool has written.
- **Position** takes axes and unit, **Normal** the axes only. Colours, UV and named values are taken as they are, except the reserved
  names of #367 (`Velocity`, `Rotation`, `Radius`), which convert as they do for points from the game.
- **Origin:** as in the file, the middle, or the middle of the underside. Scans often lie hundreds of kilometres from their zero. The
  origin is taken off in double precision before anything is rounded.

**What the author corrects:** file, up, front, metres for one unit, mirror, origin, most points. All of them are plain settings of
the card. Changing one reads the file again in the same step, so points and settings never disagree. When the file is
not there, the change is refused with the reason. Up and front cannot lie on one axis: choosing the other one's axis turns that one along.

The decided **dialog** (2026-12-21: the same one for the menu and for dropping a file; a preview with arrows and a box of 1 m; one
answer for several files) fills in the same settings. Files of one format share one answer, because one tool wrote them. **Choose File** on a card
opens it too. Its picture shows the points that the effect gets, by the same conversion. Like every 3D picture of the editor (`EffectOrbit`) it is left-handed: a mirrored picture could not answer whether left and right are right. It starts at the front of the model, where the others look along +Z. MCP takes them as arguments: for a format that does
not say its axes they must be given, otherwise the tool answers with a question instead of a guess.

## 5. Where the points are kept

In the project, on the card, in the form of baked points (LFBK, [bake.md](bake.md) §2.1). This is what a frozen Point Set
does today, and the runtime reads it already.

| | |
| --- | --- |
| Size | 48 bytes a point and 12 a triangle: 100,000 points are 4.8 MB in the effect and 6.4 MB in the project |
| Why not only a path | an effect must open and export on another PC, on a build server and for an AI client |
| Used by several effects | a Point Set library (`.lfxpts`) holds such a card; the points are stored once in a package |

**When the file changes.** The card keeps a hash of the file and says "The file has changed" with **Read Again**. It never changes an
effect by itself. **Read when it is saved** is a switch of the card, off at first. It works while the Attribute Graph is open: the editor looks once a second, and
reads when two looks in a row find the same new file, so that it never takes half of one. Each reading is an undoable step, and what was undone
is not read again until the next save.
The path is written relative to the project when the file lies in its folder. Otherwise it is the full path, which can hold the name of an account:
the dialog says so and offers a copy in the folder `Point Files` of the project. A copy never writes over another file.

## 6. A file nobody should trust

A reader never crashes, hangs or takes memory because a file says so.

- **At most 256 MB** for a file, checked before it is opened as a whole.
- **Every count in a file is checked against the bytes that are left** before anything is allocated: a PLY that announces a
  billion points in 200 bytes stops at its header. Lists of a face are checked in the same way.
- Points, corners and faces have limits: 8,000,000 points of a cloud, 1,000,000 points and 2,000,000 triangles of a model (what a Point Set
  of the runtime holds), and 48 MB of points on one card. Every index is checked. Every number must be finite and small enough for a float.
- A message names the file, the place (line, element or byte) and what is wrong. A file that is cut is an error, not half a model.
- glTF: numbers are read only from the file itself, or from a file next to it. Web addresses and paths that leave the folder are refused.
- **Tests:** good files made by a script, then the same files cut at every length and with changed bytes. Each run must end in a
  result or in our own message, in time and with limited memory.
- **Whole values are broken, too** (`--damaged-model-files`, 2026-12-24): counts, indices, links between the parts of a file, and numbers that
  are none or huge, for the points of all formats and for the frames of a Vertex Animation. What a number changes is fixed by its seed.
- **A glTF can ask for memory without having the bytes**: a list without data is zeros, and many lists can show the same bytes. So a list without
  data has at most 16 million numbers, and a vertex at most 32 joints (8 sets). Joint places are worked out once for each node and frame.

## 7. Animation

**Left out.** The first pose, or the rest pose, is read, and the card says so.

- A Point Set in a package does not change. Points for 60 frames of 100,000 points would be 290 MB.
- What moves in a game is there already in a cheaper form: a **Skeletal Mesh** with its bones and shapes, a **Procedural Model** that
  changes, points from the game, and the simulation itself.
- A cache of moving points would need a stream of its own in the package and in the GPU block. That is a feature with its own
  issue. Nothing here blocks it.

## 8. In the code

- **Readers** in `Editor/Services/PointSets/Files`: bytes in, a plain table in the file's own axes out. No graph, no UI. The converter
  compiles them too.
- **Faces with more than three corners** are cut in one place for every reader, when all points are known. A fan stays where all its
  triangles turn the way of the face; otherwise ears are cut. Triangles that all turn that way and have the outline of the face around
  them cover it exactly once, so a cut is either right or known to be unsure. Faces that cross themselves are unsure: they keep their
  fan, and the card gives their number. The work for one file is limited.
- **glTF** has one reader in `Editor/Services/Files/Gltf`, which knows no effects: buffers, accessors, nodes, meshes, skins. Points are made from it here, animation in #351.
  All meshes of the scene are one set of points, placed by their nodes, or by their bones, in the rest pose. A node that mirrors turns its faces.
  The files beside a `.gltf` belong to it: the hash, the check for a change and the copy take them along.
- **One conversion** from that table to baked points: axes, unit, origin, thinning, normals. One place for every format.
- **The table of Point Sets** gets no branch of its own: a card whose points the converter knows is behind one interface that #116 adds, with
  text as the first card and the point file as the second. #116 also adds the named columns to the baked form, the package and Core.
- **The SDF bake** had a reader of its own. That reader is deleted: it takes every format of the card, with the same settings
  and the same conversion, so the surface lies on the points.

### What the FBX reader does

- **The container** (`Files/Fbx`) knows records, properties and packed lists, and nothing of effects. A record is looked for when somebody asks,
  so records inside each other take neither memory nor stack. Before room is made for a list, its length is checked against the limits of a
  model and against what its bytes can unpack to; all lists of a file together may unpack to 512 MB.
- **Places:** move, turn (with its order and the turns before and after), scale, pivots and offsets, the three ways of taking the scale of the
  parent along, and the offset of the mesh itself. The parts are solved in a loop, not by recursion.
- **Settings:** up, front, side and unit stand near the beginning of the file, so the card, the dialog and the SDF Field read at most 4 MB for
  them. The side only says whether the file is mirrored. A new file starts with them; what the author changes afterwards stays, also for
  another file that says the same.
- **Colours** are taken as a screen shows them and made linear, as for OBJ. The format does not say which they are.
- **Test files are built in the test**, record by record, because no tool that writes FBX was at hand. The reader was also tried by hand on files
  of real tools (versions 7.3 to 7.5); they are not ours, so they are not part of the repository.

## 9. Stages

| | Content | Tests | Lands alone |
| --- | --- | --- | --- |
| **1** | **OBJ and PLY, the card Point File**, settings, Read Again, card, viewer, MCP, docs, a sample whose file a script makes | readers against files by hand; cut and damaged files; left, right, up, down, front and back of a figure whose sides all differ; the same bytes twice; particles in the native library stand on the points | yes |
| **2** | **Named values** as columns; hollow faces are cut right, with the choice of the author | types and names; unread columns are not in the package | yes, after the named columns of #116 |
| **3** | **glTF / GLB, the dialog** with its preview, dropping files, several files, reading on save; the SDF bake with the same settings | files by hand; the same figure as OBJ, PLY and GLB gives the same points | yes |
| **4** | **Spread over the surface** with a count | even by area, however the model is cut; no clumps; the same for the same seed; many points on stacked faces in a short time | yes |
| **5** | **FBX**: meshes, places, the axes and the unit of the file as the first settings | the same figure again, standing in all 48 ways; places worked out by hand; damaged and hostile files | yes |

## 10. Decisions

Made by the coordinator on 2026-12-23 while the user was away, by the proposals of this memo. Decisions 1, 2
and 4 were shown to the user on 2026-12-23, no objection. Decisions 3 and 5, and those of stage 4 (section 3), are still to be listed for the user.

1. **FBX is the last stage, with a reader of our own** (2026-12-24; before, the plan was a library, 1.4 MB of foreign C that reads untrusted
   files inside the editor). It reads what points need and no more: no bones, no animation, no materials, no curves.
2. **No Alembic and no USD.** Their real use is moving caches, which section 7 leaves out.
3. **The points stay in the project.** The price is a larger project (6.4 MB for 100,000 points). The other way is a project that opens
   only where the file is.
4. **A cloud is thinned to 100,000 points at first**, with both numbers on the card and a limit of 1,000,000. The other way is that a
   dropped scan makes an effect of 48 MB before anyone has looked at it.
5. **The SDF Field gets the same axis settings in stage 3.** Before, its bake took the numbers of the file as they are, so the same OBJ
   stood mirrored beside its points. Old bakes of a file stay as they are and are shown as out of date.

Found in the review of stage 1, and done in stage 3: changed settings read in the background, one after the other, and the card says that it is
reading; a file outside the project's folder is named in the dialog with the reason, and can be copied into the project.
