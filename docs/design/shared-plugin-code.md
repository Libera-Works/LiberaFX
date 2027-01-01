# Shared plugin code (#574)

Status: 2026-12-28. The order of the moves and the rule and limits of §5 and §6 are accepted. The trial of §3.1 succeeded, so the list is the way for all GPU work. What is moved, and what is left, is in §4.

The same code is written in three plugins, so a feature costs three times the work, and an integration in an own engine is large.
This page says what is written three times, what Core should take over, in which order, and what a person writes by hand afterwards.

**How the numbers were made.** Lines are counted by a script over `Plugins/` at `a40d53eb26`: hand-written files only, blank lines and comments included, without
tests, samples, generated shaders and the wrappers that compile Core. A file belongs to one row, chosen by its name, so a row can be some hundred lines off.
"Read" means the code was read in all three plugins. "Counted" means only the files were counted. Every number of lines that *go away* is an estimate, perhaps 30 % off.

## 1. What each plugin does

Classes: **3x** the same idea written three times; **engine** only the engine can do it; **UI** the engine's own editor. Main places:
Unreal `Source/LiberaGpuRuntime` and `Source/LiberaRuntimeForUnreal`, Unity `Runtime`, Godot `src` and the addon's scripts.

| Responsibility | Main types | Unreal | Unity | Godot | Class | Basis |
| --- | --- | ---: | ---: | ---: | --- | --- |
| Component, playback, submission of draws | `ULiberaSpawnableComponent`, `LiberaFxEffect`, `LiberaFxEffect` (`Player*`) | 11,100 | 4,300 | 5,700 | 3x in part | parts read |
| GPU step, pools, sort | `LiberaGpuEffectRuntime`, `LiberaGpuParticleRuntime`, `LiberaFxGodotGpuResources`, `*Pool`, `*Batch*`, `*Sort` | 4,000 | 2,000 | 2,400 | 3x | read |
| Other GPU state, payloads, binding | `LiberaGpuState`, `LiberaGpuMetadata`, `LiberaFxGodotGpu` | 4,500 | 2,900 | 7,400 | 3x in part | counted |
| Fluids | `LiberaGpuFluid3D`, `LiberaFluid2DInstance`, `LiberaFluid3DInstance`, `LiberaFxGodotFluid*Bridge` | 1,500 | 2,300 | 5,000 | 3x | 3D read |
| Ribbons and topology | `LiberaGpuTopology`, `LiberaFxGodotGpuTopology` | 1,800 | 2,400 | 2,900 | 3x, draw: engine | counted |
| Point Sets, Fields, Constraints | `LiberaGpuPointSetPublish`, `LiberaGpuConstraints`, `LiberaFxGodotGpuPointSets` | 2,200 | 2,200 | 2,800 | 3x, reading a mesh: engine | counted |
| CPU sprites and their batches | `LiberaCpuSpriteBatches`, `LiberaFxCpuSpriteBatches`, `LiberaFxGodotCpuSpriteBatches` | 2,300 | 1,200 | 2,800 | 3x | batches read |
| LOD, views, draw order | `LiberaLodViews`, `LiberaFxLodViews`, `LiberaFxGodotLodViews`, `*DrawOrder` | 1,600 | 1,300 | 2,800 | 3x in part | LOD read |
| Models, materials, textures | `LiberaSpriteMaterials`, `LiberaFxMaterialParameters`, `LiberaFxGodotProcedural` | 4,500 | 3,800 | 2,800 | mostly engine | counted |
| Metaballs, decals | `LiberaGpuMetaballRenderer`, `LiberaFxDecalProjectors` | 1,200 | 1,800 | 1,600 | surface 3x, draw: engine | counted |
| Render targets, post process | `LiberaRenderTargets`, `LiberaFxPostProcess`, `LiberaFxGodotRenderTargetPass` | 2,500 | 1,900 | 3,300 | rules 3x, passes: engine | counted |
| Lights (more is on its way, #150) | `LiberaSceneLight`, `LiberaFxGodotFakeLights` | 300 | 200 | 1,200 | 3x, the engine's own light: engine | Godot read |
| Live preview: find, connect, receive, replace | `LiberaPreviewDiscovery`, `LiberaEditorConnectionComponent`, `LiberaFxUnityWssPreview`, `liberafx_package_preview.gd` | 4,200 | 800 | 1,500 | 3x | read |
| Asset matching | `*ResourceIdentityAdapter`, `liberafx_resource_adapter.gd` | 1,100 | 2,000 | 700 | protocol 3x, search: engine | counted |
| Debug lines, statistics, draw boxes | `LiberaDebugDrawScope`, `LiberaFxNativeStatistics`, `LiberaFxGodotDebugPlayback` | 1,500 | 900 | 1,800 | 3x | draw boxes read |
| Mirror of the C ABI | `LiberaFxNative*`, `NativeDescriptions` | 0 | 5,800 | 0 | could be generated | counted |
| Checks of recorded and selected GPU frames | `LiberaGpuSelectedVerification`, `LiberaGpuParticleRuntime.Selected`, `LiberaFxGodotGpuSelected` | 1,100 | 1,200 | 2,400 | not needed to play | read |
| Engine's own editor | importers, detail panels | 2,600 | 1,700 | in "rest" | UI | counted |
| Rest | clips, globals, Live Game, world, render scope | 8,200 | 6,900 | 8,100 | mixed | not judged |
| **All** | | **56,200** | **45,600** | **55,300** | | |

**Why Godot is so large.** By this count it is as large as Unreal, although it has almost no editor code. Four reasons:

- Everything the render graph does in Unreal is written out: buffers, binding sets, barriers, release, and the call to the render thread and back. The fluids
  alone are 5,000 lines, against 1,500 and 2,300.
- The engine has no "draw for this camera", so LOD and render targets work with visual layers.
- 2,400 lines are checks and test hooks.
- Files for CPU sprites on the GPU, the views of a place and material files have no counterpart of that size elsewhere.

**Why running the GPU work is so large, and is the VM in there?** No hand-written VM is in the plugins. The interpreter is one generated shader. The size comes from
making and binding buffers for each feature, from the order of the passes, from pools and batches, and from the checks of recorded frames.

## 2. What Core should take over

The rule of culling in Core (#571) holds everywhere: one call a frame for all effects of a world, plain arrays in and out, the result is a snapshot, and
one struct for C++ and C with `structSize`.

### 2.1 GPU work: one list, one executor

*Core has:* the sort plan, the plan of a fluid substep (`makeFluid2DPlan`, `makeFluid3DPlan`), fluid constants, spawn threads (`gpu_batch::assignSpawnThreads`).

*Proposed:* Core returns the GPU work of a frame as a list, and each plugin has **one** executor for all features.

- **Resources** by index: size, format, and how long they live (kept, this frame, given by the engine).
- **Commands:** upload; clear; copy with offsets; dispatch (kernel, bindings, constants, groups direct or indirect); read back with a tag; repeat a group with other
  constants for each round (one fluid substep has up to 144 passes, a frame up to 64 substeps).
- Each binding says read or write. Each dispatch has a **stage**, so that small systems still share passes ([gpu-small-systems.md](gpu-small-systems.md)).
- Core decides every condition before it makes the list. A list has no "if".
- Raster passes are not on a list (§3.5). Blend, cull and depth stay in `*.shader.json`.

*The state behind it moves too:* spawn count, remainder, cursor, burst, pool chunks and slots, groups that step together, the instance rows.

| Fits | Fits partly | Does not fit |
| --- | --- | --- |
| step, sort, topology, Constraints, Point Sets, gather and reduce of Fields, metaball surface, draw boxes, fluid steps, light grid, spray, the picture of a Procedural Texture | fake lights: the compute part is on the list, the raster passes stay in the plugin (§3.5) | draws through engine materials (sprites, models, ribbons, decals), blur and distortion, the draw of the fluid volume, asset textures, the read-back call, the engine's main light |

*Stays in the plugin:* the executor (limit 500 lines, §3.3), making buffers, hand-over to the scene. In Unreal the shader SDK generates parameter structs and shader classes; the
render graph still sees every resource and sets the barriers. In Godot a renderer without a compute device has no GPU particles today, and that does not change.

*Lines away, after adding the executor:* 3,500 Unreal, 3,300 Unity, 6,000 Godot, of about 6,600 / 7,000 / 11,000 in these features. The same work planned feature by feature
removes about 15 %, as the lights showed. Estimated from file sizes and from the share of binding and order in the files that were read.

*Speed:* the GPU does the same dispatches. The CPU gets a table lookup and a copy of constants for each command. In Unity the list must come in one native call, never one for each command.
*Danger:* medium to high. *Proof:* the exact tests of each feature, the number of graph passes and shared groups, and times, old and new in turn.

### 2.2 Live preview and asset matching: one optional library

*Core has:* frame decoding, sequence, dispatch to callbacks, clock, invitation (`Live.h`).

*Proposed:* a separate library that is not part of a shipped game. It finds the editor, checks it, connects, says hello, receives, replaces the package, connects again, and answers
the editor's questions about assets. The engine calls it once a frame and gives three callbacks: accept a package, find an own asset by name, list own assets.
Preview motion, quality, distance and Signals come out as plain values, debug lines and statistics as arrays.

*The socket stays in the engine* (decided 2026-12-28): Unreal, Unity and Godot each have one with TLS already, and one in the library would bring a new TLS dependency or work on Windows only. The library tells
the engine to open, send and close, and gets what arrives. The engine shows it the certificate of the connection, and only for the invited one does the access token come out, so no engine can send it unchecked.
Godot cannot look at that certificate: it asks the editor for it through the pipe, the library checks its fingerprint and that it is alone, and Godot trusts only this one.

*The checks* are in `Core/Source/Live/Preview`, and where the engines differed the strictest one counts: the process named by the pipe serves it, as the same user, and is `LiberaFx.exe` (a pipe given by a test skips only
the last); whoever serves it cannot act as the engine; one line of at most 4,096 bytes with a valid invitation to this PC; the SHA-256 of the certificate, compared in constant time.

*Stays:* the socket, the asset search, thumbnails, moving the previewed object.
*Lines away:* 2,500 Unreal, 1,800 Unity, 1,500 Godot (from the sizes of discovery, session and matching, less the socket and what searches assets).
*Speed:* none in a game. *Danger:* low for games; medium for safety, because the checks of the user, the program and the certificate move, so they move first with their tests.
*Proof:* the preview tests of the three engines, and one test of the library alone against the real editor.

*State (2026-12-28):* the library is there (`liberafx/LivePreview.h`) and Unreal uses it: its own discovery, checks, message order and statistics text are gone, connecting no longer stops the game thread, and a lost
connection is tried again. Godot uses it too, through `LiberaPreviewConnection`: a node with a script has the WebSocket and the player. So does Unity (`LiberaFxLivePreview`), with an `SslStream` as its socket.

*A part of its own in every engine* (decided 2026-12-28): what talks with the editor is a separate library that Core and the runtime do not know, and a shipped game does not contain it.
- *Unity:* a second native library, `liberafx_live_preview`, beside `liberafx_native`; its .meta allows the Unity editor only. It has its own copy of the Core parts it uses, so only bytes, texts and numbers
  cross its border, never a handle of `liberafx_native`.
- *Unreal:* a module of its own with the library, the socket and what drives them, which a shipping target does not build. It uses the two runtime modules, never the reverse. `ULiberaEditorConnectionComponent` stays
  in the runtime as a shell, because levels may contain it; the module registers itself with it when it is loaded. Without the module the component says that this build has no live preview.
  The module is `LiberaLivePreview`, of the type Runtime with `"TargetConfigurationDenyList": ["Shipping"]` in the .uplugin. Unreal uses this list for every target, also for a project that is packaged with the
  prebuilt plugin, and again when it loads modules. The type DeveloperTool was not taken: it is also off in Test builds, and a project can turn it on for shipping. The rule is that of the asset override:
  the editor and development builds have it, also packaged ones. `unreal-ship` looks into the objects of the shipping game, and `Check-UnrealPackagedGame.py` into the finished one, whose level has the component.
- *Godot:* the library is linked into the extension of the editor and of debug builds, and left out of the release template. Godot picks one library file for each kind of build, so the extension is linked
  twice from the same objects: `liberafx_godot` and `liberafx_godot.release`, which has an empty function in place of the class `LiberaPreviewConnection`. The .gdextension names the second for release exports.
  The script `liberafx_live_preview.gd` stays, because scenes may contain it; there it says that this build has no live preview. `package_checks.py` looks into both libraries.

*Not a step to a preview inside the editor* (decided 2026-12-26): no renderer of effects runs in the editor's process, because a crash of the renderer would take the author's unsaved work with it. A preview without an engine would be a separate program that connects through this library, as an engine does; it is not planned now. The engine's live preview stays the main one, as a game's post process, materials and lights only work there. The small pictures on the node cards stay in the editor.

### 2.3 Choice of draws: batches, LOD, order

*Core has:* the rule of a LOD transition and its tracker (`LbDrawLevels.h`), draw order keys, visibility.

*Batches: Core's rule is there* (`LbDrawBatches.h`, C ABI `DrawBatches.h`; [draw-batching.md](draw-batching.md) §5a). All three engines ask it, also which draws may join.

*Later, not in batch 16:* the table of culling (#571) gets two more columns, LOD answer and batch. There is one rule already without them: all three engines ask Core's `LodViews` and `DrawBatches`. In: for each draw its keys (chain, material values as one number from the engine, order, view, basis,
origin). Out: groups with their members in order.

Read in all three batch files: the same key, the same groups, the same split at 1 km from the first member, the same rule that a single draw does not batch.

*Stays:* the number for the engine's material values, the primitive or mesh that a batch draws with, Godot's layers.
*Lines away:* 1,000 Unreal, 900 Unity, 1,900 Godot. *Speed:* equal or better, one pass over arrays.
*Danger:* medium, a wrong key draws a wrong picture. *Proof:* old and new groups compared in the tests, then pictures. Not before #571 and the draw side of #394 are in.

### 2.4 Component and playback

*Core has:* `SpawnableHost`, `EffectWorld`, `EffectLifecycle`, frame inputs, prepared playback.

*Proposed:* one playback object with start, stop, finish, prewarm, restart after an error, the order of a frame, and the tables of live scopes. The component becomes properties and forwarding.
*Stays:* the component class, its properties, engine events, transform and cameras.
*Lines away:* 1,500 Unreal, 1,200 Unity, 1,500 Godot. This is the least certain estimate; only the function lists and some parts were read.
*Danger:* high, because small differences in order are visible to games. *Proof:* one table of events and expected states that all three engines play.

The design of the object: [playback-object.md](playback-object.md).

**The table (step 9, design accepted 2026-12-28; no playback code moves with it).** `Tests/playback-table.txt` holds what the engines do
today, not what they should do; its grammar stands at its top. The tool tests write it and the three packages that it plays with the fixed step
fixtures (`PlaybackTableTests.cs`). Each engine has only a small player (`Libera.Runtime.PlaybackTable`, `LiberaPlaybackTableVerification`,
`playback_table_smoke`): it reads a line, makes the call, runs the frames of 1/60 s and compares. A line or a field that it does not know is
an error with the line number, so that a typing error does not pass.

```
case pause loop
do start     | playing time=0 cpu=2 |
do frame:2   | playing time=2 cpu=2 | signal:born#1@1(playing)
do pause     | playing+paused time=2 cpu=2 |
do stop      | idle time=0 cpu=0 |
do frame:1   | idle time=0 cpu=0 | gone:stopped#1@3(idle) finished:stopped#1@3(idle)
differs unity 5 events= : <why, and the decision>
```

- **After each line:** the public state and the pause, whether the call was refused, the effect time in frames, the living CPU particles, and the
  events since the line before, in their order: Signals, the error, `finished` and the State Signal. An event that comes inside the call
  stands before a `/`.
- **Each event** has the number of the play that it belongs to (every start or restart that plays anew raises it), the frame of the case
  and the state that a handler sees: `finished:ended#1@6(finished)`. `call:ok` or `call:refused` is the answer to a call in the handler
  before it.
- **Differences:** a line `differs` names the engine, the line of the case, the field, its value today and the reason. The player of that
  engine expects this value, so a difference that goes away turns the test red as well. A case that an engine cannot play is `absent` with its
  reason; it is never left out silently.
- **Core** plays the cases that need no component, in the tool tests (`--playback-table`), and says how many it leaves out.
- **Not in the table:** GPU particles and other frame rates, which the fixed step tests compare in each engine; instances, which no engine
  counts in public; hiding, switching off and leaving the tree, which follow the engine (#8) and stay tests of the engine.

The three tests of the end of a play (`FinishedEvent` and its two sisters) go in the request in which the table covers their rows, row by
row. What needs a real object (Destroy, Hide, the level goes) stays a test of the engine if the table cannot play it.

**Differences found by reading, and the target of the playback object** (decided 2026-12-28). The table has to confirm them. Nothing is
repaired before the playback object, except a crash or a lost event.

| # | What | Unreal | Unity | Godot | Target |
| --- | --- | --- | --- | --- | --- |
| 1 | `finished` after an effect ran out | same frame | one frame later | same frame | same frame |
| 2 | State while its last signals are delivered | Ending | can be Finished already | Ending | Ending |
| 3 | Effect time after an error | the last time | 0 | 0 | the last time; Stop sets 0 |
| 4 | The error event of a start that fails | inside the call | inside the call | with the frame, just before `finished` | with the frame, just before `finished`; the call returns the error at once |
| 5 | Play while it plays, after another package was assigned | starts the new one | goes on | goes on | goes on; Restart takes the new one |
| 6 | A signal to a stopped effect | refused; an error event too if it has played before | refused | refused | refused, without an event |
| 7 | A call inside a handler | allowed | signals refused in a script action | refused as busy in a script action; the first step of a Play waits for the next advance | never refused as busy: taken, and in effect at the latest with the next advance. Every handler where that is not possible is marked |
| 8 | The object is switched off or leaves the tree | no such event found yet | stops at once | goes on when it is back within the frame, else stops | the rule of the engine wins; its documentation says so |

**Order of the events, the target** (decided 2026-12-28; the words are in [game-api.md](game-api.md) §10 point 2):

- **B1** At the end of a play: Signals, the error if there is one, Gone for every scope, `finished`. A Stop, Restart or delete in a handler
  drops the waiting Signals of that effect only.
- **B2** What ended before the advance of a frame is told first, before any Signal of the new play. A play that a handler starts advances for
  the first time in the next frame.
- **B3** Deleting drops the Signals of the effect that still waited, whether its own handler or that of another effect deletes it. The engine
  decides when the object is gone; then comes `gone:owner`, and nothing after it.
- **B4** All effects of a frame advance first. Then the events of all of them are told, at one moment of the frame, effect by effect in the
  order in which they began to play. A play that a handler starts advances first in the next frame, whichever effect started it. The same with
  and without the shared simulation.

What Unity and Godot did before the playback object, from the table [run 2026-12-28]. All three engines play with it now, do what the target says, and have no `differs` line left:

| | Unity | Godot | Target |
| --- | --- | --- | --- |
| The effect runs out | Gone, and `finished` one frame later | both in the same frame | same frame (#1) |
| State while the last Signals come | Ending | Ending | Ending (#2) |
| Restart by the game | `born` of the new play, then Gone and `finished` of the old one | the same | B2 |
| Stop or Restart in a handler | `finished` in this frame, Gone one frame later; after a Restart behind `born` of the new play | the same | B1, B2 |
| A second Signal that waits when a handler stops or restarts the effect | dropped | dropped | dropped |
| The same when a handler deletes the effect | dropped | still comes | dropped |
| Stop before the first frame after a start | the Signal of On Start never comes | the same | as today |
| Start or Restart in a handler of the same effect | first advance in the next frame | the same | next frame |
| Start or Restart of a second effect that has not had its frame | in the next frame; without the shared simulation in this one | in the next frame | next frame (B4) |
| Delete a second effect that has not told its Signals | they do not come; `gone:owner` in the next frame | they come; `gone:owner` in the next frame | B3: dropped |
| An error while it plays | the error, Gone, `finished` | Gone, the error, `finished` | B1 |
| The answer to a call in a handler of a Signal, an error or the end | Ok | Ok | Ok (#7; handlers of script actions are not in the table) |

Without the shared simulation, Unity told the Signals of one effect before the next one advances. B4 took that away, and the switch is gone in Unity and Unreal. Unreal plays the table with the advance in the frame and on a task, with the same result.

**For the release notes when it lands, Unity:** the setting Shared Simulation is gone. Every effect now shares World Fields and points, and
counts in the budget. An effect that must not feel a wind reads no Field, or reads one with another tag. `Finished` comes in the frame in
which the effect ends, one earlier than before. The `Error` event of a play that cannot begin comes with the next frame, not inside `Play`;
the answer of `Play` and `LastError` say it at once. `HostEventReceived` comes with the frame too, and when an effect is stopped its
instances are not told one by one. A script action may restart its effect and send Signals.
With the runtime debugger attached, Signals and end requests that a handler sends to that effect answer `Busy`.
A shader with the tag `DisableBatching` is no longer drawn with instancing in the cases in which Unity spells the value of the tag `true`.

**For the release notes when it lands:** after an error the effect time stays at the last value; it was 0 in Unity and Godot. The event of a Signal can still be read after a Restart in
its handler. When a handler destroys an effect, the Signals of the project that this effect has sent go with it; before, they came without a sender. The page
[Signals and lifecycle](../site/signals-and-lifecycle.md) then says in English and Japanese that nothing of a play comes after `finished`, and
that a Restart tells the end of the old play first.

### 2.5 Checks of recorded and selected frames

Gone, from the plugins and from Core (decided 2026-12-26; step 2 of §4 is done). They recorded a GPU frame again and compared it; no playback, no editor and no converter used them.

### 2.6 Smaller

- **Unity's mirror of the C ABI** (about 2,800 of its 5,800 lines are plain declarations): generate it from the headers. Low danger; the size checks exist.
- **Buffer layouts:** the sprite, model and decal rows get one description, as the particle record has: §2.9.

### 2.7 Taken already

| Part | Taken |
| --- | --- |
| Constant block of material parameters; vertex step of a Vertex Animation | #574 |
| Render target slots; then the decisions, numbers and order of post process passes | #556 |
| Light of a lit fluid: constants and grid size, and what fills the grid as a list (`gpu_work::addFluid3DLight`) | #349, #574 |
| Picture of a Procedural Texture: one band of lines a list (`gpu_work::addProceduralBand`) | #574 |
| Fake lights: the numbers of all passes; the compute passes are on the list (§3.5) | #150, #574 |
| Fluids: constants of the draw, read-back of the coarse grid; the order of the frame waits for the trial | #574 |
| Boxes and culling | #571 |
| Strips of CPU ribbons: §2.8, all three plugins | #574 |
| Value of a wired material input (`ribbon_adapter::readInputValue`): CPU ribbons, models and metaballs of Unreal; in Unity (`libera_render_input_read`) ribbons, CPU and GPU models; in Godot ribbons | #574 |
| Vertices of a Procedural Model for the engine: axes, units, pivot, winding, tangent sign, box, what changed (`procedural_adapter::ModelWriter`): Unreal and Godot; Unity through `libera_procedural_model_write` | #394, #574 |

### 2.8 Strips of CPU ribbons

Core made the points, the topology and the strips before. What the three plugins still decided and computed is one place now, `LbRibbonStrip.h` and `LbRibbonHostUpdate.h`:

| Part | Core | The plugin gives |
| --- | --- | --- |
| Camera in the ribbon's space | `cameraFromHost` | its camera, or that there is none, and the axes and the origin of the space |
| Whether a strip is built, the last one stays or nothing is drawn | `stripBuild` | off, camera, unseen |
| Groups of views with an instance of their own | `stripGroups` | the number of views and of LOD Fade values |
| Everything that an update reads: values, particles, their values, broken links, surface edges | `updateFromHost`, also behind `libera_ribbon_adapter_update` | the host, the scope and the quality |
| Whether the topology runs on compute; the one message when it does not | `wantsTopologyCompute`, `Geometry::takeFallback` | the executor, its log |
| Vertices: frame, exact and clamped colour, row of the values, box | `readStrip` | its vertex format |
| Value rows of the particles as float4 | `valueRowTexels`, `packValueRows` | its buffer or texture |

Two rules hold for every engine: a ribbon that faces the camera draws nothing while there is no camera, also when it was out of view before; and without a camera its Render Graph reads a camera at zero that looks along -Z.
Unreal read the direction -X of the host there until #574.

Unity asks through the C interface: `libera_ribbon_adapter_camera`, `_decide_strip`, `_strip_info`, `_write_strip` (straight into the vertices of the mesh, by stride and offsets), `_wants_topology_compute` and `_take_fallback`. An own engine in C can use the same functions.
A strip without surface normals has the normal 0, 0, 1 and no frame is computed: Godot asks for normals only when the material reads them.

*Stays:* mesh or primitive, materials and textures, finding the cameras, upload. Unreal keeps its two textures of value rows, which it shares with sprites. Unity (buffer) and Godot (texture) keep the memory of their table of rows.

### 2.9 The rows of an instance, and the box of a decal

*Today:* `GpuSpriteInstances.lsl` and `GpuModelInstances.lsl` write an instance, and shaders and code of all three engines read it. Everyone writes the numbers
(`index * 4u + 3u`, `64`) by hand. Each engine also makes a decal's box from the row of its Render Graph, once for CPU and once for GPU particles.

**An instance is 64 bytes, four rows of 16.** They get their names in `Editor/Assets/Gpu/Layout.json`, beside the particle record, and
`Tools/Write-GpuLayout.py` writes them for Core, the shader modules and the engines. The bytes do not change.

| Row | Name | Holds |
| ---: | --- | --- |
| 0 to 2 | `Transform0` to `Transform2` | the affine rows, model to host: a column vector is multiplied from the right, the translation is in w. All zero: draw nothing |
| 3 | `Color` | the colour of the Render Graph (sprite channels 0 to 3) |

A sprite has a second buffer with four rows an instance:

| Row | Name | Channels |
| ---: | --- | --- |
| 0 | `RectCurrent` | 4 to 7 |
| 1 | `RectNext` | 8 to 11 |
| 2 | `Flipbook`: blend, frame position, frame count, phase | 12 to 15 |
| 3 | `Particle`: age, normalized age, lifetime, random | 16 to 19 |

- The check of the generator that finds copies of the particle record looks for these numbers too, so a new hand-written one fails the test.
- Godot's MultiMesh has the same 64 bytes by its own rule (transform, then custom data). A compile-time check there says so.
- A decal has no instance row. It is an object of the engine, made from the Render Graph's row on the CPU.

**A decal's box is made in Core**, for CPU and GPU particles: `decal::box` for one row (`LbDecalBox.h`), and in C `libera_decal_boxes` for all rows of a
renderer. In: the row and the six slots. Out, in effect space: the box (a row-major 3 x 4 matrix whose columns are the axes times
the size, then the centre) and the colour. A box without a volume (below 1e-12 m³) or with a number that is not finite gives no decal. The engine keeps
its own part: effect space to host, and placing the decal.

- Unity makes one call a renderer. Today it reads the row through a delegate for each decal; that goes away.
- What changes: Godot measured the volume in the host's space and Unity only the depth and the length. So a box without a width places nothing in Unity any more, as
  in the other two.

Order: decals first, in Core and the three engines, then the rows, one engine at a time. The proof is the same picture.

## 3. Where the plugins differ today

Found while reading. None of them was run. Each needs a look before it is called a defect.

| What | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| A fixed spawn rate asks for more than the capacity | Core's rule: remainder is kept ([gpu-children.md](gpu-children.md) §8.5) | Core's | Core's; before #574 it became 0 |
| Remainder of the spawn rate | Core's, one `double` | Core's; before #574 one `float` for the fixed and one `double` for the changing rate | Core's |
| Stopped by its quality tier | Core's: reset | Core's, event spawning too | Core's |
| Batches of GPU steps with simulation textures or World Fields | yes, with equal textures | yes, with equal textures (Core's order in all three) | yes, with equal textures |
| Sprite batches: projection in the key, split at 1 km, a material value that changes in every frame, who may join | Core's ([draw-batching.md](draw-batching.md) §5a) | Core's | Core's |
| Frame blend, sort resolution and sort box in the key of a sprite batch | in the key since #574; before, two draws that differ only there were one batch, with the settings of the first (no wrong picture was seen) | in the key | in the key |
| Rule of a LOD transition | Core's | Core's (`libera_lod_*`, through `NativeLod`); before, it was written again in C# | Core's |
| Active fluids | no limit found | no limit found | 16 (2D), 8 and 512 MiB (3D) |
| Longest answer of the editor when it is found | 4096 bytes | 4096 bytes | 8192 bytes; an answer without a certificate is refused |

### 3.1 The trial of the list

One feature, one engine: the **sort in Unreal**. It is small, and its tests are exact. The old code stood beside it until the comparison was done and is gone; only the list landed.

- First the smallest program: a generated struct and a shader found without its class, compiled in 5.8 and 5.9, also in a cooked shipping build.
- Then the same results, the same number of graph passes and shared groups, with 1 and 100 systems.
- Then times, old and new in turn, with 1, 100 and 500 systems.

**Result (2026-12-27): it succeeded.** The list is built further, feature by feature (§4).

- It compiles and links in Unreal 5.8 and 5.9, for the editor, a game and Shipping. Packaged Development and Shipping games of both versions sort their GPU particles.
- The order of the particles equals the reference in all six cases of the exact test, Cells and Buckets among them, before and after.
- Graph passes and dispatches a frame are the same: 38 passes for one system; 273 passes and 3,900 dispatches for 100 systems; 1,170 and 18,374 for 500.
- Times, Unreal 5.9 on a quiet computer, one view of 512 x 512, systems of 256 sorted particles, milliseconds a frame. "New - old" is the mean of 10 pairs of rounds with its 95 % interval.

| Systems | Value | Old | New | New - old |
| ---: | --- | ---: | ---: | ---: |
| 1 | whole frame | 1.990 | 1.990 | 0.000 ± 0.031 |
| 1 | GPU at work | 0.476 | 0.477 | 0.000 ± 0.001 |
| 100 | whole frame | 6.520 | 6.409 | -0.111 ± 0.093 |
| 100 | render thread | 5.019 | 4.914 | -0.105 ± 0.084 |
| 100 | GPU at work | 1.162 | 1.161 | -0.001 ± 0.001 |
| 500 | whole frame | 27.963 | 27.746 | -0.218 ± 0.166 |
| 500 | render thread | 20.840 | 20.559 | -0.282 ± 0.097 |
| 500 | wait for the GPU at the end of the frame | 2.309 | 2.354 | **+0.045 ± 0.033** |
| 500 | GPU at work | 3.906 | 3.905 | -0.001 ± 0.003 |

One value lost: the wait at the end of the frame with 500 systems. So a second measurement read the time in which the GPU really worked ("GPU at work"), and that is equal. In the second measurement the processor's times
were noisier: its frames differ by -0.245 ± 0.291 (100) and -0.036 ± 0.399 (500), so the small gain of the first one is not confirmed. The wait was longer again with 100 systems (+0.054 ± 0.039). Why it grows while neither the
work of the GPU nor the frame does is not known. Without a view nothing is sorted, and nothing differs beyond the noise.

**Stop rule** (not reached). If the GPU time is worse, or the CPU time is worse by more than the noise, the general list is not built. Then Core gives only the order (kernel, resources, constants, groups),
and each plugin goes on binding by hand.

The questions that were open here for the C ABI are answered in §3.4.

### 3.2 What the sort costs in lines

All lines of a file, with blank lines and comments. "Counted": the code exists. "Estimated": from reading today's code. Without tests.

| Part | Unreal | Unity | Godot | Own engine |
| --- | --- | --- | --- | --- |
| Sort today, by hand | 187 (counted) | 165 (estimated part of a file of 221) | 210 (estimated part of a file of 327), and 25 in the CPU sprites | - |
| Sort in the plugin with the list; Core also turns the camera and the sort plan into the shader's words | 41 (counted) | 30 (estimated) | 35 (estimated) | 15 to 20 (estimated) |
| Executor, once for all features, as far as the sort needs it | 222 (counted) | 120 to 150 (estimated) | 170 to 200 (estimated) | 150 to 250 (estimated) |
| Parameter struct and shader classes | 69, generated (counted) | none | none | none |

Once for all engines: 282 lines in Core and 62 in the shader SDK (counted). So for the sort alone the lines by hand in Unreal grow from 187 to 263. The executor pays from the second or third feature on.

### 3.3 What the executor learns next

**Limit: 500 lines of executor for each plugin and for an own engine**, counted as in §3.2, with everything below. This is an estimate: about twice what the sort needs. A feature that needs a kind of
command that is not in this table adds it here first. "Used today" is a search through the code of the three plugins, not a full reading.

| Step (§4) | Feature | New for the executor | Used today |
| ---: | --- | --- | --- |
| 1 | Sort | buffers of this frame, first contents, direct groups, shared stages | done in Unreal |
| 3 | Sort in Unity and Godot | buffers that are kept between frames and grow | both keep them today |
| 4 | 3D fluid, 2D fluid | 3D and 2D textures to read, write and sample; clear; copy; a group of commands repeated with other constants; read-back with a tag | textures, clear, copy and read-back in the plugins' fluid files |
| 5 | GPU step and pools | kept buffers in chunks; upload of ranges; clear; copy of ranges when a pool grows | clear and copy in the pool files |
| 5 | Topology, metaball surface | indirect groups, and draws whose arguments the GPU wrote | indirect in Unreal for both |
| 5 | Point Sets, Fields, draw boxes (#571) | read-back that arrives some frames late, with a tag that names the effect | in all three |
| 5 | Constraints | clear; the same repeated group as the fluids | clear |
| 6 | Lights from GPU particles | nothing: a clear and direct dispatches. The draws whose arguments they write stay in the plugin (§3.5) | done in all three |

Live instances in Godot (`LiberaFxGodotGpuLive`) are a list too (`addLiveInstances`); the instances and the material parameters take its counts as indirect groups. The read-back *call* stays in the plugin; Core says what is read, and what the words mean.

**On lists in Unreal** (`LbGpuWork.h` and `Core/Source/Gpu/LbGpuWork*.cpp`; the plugin keeps the buffers that live between frames): the sort; the material parameters, instances
and Render Graph of sprites and models; the snapshot and copy of Point Sets; the boxes of draws; the Constraints; the gathers of Fields; the strips between particles with the Render Graph and the surface of ribbons; the metaball surface; the mix of particles between two steps; the reach of instances that is read back for bounds; the fake lights of GPU particles. The step of one
GPU system and of the systems of one pool (`addParticleStep`, `addParticleBatch`): births, clears, rows of instances and groups. When Constraints stand between Spawn and Update, the step comes in two lists,
and what the first one made is an external buffer of the second. A list may bind textures to read (`kLbTexture`), which the caller gives; the executor sets the linear sampler, which clamps, or repeats when the `bindingName` in the shader module ends with `_repeat`. For a volume that a kernel declares and does not use, the caller gives one texel to read and another to write, so no dispatch reads and writes the same texture. Where a system's particles live is decided by
`gpu_pool::ParticlePools` (`LbGpuPool.h`, for Unity `liberafx/GpuPool.h`; rules in [gpu-children.md](gpu-children.md) §8.3): `take` answers with pool, chunk and slot and says whether the engine has to make a chunk or to clear a slot; `release` gives a slot back;
`trim` names the chunks whose buffers go. The engine keeps an array of buffers by chunk number. It allocates only when a chunk is made or goes.
Which systems share a step, and in what order steps, copies and mixes run, is `gpu_batch::StepOrder` (`LbGpuStepOrder.h`, [gpu-children.md](gpu-children.md) §8.2); the plugin reports and runs. All three engines use both.

**On lists in Unity and Godot:** the sort; the Render Graph, instances and material parameters of sprites and models, from the GPU and from the CPU, alone and in batches; the metaball surface; the mix of particles
between two steps; the boxes of draws and ribbons; the reach of CPU instances; Point Set sources and their installs; the constraint solver; particles as sources of
World Fields and Particle Fields; the strips between particles with the Render Graph and the surface of ribbons; the step of one GPU system and of the systems of one pool, with the births that the GPU decides; the fake lights of GPU particles. In Godot the step, the pools and the solver share one compute list: the executor takes an open list and refuses one that brings contents, so the rows of the pools are uploaded before it opens. A clear of a few words is an upload in Unity, which refuses a larger one; read-backs stay with the plugins.

### 3.4 The list in C, in Unity and in Godot

**C ABI** (`liberafx/GpuWork.h`, open to change until the release candidate). One maker (`libera_gpu_work_create`) and one call a frame or camera, `libera_gpu_work_make`: in go the
arrays of everything the engine asks for (`LiberaGpuWorkInputs`: the Render Graphs, the sorts, the instances of sprites and models, their material parameters, metaballs, blends, boxes, reaches and lights, and of a step the systems and pools, Point Set sources, constraint passes, Field sources and topologies), out comes one list for all of them.
A sort, instances and parameters name the graph whose rows they read (`LIBERA_GPU_WORK_ROWS_OF`), instances and parameters their sort by its index; without one the slots are drawn as they are. A later feature is one more array in the inputs. The maker keeps its
memory, so a frame like the one before allocates nothing, in Core and in C#.

- *Names.* Modules, kernels, resources and constants are numbers: the module's from the header, the others by their place in `*.shader.json`. They are only added at the end. The shader SDK writes them for each plugin as
  a source file (`modulePath`); an own engine finds them in the manifest of its shaders.
- *Matrices* are row-major, columns Right, Up, Forward, Position.
- *Repeats and read-backs* are part of the list for the fluids and always empty until they come. An executor refuses a list with something that it does not know; it never leaves it out silently.
- *Life of a list:* until the next call with the same maker, or its release.
- *A buffer that cannot be made* is the engine's error. The list is dropped, the renderer says so and draws nothing new; Core has no state that would have to go back.

**Kept buffers.** What a buffer of the list held before does not matter, so an executor may keep it. `owner` (one renderer for one camera), module and slot name it, and a list has one such buffer for each name. Unity and
Godot keep a set for each renderer: made at the size first asked for, made again at the next power of two when it is too small, freed with the renderer. Contents that a list brings are uploaded for every list.

**Unity.** Dispatches at once (`ComputeShader.Dispatch`), in the callback before a camera draws, where they were before. A `CommandBuffer` would record each small dispatch and play it back in the same call. That is the same place in the built-in pipeline and in URP, so there is one way. All systems of a camera
(#336) share one native call and one list. Buffers are bound when a kernel gets other ones, a constant is set when it differs from the dispatch before. The package's shader itself is used, not a copy for each system.
Direct dispatches do not do for a list that has to run inside a render pass or on the asynchronous queue. There the executor gets a `CommandBuffer` from its caller, as a second target of the same code. Nothing needs it yet, so it is not built.

**Godot.** One compute list on the `RenderingDevice` for each work list. Constants up to 128 bytes are push constants, larger ones a uniform buffer, as the shader SDK declares them. A barrier follows each dispatch whose results the
next step reads, so one after each step, and one where the module changes: each module of a list counts its own steps. A uniform set is kept while its buffers are the same. **Compatibility** has no compute device: no list is asked for, nothing changes there.

### 3.5 Raster passes stay in the plugin

Step 6 was to bring a second kind of list, for raster passes. It does not come (decided 2026-12-28):

- **Blur and distortion** have been materials in the engine's own post process since #526, which users order and weigh there, so there is no pass of ours left to share.
- **The raster passes of the fake lights** would be the only user of such a list, and they differ in each engine: Unity draws the last one twice for the edges of a multisampled picture, Godot runs it once per sample, and Unreal
  has an engine light there instead. The place in the frame, the readable copy of the picture and stereo are the engine's as well.

What is shared is the shader, every number in it, and the compute passes (`addLightRows`; in C `LiberaGpuWorkLights`). They count how many particles live and write the arguments of the draws, so the CPU never knows the number.

**The passes, for an own engine.** The shader is `Core/Shared/Shaders/FakeLight`; `FakeLight.shader.json` declares the inputs and is right where this table is not. Once per camera, before translucent objects, only when the
camera sees a light. n is `step` of `libera_fake_light_next`. No pass writes depth or uses a stencil; a pass without a vertex buffer draws from the vertex number.

| Pass | Target | Blend, cull | Depth test | Reads | Vertices |
| --- | --- | --- | --- | --- | --- |
| Copy | a texture as large as the picture, in its format. An engine that has a readable copy leaves the pass out | none, no cull | always | the picture | 3 |
| Normals | 1/n of the picture, 10 bits a channel | none, no cull | always | scene depth; the engine's normals if it has them | 3 |
| Light | 1/n, half floats, cleared to 0 | One, One; alpha is kept. Cull the faces towards the camera | always | `Lights`, scene depth, the small normals | 240 a light |
| Resolve | the picture | One, One; alpha is kept. No cull | always | the copy, scene depth, the small normals, the sum; the engine's normals | 3 |
| ResolveNear, then ResolveFar | the multisampled picture with its depth, instead of Resolve | as Resolve | greater or equal, then less, against the depth that the pixel shader writes (written for a reversed depth) | as Resolve | 3 each |

ResolveNear and ResolveFar are for an engine that can read only a resolved depth; one that can read the depth per sample runs Resolve once per sample.

| Numbers | Core | C |
| --- | --- | --- |
| n, from the size of the picture | `draw::FakeLightCameras`, `draw::fakeLightStep` | `libera_fake_light_next` |
| `Lights`: two float4 a light, in camera space, lights behind the camera left out; the units per metre belong to each light, not to the pass | `draw::addFakeLights` | `libera_fake_light_rows` |
| How many lights the buffer holds | `draw::fakeLightRoom` | `libera_fake_light_room` |
| Lights of GPU particles behind them, and the arguments of the draws: Light at byte 16, every pass with 3 vertices at byte 32 | `gpu_work::addLightRows` | `LiberaGpuWorkLights` in `libera_gpu_work_make` |
| The constants, the same for all passes | `draw::fakeLightConstants` | `libera_fake_light_constants` |

Without GPU particles the draws are direct, with the counts of the first table. What each engine had to do differently is in [light-renderer.md](light-renderer.md) §7.

## 4. Order

| Step | What | Lines away (Unreal / Unity / Godot) | Danger | C ABI |
| ---: | --- | --- | --- | --- |
| 1 | Trial: sort in Unreal. Done, §3.1 | about 0 | low | no |
| 2 | Delete the checks of recorded frames | 1,300 / 1,100 / 2,500 | low | **yes, before RC** |
| 3 | List and executor in all three, sort first | with 4 to 6: 3,500 / 3,300 / 6,000 | medium | **yes, before RC** |
| 4 | 3D fluid, then 2D fluid | in 3 | medium | uses 3 |
| 5 | GPU step and pools, then topology, Constraints, Point Sets, Fields, draw boxes, metaball surface, one at a time | in 3 | high for the step | uses 3 |
| 6 | The compute passes of the lights. No list of raster passes: §3.5 | 25 / 32 more (the mirror of the C structs) / 41; 130 more in Core with the C ABI | low | uses 3 |
| 7 | Live preview library: discovery, session, asset questions; the socket stays in the engine | 2,500 / 1,800 / 1,500 | low in a game | **yes**, in a library of its own |
| 8 | Batches, LOD, order, after #571 | 1,000 / 900 / 1,900 | medium | **yes, before RC** |
| 9 | Playback object | 1,500 / 1,200 / 1,500 | high | **yes, before RC** |
| 10 | Unity's mirror generated | 0 / 2,800 / 0 | low | no |

Step 7 touches nothing of the others and can run beside them. Every step deletes the old code in all three plugins when it lands.

**What is left, and who does it in batch 16** (2026-12-28; the letters are the agents of the batch).

| Part | Step | Who |
| --- | ---: | --- |
| CPU ribbons and material inputs in Core and Unreal (§2.8) | - | in batch 16 |
| One rule for a spawn rate over the capacity, and the other rows of §3 about the spawn rate | 5 | Core and Unreal in batch 16; Unity and Godot with B2 |
| Live preview library (§2.2) | 7 | E |
| Lights from GPU particles on the list; blur, distortion and raster passes stay in the plugins (§3.5) | 6 | D |
| Unity and Godot: pools, order of the steps, CPU ribbons; then the vertices of a Procedural Model, then live instances in Godot with indirect groups | 5 | B2 |
| One description of the sprite, model and decal rows (§2.6); then Unity's mirror, when the C ABI has settled | 10 | C2, after the fluids |
| Sprite batches: the rows of §3 | 8 | all three engines ask Core. The columns of the table of culling are not in batch 16 |
| Playback object (§2.4): the table of events and expected states, the object in Core, then Godot | 9 | A |
| Playback object: Unreal | 9 | A |
| Playback object: Unity | 9 | B2 |

**Together about 10,000 / 11,000 / 13,000 lines, a fifth to a quarter of each plugin.** A plugin stays large, because components, materials and hand-over to the scene are real engine work.
The larger gain is later: a new compute feature is a shader and Core code, and nothing in a plugin.

**The five best**, by work and lines saved against danger: the GPU list (3 to 6), the live preview library (7), deleting the checks (2), batches and LOD (8), the playback object (9).

## 5. What a person writes for an own engine

Only the first number is counted: `Core/examples/MinimalAdapter/MinimalAdapter.c` has 610 lines that are not blank, and much of that is its log. The others are estimates from the smallest of the three plugins.

| Level, on top of the one before | Today | Goal | Limit |
| --- | ---: | ---: | ---: |
| Play only: load, advance, events | 600 (counted) | 300 | 400 |
| CPU sprites | 1,500 | 400 | 500 |
| GPU particles: an executor and a draw | 5,000 | 900 | 1,200 |
| Fluids | 2,300 | 150 | 250 |
| Live preview | 2,200 | 100 | 150 |

**How CI checks it.** A small example engine in `Core/examples`, one file for each level, C ABI only, no window. Its executor (at most 500 lines, §3.3) writes a log of the commands, which is compared as the logs of
`MinimalAdapter` are. A test counts the lines of each file that are not blank and not a comment, and fails above the limit. Raising a limit is a decision and is written here.

### 5.1 Feature by feature

**Rule (user, 2026-12-26).** An engine connects LIBERA FX one feature at a time: first particles, see them move, then the next feature, each written and checked on its own.
Nothing of a later stage is needed to finish an earlier one.

This is the design. Only the pilot's sort exists. All lines are estimates, for what is added at that stage. Stages 3 to 5 are "GPU particles" in the table above. Stages 2, 6 and 7 have no limit there yet; they get one when the example engine has them.

| Stage | What you see | What the engine writes | Lines | New commands of the executor |
| ---: | --- | --- | ---: | --- |
| 0 | A log: the effect starts, sends events, ends | load, advance, events | 300 | none, there is no executor |
| 1 | CPU sprites move | one quad, instances, a material | 400 | none |
| 2 | CPU models and ribbons | instances of an own mesh; a buffer for the strips that Core builds | 150 | none |
| 3 | GPU particles move | the executor, and a draw of its instance buffer | 700 | kept and one-frame buffers, upload, clear, direct dispatch, barrier |
| 4 | Transparent GPU particles in the right order | nothing but switching it on, if stage 3 is right | 0 to 20 | none |
| 5 | GPU ribbons and metaballs | a draw whose arguments are in a buffer | 100 | indirect groups, copy |
| 6 | Culling by the real box; effects that react to GPU particles | the engine's read-back call | 60 | read-back with a tag |
| 7 | Render Targets and moving textures | textures, one raster pass | 250 | 2D textures, samplers, a pass with our shader |
| 8 | Fluids | the place in the frame, a volume draw | 150 | 3D textures, repeated groups |
| any time after 1 | Live preview: the picture follows the editor | three callbacks (§2.2) | 100 | none |

Four things differ from the first proposal, because of what the code does. CPU models and ribbons need no GPU work, so they come before the executor. The sort needs **no** command that GPU particles
do not need already: its groups are plain numbers. Indirect groups belong to ribbons and metaballs. Live preview depends on none of the GPU stages, and is most useful early.
Open: whether still Procedural Textures can come at stage 1.

### 5.2 Core knows what the engine has

Three parts of this exist already, and there will be no second mechanism beside them:

- The engine definition (`renderers[].features` in the engine's JSON file, [custom-engine.md](../site/custom-engine.md#renderers)) says for each feature `yes`, `limited`, `no` with `then: leftOut`, or `unknown`. The editor warns the author from it.
- `libera_package_read_needs` says at the import what a package needs.
- `libera_spawnable_host_set_renderer` tells a host which entry of `renderers` draws.

What is missing is the running game. Today each plugin leaves the parts out by its own code and with its own message. Accepted by the coordinator on 2026-12-26, to be built before the release candidate:

- The engine gives Core its definition once at the start: the same file, so that the editor and the game cannot disagree. At run time `no`, `unknown` and a feature that is not named all count as missing.
- Core has one table from feature to stage, and from stage to commands. An engine lists features, never commands.
- Core leaves the parts out before it describes a draw or makes a list. A list therefore never holds a command the engine lacks, and an executor that gets an unknown one stops with an error.
- One message for each effect: "Effect 'Fire': the card 'Smoke' is left out, because this engine has no fluids yet (stage 8)." The rest of the effect plays. The three plugins then use it too, and their own code for this goes.

`libera_package_read_needs` has 8 bits for 21 features and names no card. A list in the package replaces it (decided 2026-12-26, agreed with the game needs of #394): the converter writes
one row for each need, with its side (1: from the game, 2: a feature of the engine), the need's name, a detail such as the camera view, and the card's id and name. So a new need requires no new format
and no new function. A package without the list: every game need, and no statement about features. #394 brings the list with side 1; side 2, the message and the features file come from #574.

### 5.3 A check for each stage that needs no test tools

This is the most important part: a wrong binding should be found **at its command**, not in a black picture. The author calls one function. No file, no window and no test framework is needed.

```c
/* The engine's side: record the first commandCount commands of the list on its GPU, wait, and copy one buffer back. */
typedef LiberaResult (LIBERA_INTEROP_CALL *LiberaGpuCheckRun)(void* user, const LiberaGpuWorkList* list,
    uint32_t commandCount, uint32_t resource, void* destination, uint64_t size);

LiberaResult libera_gpu_check(uint32_t stage, LiberaGpuCheckRun run, void* user, LiberaGpuCheckResult* result);
```

`run` is the engine's own executor with a wait and a copy at the end, about 20 lines. `result` says "right", or names the first command whose result differs, its kernel, the buffer, the element, and the two values:

> Sort, command 3 of 29 (Step, j 1, k 4): buffer Keys, element 6 is (0x41200000, 6), expected (0x41100000, 7). The commands before it are right.
> Look at: the barrier after command 2, the constants of command 3.

*How it finds the command.* Core runs the whole list first and compares all buffers that it wrote. When they are right, it is done. Otherwise it runs the list again with fewer commands and halves the
range, which takes about five more runs for 29 commands. Each run starts from fresh buffers.

**The sort is the first check.** Its exact test already runs in all three engines and compares whole orders. Three things have to change:

1. The test compares the final order only. The check needs the contents after **every** command: for 100 slots 29 commands with a table of 1 KB each, for Cells and Buckets 5 commands. That is small enough to ship as data. The kernels' own source makes it, through the step that compiles `.lsl` as C++ for Core's reference (`LslToCpp.cmake`), so nobody writes the kernels a second time. The sort's kernels are not in that step yet.
2. The input must give the same bits on every GPU: positions on a grid of 0.25 and a camera that looks along an axis, as the Cells and Buckets cases have it. The exact cases use a slanted camera, and there only the order is compared.
3. 100 slots, so that the table has 128 entries and two thread groups. One group would hide a wrong group count.

**What a check cannot promise.**

- *A missing barrier can go unnoticed.* A small dispatch is often finished before the next one starts. So the check also has a long case, 65,536 entries and 137 commands, compared at the end only and halved only when it is wrong. "Right" still means "not seen", so the page for own engines also says to switch on the graphics API's validation layer.
- *Bytes after N frames are not equal on every GPU* for a program with sine, power or division. The check of stage 3 uses a program with additions and multiplications by powers of two, which is exact. All other programs need a tolerance and are not part of the check.
- *The draw is not covered.* Stages 1, 2 and 7 can compare what goes into the instance buffer and the constants, but the picture stays for the eye. Each of these stages has one effect with a drawing of what it must look like.

Nothing of this is built before the trial of §3.1 is decided. If the general list is not built, the check stays possible, with the plugin's own dispatches in place of the list.

### 5.4 The example engine grows in the same stages

The example of "How CI checks it" has one file for each stage. CI builds it nine times, each time with the files up to one stage only, and then:
runs the check of that stage; plays one effect that needs more, and expects the message of §5.2 and the rest of the effect in the log; and counts the lines.
So CI tests that a stage works without the later ones. It has no GPU, so its executor runs the kernels as the C++ of §5.3, and a second run with mistakes made on purpose (a binding swapped, a dispatch left out) must name that command.
A missing barrier cannot be tried there, as a CPU runs the commands in order.

## 6. Rule for new features

In the design-decisions skill as well:

> **New features are written once, in Core (#574).** Core holds every rule, number, order and state: what is made, when, in which order, with which constants. A plugin contains only what
> no other engine could use: hand-over to the scene, engine materials and assets, the engine's cameras and lights, its component and its editor. GPU work is a shader in the shader SDK plus commands
> from Core; a plugin gets no new binding code for it. One call a frame serves all effects, with plain arrays. If the same `if` or the same number would stand in two plugins, it belongs in Core.
> A feature that adds more than about 100 lines to each plugin says why in its design.
