# Shared plugin code (#574)

Status: plan, 2026-12-26. The order of the moves, the rule and limits of §5 and §6 and the trial of §3.1 are accepted; nothing is moved or measured yet.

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
- 2,400 lines are checks and test hooks, plus most of `LiberaFxGodotGpuSpatial.cpp` (680).
- Files for CPU sprites on the GPU, the views of a place and material files have no counterpart of that size elsewhere.

**Why running the GPU work is so large, and is the VM in there?** No hand-written VM is in the plugins. The interpreter is one generated shader. The size comes from
making and binding buffers for each feature, from the order of the passes, from pools and batches, and from the checks of recorded frames.

## 2. What Core should take over

The rule of culling in Core (#571) holds everywhere: one call a frame for all effects of a world, plain arrays in and out, the result is a snapshot, and
one struct for C++ and C with `structSize`.

### 2.1 GPU work: one list, one executor

*Core has:* the sort plan, the plan of a fluid substep (`LiberaFluidDispatch`), fluid constants, spawn threads (`gpu_batch::assignSpawnThreads`).

*Proposed:* Core returns the GPU work of a frame as a list, and each plugin has **one** executor for all features.

- **Resources** by index: size, format, and how long they live (kept, this frame, given by the engine).
- **Commands:** upload; clear; copy with offsets; dispatch (kernel, bindings, constants, groups direct or indirect); read back with a tag; repeat a group with other
  constants for each round (one fluid substep has up to 144 passes, a frame up to 64 substeps).
- Each binding says read or write. Each dispatch has a **stage**, so that small systems still share passes ([gpu-small-systems.md](gpu-small-systems.md)).
- Core decides every condition before it makes the list. A list has no "if".
- The passes of a camera are a second list, made by a pure function on any thread. A pass names its shader pass; blend, cull and depth stay in `*.shader.json`.

*The state behind it moves too:* spawn count, remainder, cursor, burst, pool chunks and slots, groups that step together, the instance rows.

| Fits | Fits partly | Does not fit |
| --- | --- | --- |
| step, sort, topology, Constraints, Point Sets, gather and reduce of Fields, metaball surface, draw boxes, fluid steps, light grid, spray | fake lights, blur, distortion, fluid volume: the passes fit; the place in the frame, multisampling, stereo and a readable copy of the picture stay in the plugin | draws through engine materials (sprites, models, ribbons, decals), asset textures, the read-back call, the engine's main light |

*Stays in the plugin:* the executor (about 400 to 600 lines), making buffers, hand-over to the scene. In Unreal the shader SDK generates parameter structs and shader classes; the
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

*Stays:* the asset search, thumbnails, moving the previewed object.
*Lines away:* 3,000 Unreal, 1,900 Unity, 1,500 Godot (from the sizes of discovery, session and matching, less what searches assets).
*Speed:* none in a game. *Danger:* low for games; medium for safety, because the checks of the user, the program and the certificate move, so they move first with their tests.
*Proof:* the preview tests of the three engines, and one test of the library alone against the real editor.

### 2.3 Choice of draws: batches, LOD, order

*Core has:* the rule of a LOD transition and its tracker (`LbDrawLevels.h`), draw order keys, visibility.

*Proposed:* the table of culling (#571) gets two more columns, LOD answer and batch. In: for each draw its keys (chain, material values as one number from the engine, order, view, basis,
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

### 2.5 Checks of recorded and selected frames

Code that records a GPU frame again and compares it. No playback uses it. In Unreal its branches sit in the normal dispatch, and the native library exports entries for it (`LbInteropGpuVerification.cpp`), which no public C header names.
*Lines away:* 1,300 Unreal, 1,100 Unity, 2,500 Godot.
*Danger:* low for pictures. **Decided 2026-12-26:** it goes, from the plugins and from Core, before the RC. Neither the editor nor the converter calls it, only the plugins and
their tests. [engine-differences](../site/engine-differences.md) names "the debugger's recorded and selected frames"; that sentence goes with it.

### 2.6 Smaller

- **Unity's mirror of the C ABI** (about 2,800 of its 5,800 lines are plain declarations): generate it from the headers. Low danger; the size checks exist.
- **Buffer layouts:** the sprite, model and decal rows get one description in the shader SDK, as the particle record has.

### 2.7 Taken already

| Part | Taken |
| --- | --- |
| Constant block of material parameters; vertex step of a Vertex Animation | #574 |
| Render target slots; then the decisions, numbers and order of post process passes | #556 |
| Light of a lit fluid | #349 |
| Fake lights; the passes stay as they are until step 6 of §4 | #150 |
| Fluids: constants of the draw, read-back of the coarse grid; the order of the frame waits for the trial | #574 |
| Boxes and culling | #571 |

## 3. Where the plugins differ today

Found while reading. None of them was run. Each needs a look before it is called a defect.

| What | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| A fixed spawn rate asks for more than the capacity | remainder becomes 0 (`LiberaGpuEffectRuntime.cpp`) | remainder is kept (`LiberaGpuParticleRuntime.cs`) | becomes 0 (`LiberaFxGodotGpuResources.cpp`) |
| Remainder of the spawn rate | one `double` | one `float` for the fixed and one `double` for the changing rate | one `double` |
| Stopped by its quality tier | spawn total of the Constraints is not reset in `HoldStopped` | reset, event spawning too | reset |
| A step of no time without a burst | recorded | recorded | skipped |
| Batches of GPU steps with simulation textures or World Fields | yes, with equal textures | no | yes, with equal textures |
| Projection in the key of a sprite batch | 4 values | 2 values | 4 values |
| Rule of a LOD transition | Core's | written again in C# (`LiberaFxLodViews.cs`) | Core's |
| Active fluids | no limit found | no limit found | 16 (2D), 8 and 512 MiB (3D) |
| Longest answer of the editor when it is found | 4096 bytes | 4096 bytes | 8192 bytes; an answer without a certificate is refused |

### 3.1 The trial of the list

One feature, one engine: the **sort in Unreal**. It is small, and its tests are exact. Today's code stays beside it, behind a switch for tests, until the comparison is done; one path lands.

- First the smallest program: a generated struct and a shader found without its class, compiled in 5.8 and 5.9, also in a cooked shipping build.
- Then the same results, the same number of graph passes and shared groups, with 1 and 100 systems.
- Then times, old and new in turn, with 1, 100 and 500 systems.

**Stop rule.** If the GPU time is worse, or the CPU time is worse by more than the noise, the general list is not built. Then Core gives only the order (kernel, resources, constants, groups),
and each plugin goes on binding by hand.

**Open before the list becomes public C ABI:** who names the kernels (a number from the manifest needs a rule for old plugins), how a plugin says "I could not make this buffer",
one convention for matrices, and how long a list may live. Proposed: a list is one block of memory without pointers into Core, valid until the next frame.

## 4. Order

| Step | What | Lines away (Unreal / Unity / Godot) | Danger | C ABI |
| ---: | --- | --- | --- | --- |
| 1 | Trial: sort in Unreal | about 0 | low | no |
| 2 | Delete the checks of recorded frames | 1,300 / 1,100 / 2,500 | low | **yes, before RC** |
| 3 | List and executor in all three, sort first | with 4 to 6: 3,500 / 3,300 / 6,000 | medium | **yes, before RC** |
| 4 | 3D fluid, then 2D fluid | in 3 | medium | uses 3 |
| 5 | GPU step and pools, then topology, Constraints, Point Sets, Fields, draw boxes, metaball surface, one at a time | in 3 | high for the step | uses 3 |
| 6 | Passes with our shaders: lights and blur together | in 3 | medium | uses 3 |
| 7 | Live preview library: discovery, session, asset questions | 3,000 / 1,900 / 1,500 | low in a game | **yes**, in a library of its own |
| 8 | Batches, LOD, order, after #571 | 1,000 / 900 / 1,900 | medium | **yes, before RC** |
| 9 | Playback object | 1,500 / 1,200 / 1,500 | high | **yes, before RC** |
| 10 | Unity's mirror generated | 0 / 2,800 / 0 | low | no |

Step 7 touches nothing of the others and can run beside them. Every step deletes the old code in all three plugins when it lands.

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

**How CI checks it.** A small example engine in `Core/examples`, one file for each level, C ABI only, no window. Its executor writes a log of the commands, which is compared as the logs of
`MinimalAdapter` are. A test counts the lines of each file that are not blank and not a comment, and fails above the limit. Raising a limit is a decision and is written here.

## 6. Rule for new features

In the design-decisions skill as well:

> **New features are written once, in Core (#574).** Core holds every rule, number, order and state: what is made, when, in which order, with which constants. A plugin contains only what
> no other engine could use: hand-over to the scene, engine materials and assets, the engine's cameras and lights, its component and its editor. GPU work is a shader in the shader SDK plus commands
> from Core; a plugin gets no new binding code for it. One call a frame serves all effects, with plain arrays. If the same `if` or the same number would stand in two plugins, it belongs in Core.
> A feature that adds more than about 100 lines to each plugin says why in its design.
