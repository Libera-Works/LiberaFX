# Post process: effects give values, materials change the screen (#526)

Status: design of 2026-12-25, after a trial in all three engines (§7). The recommendations of §6 are decided (by recommendation, 2026-12-25). It replaces the design of 2026-12-10 (#112).
Built in the six requests of §8. More values and many points for the radial blur (#556): §10.

Decided by the user:

- An effect never touches the screen. It gives **values** (Output Properties) and draws into **buffers** (Distortion).
- A **LIBERA Post Process Controller** takes the values of all playing effects and drives the materials. A game switches off,
  weakens and chooses there.
- The plugin owns the buffers: it makes them, binds them and frees them.
- What changes the screen is **one material for each change**, written once (`.lsl`), generated for each engine, and run by the
  **engine's own post process**. Its place (depth of field, tone mapping) and order are set on the engine's own asset, and
  nowhere in an effect or a project setting.
- This is in before the release candidate.

```
effect ── Output Properties ──► Core: merge for each camera ──► Controller ──► parameters ─┐
effect ── draws into a buffer ─► the plugin's texture of this camera ──────────────────────┤
                                                                                           ▼
                                      the engine's post process:  … ► material ► material ► … 
```

## 1. What cannot change after the release candidate

| What | Where |
| --- | --- |
| Names, types and meaning of the output values | §2 |
| How several effects are combined | §3 |
| The numbers of the modules and the C functions | §3.2 |
| The Controller's class and its public names | §4 |
| Names of the parameters and buffers in a material | §4.2 |
| Which assets a plugin ships, their paths and what a game puts where | §5 |
| What a package holds: ordinary Output Properties, and no `consumer` in a slot | §2.3, §9.2 |

Free to add later without breaking anything: more modules, more parameters of a module (0 = no change), modules of a project,
choosing effects by Game Tag.

## 2. The values

### 2.1 Modules

A module is one change of the screen: one shader, one material. All are in one table, `Core/Shared/PostProcess/Modules.json`
(number, name, parameters, type, range, how they combine). Core, the compiler, the editor's list of names and the plugins are
generated from it or read it.

| No. | Module | Output Property | Type | Combines by | Range |
| --- | --- | --- | --- | --- | --- |
| 1 | Distortion | none: its values are in the buffer **Distortion** | | the slot's blend | |
| 2 | Radial Blur | `PostProcess.RadialBlur.Strength` | Float | max | 0 to 1 |
| | | `PostProcess.RadialBlur.Center` | World Position | average, weighted by strength | |
| 3 | Chromatic Aberration | `PostProcess.ChromaticAberration.Strength` | Float | max | 0 to 0.05 of the screen's width |
| 4 | Negative | `PostProcess.Negative.Strength` | Float | max | 0 to 1 |
| 5 | Vignette | `PostProcess.Vignette.Strength` | Float | max | 0 to 1 |
| 6 | Flash | `PostProcess.Flash.Color` | Color (linear; RGB × A is added) | sum | 0 to 64 |

- 0 always means "no change", so weakening is a multiplication.
- **A place is a place in the world.** The centre of the blur is a World Position. Core projects it for each camera, so it is right
  in a split screen and in an orthographic view. Without this property the centre is the origin of the effect. Behind the camera
  it is the middle of the screen, as today. A later value at a place uses the same type.
- Distortion has no value: the material that draws into the buffer already has a strength, and a second one would change the
  distortion of all other effects too. (It was parameter 15 of the node.)

### 2.2 Values about the whole effect

All are optional and stand once in an effect.

| Output Property | Type | Without it | Meaning |
| --- | --- | --- | --- |
| `PostProcess.Weight` | Float | 1 | multiplies every value of the effect |
| `PostProcess.FalloffStart`, `PostProcess.FalloffEnd` | Float | 0, 0 (off) | metres from the camera: full until Start, nothing from End on |
| `PostProcess.FadeOffScreen` | Bool | false | nothing while the effect's origin is outside the view |
| `PostProcess.Priority` | Float | 0 | whole number, larger = more important |
| `PostProcess.Override` | Bool | false | replaces effects of lower priority |

Distance and view belong to a camera, and an effect does not know the cameras. That is why these are values that Core works out,
and not nodes in the graph.

### 2.3 In the editor and in the package

- An author uses the ordinary **Output Property** node. Its Name offers the list of §2.1 and §2.2; choosing one sets the Type.
  Add Node finds the same entries by name ("Radial Blur" gives an Output Property with that name).
- An effect inside an **Effect node** hands these values out as pins of the node, like its other Output Properties. The outer effect
  decides what becomes of them.
- The beginning `PostProcess.` is reserved. A name that is not in the table, or a wrong type, is an error when the effect is built.
  So a later version can add names without meeting one that somebody already uses.
- A package holds them as ordinary Output Properties. The game can read them with the ordinary getter. They raise no
  "changed" event: they change in every frame.
- A game that wants something of its own needs no module: any other Output Property, the getter and its own material.

## 3. Several effects at once

### 3.1 The rule

The rule of 2026-12-10 stays and moves from "all 16 numbers" to "each module":

1. weight = `Weight` × distance × view.
2. Each module is merged by itself, and only effects that give it a value take part. Effects with Override count at the highest priority that has one;
   they are averaged by weight and replace everything below.
3. Effects without Override at that priority or above are added by the rule in the table (sum, max, average).
4. The result is cut to its range and multiplied by the Controller's weights (§3.2). A module whose result is 0 is **off**: its
   material does not run.

### 3.2 Core and C ABI

`liberafx::post_process::merge` stays the only place with the rule. The block of 16 floats goes; it is replaced by one entry for
each module:

```c
typedef struct LiberaPostProcessModule {   /* 48 bytes */
    uint32_t module; int32_t priority; uint32_t mode; float weight;
    float values[8];                       /* in the table's order; a World Position is already screen UV, V down */
} LiberaPostProcessModule;

libera_spawnable_host_post_process_modules(host, cameraToWorld, projection, entries, capacity, &count);
libera_post_process_merge_modules(entries, count, weights, weightCount, merged, capacity, &mergedCount);   /* only modules that are on */
```

`weights` are the Controller's, for each module at its number - 1, already multiplied by its overall weight. The merge multiplies the
**result** by them: half a weight is half of what a player would see, also where the result was cut to its range.
Numbers of modules are never given twice. An engine that does not know a number skips it.

## 4. The Controller

### 4.1 Names

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| What a user places | actor `ALiberaPostProcessController` | component `LiberaFxPostProcessController` | node `LiberaPostProcessController` |
| Everything on or off | `bPostProcessEnabled` | `enabled` | `enabled` |
| Everything weaker | `Weight` | `Weight` | `weight` |
| One module weaker or off | `SetModuleWeight(Module, Weight)` | `SetModuleWeight(module, weight)` | `set_module_weight(module, weight)` |
| What a camera gets now | `GetModuleValues` | `TryGetModuleValues` | `get_module_values` |

- One Controller for each world. **Without one, no effect changes the screen.** A second one does nothing and says so once in the log.
- When an effect that gives such values, or draws into the buffer Distortion, plays in a world without a Controller, the log says so
  **once**, with what to place. The inspector of the effect says the same in Unity, where the plugin knows the names without playing it.
- The weights also hold for Distortion: they become its material's strength.
- Weights of modules are shown in the inspector as one slider for each module of the table.
- The Controller has no place and no order: these are on the engine's asset.

### 4.2 What a material can read

The names follow one rule from module and parameter. A material of the game that has one of them gets the value too.

| | Unreal (parameter) | Unity (global of the camera) | Godot (uniform) |
| --- | --- | --- | --- |
| Buffer Distortion | `LiberaDistortion` | `_LiberaDistortion` | `libera_distortion` |
| Strength of the distortion | `LiberaDistortionStrength` | `_LiberaDistortionStrength` | `libera_distortion_strength` |
| Radial Blur, Strength | `LiberaRadialBlurStrength` | `_LiberaRadialBlurStrength` | `libera_radial_blur_strength` |
| … and so on | `Libera<Module><Parameter>` | `_Libera<Module><Parameter>` | `libera_<module>_<parameter>` |

- **Buffers are read with 0 to 1 over the view**, whatever the size of the scaled screen. So the same material works before and after
  an upscaler and in each part of a split screen. V grows down; the generated code turns it where the engine needs that.
- An empty buffer reads as 0.
- Values are of this camera and this frame. They are never written into an asset on disk.

## 5. What a user sees and does

The shipped order is the one of today's pass, and its place too: after transparent objects, before depth of field, bloom and tone
mapping. The order is Distortion, Radial Blur, Chromatic Aberration, Negative, Vignette, Flash.

### 5.1 Unreal

Shipped in the plugin's content, folder `PostProcess`: for each module a material `M_Libera<Module>` (domain Post Process, one
Custom node with the generated `.ush`) and an instance `MI_Libera<Module>`. A script writes them with the oldest supported Unreal,
as the other shipped assets.

1. Place **LIBERA Post Process Controller** in the level. Its list **Materials** holds the six instances. Done.
2. To change a place or an order: duplicate an instance into the project, set **Blendable Location** and **Blendable Priority** on it, and put it in the list.
3. To treat it like any other post process material: put the instance into a **Post Process Volume** instead. The Controller still gives
   it its values, and does not add the same material a second time.

The Controller gives a material to a view only while its module is on. It does so where the view is set up, after the volumes
are blended (`ISceneViewExtension::SetupView`), through the engine's own `OverrideBlendableSettings`; the view then has its own material
instance, which gets this view's values and buffer. The buffer is a render target for each view, filled before the engine's
first post process pass.

While the editor compiles a material of the post process, Unreal draws its own default one over the whole screen. So the Controller asks for
the shaders when the level opens, and gives a material to a view only when they are there (#518). A material that does not compile is given, so
that its author sees it. An instance in a Post Process Volume is the engine's to draw: the Controller cannot hold that one back.

### 5.2 Unity

Shipped in `Runtime/PostProcess`: for each module `Libera<Module>.shader` and `Libera<Module>.mat`. They are files in the repository.

1. On the Universal Renderer asset choose **LIBERA FX → Add Post Process** (a button of the Controller does the same). It adds
   **Libera Fx Post Process Feature** (it draws the buffers and sets the values of the camera) and one
   **Libera Fx Screen Material Feature** for each module.
2. Place **Libera Fx Post Process Controller** in the scene. Done.
3. To change an order: drag the feature in the renderer's list. To change a place: set its **Injection Point**.

`Libera Fx Screen Material Feature` is URP's own `FullScreenPassRendererFeature` with one addition: it adds no pass while its module is off.
URP's own feature with our material works too, and then always costs its pass.

Built-in pipeline: the component **Libera Fx Screen Material** on the camera, one for each material (`OnRenderImage`). The order is the
order of the components, so a material stands before or behind the game's own tone mapping (tried, §7).

### 5.3 Godot

Shipped in the addon, folder `shaders/post_process`: for each module a canvas shader. They are files in the repository.

1. Place **LiberaPostProcessController** in the scene. A camera without a Compositor (its own or the one of the WorldEnvironment) then gets one
   with all modules in the shipped order while something needs it. Done.
2. To set a place or an order: press **Add LIBERA passes** on the Controller. It adds `LiberaPostProcessEffect` first (it draws
   the buffers) and one **LiberaScreenEffect** for each module to the Compositor of the scene, and makes one where there is none. A game that
   makes its Compositor in code calls `LiberaPostProcessController.add_passes(compositor)`. A Compositor with effects of the game and none of
   these entries stays as it is, and the log says once what to press.
3. To change an order: move the entry in the Compositor's list. To change the place: its `effect_callback_type`, as for every CompositorEffect.
4. After tone mapping: place a **LiberaScreenRect** (a Control that fills its viewport) with the module in a CanvasLayer, and remove the module's entry
   from the Compositor, if you made that. The order is the order in the tree. Its material can be one of the game that reads the same names.

The buffers are named textures of the viewport's own render buffers (`RenderSceneBuffersRD.create_texture("LiberaFX", "Distortion")`): the
engine keeps them apart for each viewport and frees them when the size changes.
For a canvas material the plugin copies the buffer into a texture that it keeps as long as the viewport lives: the named buffer is freed at a
change of size, and a material that still held it drew nothing (seen in the trial).

### 5.4 Preview

The Live Preview of each plugin has a Controller with the shipped materials. An author sees the effect as a game with the
defaults shows it. In Unity and Godot the preview plays in the open scene: a Controller of the scene comes first there. In Unity the renderer needs the features of §5.2.

## 6. Decided by recommendation on 2026-12-25

### 6.1 The node Post Process Screen goes

It went in the last request before the release candidate, in one step with the block of 16 numbers, the composite shader and the
`consumer` of a slot. Keeping it means two ways to say the same thing, one of which a game cannot move.

- **HitFlash** is written again by its generator with Output Properties and must look as before (compared with its old pictures).
- **Projects made with a preview version** show the node as an unknown node and keep all its data. The documentation has one table
  "old input → new name". As before, there is no reader for old formats before the first release.
- **The frozen HitFlash in `Tests/PastAssets`** was converted once in request 6 (`past-assets.md`), after old and new pictures side by side.
- Several Screens in one effect, each with its own distance, become one set of values for each effect. No bundled sample uses more than one.

### 6.2 Exposure, contrast, saturation, tint and bloom go to the game

Each engine has them, a game has already set them up, and a second place that changes them works against the first. An effect that wants
to change them gives an ordinary Output Property (for example `Saturation`), and the game puts it on its own volume or environment. This also
removes the code that today changes the bloom of a camera behind the game's back.

Vignette stays as a module: HitFlash needs it, its cost is one read, and it is part of a hit.

### 6.3 Flash and Negative need the exposure

Unreal gives a material before tone mapping the light of the scene, not the light after exposure. A flash of 3 is then strong in a dark room and
nothing under the sun. The generated Unreal code of these two divides the flash by the exposure and takes the negative of the exposed light; the
other modules only move or scale colours and need nothing. Today Unreal adds the flash in its own colour grading, so its picture will change a
little and come nearer to the other two.

Negative is `max(0, 1 − colour)`, mixed by the strength. Before tone mapping everything brighter than 1 becomes black; behind it, it is the negative
of the picture that a player sees.

## 7. The trial

A throwaway build of Distortion as a material of its own, 2026-12-25. Two views side by side; magenta lines are "another effect of
the game". Straight lines: Distortion ran before them. Bent lines: after them.

| | Unreal 5.9 | Unity 6.3, URP | Godot 4.8, Forward+ |
| --- | --- | --- | --- |
| Reads the buffer of this frame and this view | yes | yes | yes |
| Two places | before depth of field, after tone mapping | before and after URP's post process | Compositor, and a canvas after tone mapping |
| Order at one place | priority, both ways | list order, both ways | list order, both ways |
| At the place of today, against today's pass | same (noise of up to 12 of 255 in the black part only) | no pixel differs by more than 8 of 255 | no pixel differs by more than 8 of 255 |
| Scene drawn at 50 % | right at both places | right at both places | right at both places |
| Given by the plugin, not by a volume | yes, same picture | | |

At 50 % Unity and Godot equal today's pass too. In Unreal that pair was compared by eye only: its temporal upscaler gives slightly
different edges in the whole picture from one run to the next.

**Unity's built-in pipeline and Godot's Mobile renderer** (tried later the same day, two views side by side): the material reads the buffer of this frame, both orders of
two components, or of two entries in the Compositor, work, the first draw is right, and no pixel differs by more than 8 of 255 from today's pass. In Godot this pass **draws** a
triangle instead of computing. It gives the same picture in Forward+, so one way serves both renderers.

**What the engine requests added** (their tests, 2026-12-25): the Controller, the merge and all six modules in all three engines; Unreal 5.8
beside 5.9; and the exposure of §6.3, where Flash and Negative on black squares are the same at a bias of 0 and of 3.

Not tried: an editor's viewport, Unreal's mobile renderer, Unity 7, VR and a resolution that changes while the game runs.

### 7.1 Cost

**Counted in the shader.** One **read** is one sample of the full screen for each pixel. *Today* is the pass that request 6 removed.

| | Reads of the screen | Reads of a buffer |
| --- | --- | --- |
| Today, whatever is on | 37 (12 steps × 3 colours + 1) | 1 |
| Distortion | 1 | 1 |
| Radial Blur | 12 | 0 |
| Chromatic Aberration | 3 | 0 |
| Negative, Vignette, Flash | 1 each | 0 |
| **All six** | **19** | **1** |
| **HitFlash** (blur, aberration, vignette, flash) | **17** | **0** |

- The split reads less, because today every step of the blur reads three times even without aberration.
- It has more passes: six for all, four for HitFlash, one for a shock wave; today it is one. Unity copies the screen once for each
  feature. Godot draws into a texture and copies it back (the old pass too; in Forward+ it computed). Unreal changes between two textures without a copy.
- On a phone each pass loads and stores the whole screen, so the number of passes weighs more there than the reads.
- A module that is off costs no pass, a game without a playing effect pays nothing.

**Measured** (2026-12-26, quiet PC, Radeon RX 6700 XT, batch/16 at `e94721a37`): GPU time of one 1920 × 1080 view, in milliseconds. The first row is
the whole view, a wall without light and a Controller without an effect. The other rows are what comes **on top** of it.

| | Godot 4.8, Forward+ | Godot 4.8, Mobile | Unity 6.3, URP | Unreal 5.9 |
| --- | --- | --- | --- | --- |
| Nothing on (whole view) | 0.093 | 0.048 | 0.055 | 1.149 |
| Distortion | + 0.08 | + 0.06 | + 0.11 | + 0.12 |
| HitFlash (blur, aberration, vignette, flash) | + 0.33 | + 0.27 | + 0.30 | + 0.26 |
| All six | + 0.47 | + 0.40 | + 0.48 | + 0.48 |
| The old single pass, HitFlash | + 0.57 | + 0.25 | + 0.30 | + 0.33 |

- Each number is the median of three turns, with the order of the cases changed between turns. A turn has 300 frames in Godot, 200 samples in
  Unity and 150 in Unreal. The turns differ by at most 0.012 ms in Godot, 0.005 ms in Unity and 0.08 ms in Unreal.
  Unreal's gain over the old pass is no larger than that. But in the build of request 3, which has both ways, the new one was
  0.05 to 0.07 ms faster in each of the three turns.
- Reads do not foretell the cost. The old pass reads 37 times and the new passes for HitFlash 17 times, but only Godot's Forward+ is clearly
  faster now (there the old pass was computed, the new ones are drawn). Unity costs the same, and Godot's Mobile renderer 0.02 ms more.
- A Controller without an effect costs nothing that could be measured: in Godot and Unity the view takes as long as in the old build without one.
- Distortion includes clearing the buffer and drawing one small ring into it. A large or many distortions cost more.
- HitFlash is its four modules, without its particles. Old and new give the same picture within 3 of 255 in Godot and Unity. In Unreal the old way
  gave vignette, aberration and flash to the engine's own settings, and its picture differs by up to 29 of 255 with these strong values.
- *How:* Godot by its own GPU time of the viewport. Unity and Unreal by the difference between many views and few (40 and 8, 10 and 2), behind
  a load that lasts longer than the CPU needs to hand in the views; timestamps around one view were not reliable there. In Godot a second, heavy view keeps
  the GPU at its full clock: without it the lightest cases took up to 80 % longer. In Unreal the light, shadow and reflection passes were off.
- Not measured: a phone or any other GPU, Unity's built-in pipeline, Unreal's mobile renderer, other resolutions, VR, and the CPU time.

## 8. Requests

Each lands green by itself. All six are before the release candidate; 3, 4 and 5 can run side by side.

1. **Contract.** `Modules.json`; the names and their errors; Core's merge for each module and the
   projection of a World Position; the C ABI. Nothing in an engine uses it yet. *Tests:* the names, all merge rules, split screen and
   orthographic centre, results equal to the old merge for one Screen.
2. **Shaders.** The six modules as `.lsl` with their outputs, also in `Export-EngineSdk --engine Core` for an own engine. *Tests:* they compile for every
   engine; each alone equals today's composite with only that value.
3. **Unreal.** Controller, buffer for each view, assets and their script, preview scene. The old pass stays quiet in a world with a Controller.
   *Tests:* the trial's pictures, on 5.8 and 5.9.
4. **Unity.** The same for URP and the built-in pipeline.
5. **Godot.** The same for Forward+ and Mobile (one pass that draws, for both), and the rectangle after tone mapping.
6. **The old way goes.** The names in Add Node and in the Name of an Output Property; the node, the block of 16, the composite, `consumer`, the bloom code; HitFlash and its frozen copy; the pages of
   the documentation in both languages; the tables of the engines (`postProcess` then means the Controller). *Tests:* HitFlash looks as before.

Later, in any order: modules of a project, choosing by Game Tag, more modules.

If time gets short, 1 and 6 decide the release candidate: they hold everything that a saved project or a game's code sees.

## 9. Buffers that effects draw into

Unchanged since 2026-12-10, except that the plugin alone makes the textures and that a slot has no consumer.

### 9.1 Target cards

```
CPU Particle / GPU Particle / Direct Draw
 ├ Target: Framebuffer          (the default target of a new node)
 │   └ Sprite / Model / Metaball / Ribbon renderers
 └ Target: Render Texture "Distortion"
     └ Sprite / Model / Ribbon renderers (unchanged cards)
```

- Every renderer card sits under exactly one Target. A new CPU Particle, GPU Particle or Direct Draw starts with a
  Framebuffer target (the default behaviour); existing renderers sit under **Framebuffer**; prerelease packages are
  rewritten to that shape (no old-format reader, version policy).
- The Framebuffer target is not mandatory: it can be removed like any other Target (a shock-wave particle with only
  a Distortion target, for example). + Add Target offers Framebuffer when the node has none; at most one Framebuffer
  per node. A node with no targets or no renderers draws nothing, which is not an error (such a particle may exist
  only to write Fields, for example).
- **Render Texture** targets pick a slot by name from the project's slot list (§9.2). A node may hold several Render
  Texture targets, at most one per slot.
- A renderer card is the same card under any Target: the Render Graph, the geometry and the material pin do not
  change. Only the buffer and the blend come from the Target (its slot).
- Card names and eligibility come from node JSON (`rendererCards`, plus a target-card definition), not editor code.
  Menus offer only renderers that the chosen Target can take (#121).

### 9.2 Render target slots (project settings)

The runtime, not an effect, owns the textures. An effect never allocates a screen buffer, so the first play of an
effect does not stall on texture creation, and the game picks formats freely (RG8, RG16F, half size, none at all).

A slot definition (project data, shipped with the engine plugin like the engine definitions of #97):

| Field | Meaning |
| --- | --- |
| `name` | Unique, shown in the Target menu (for example `Distortion`) |
| `channels` | R, G, B, A: label and value range (signed or 0..1); documentation for material authors |
| `blend` | Default blend: Add, Max, Alpha or Multiply (Alpha and Multiply depend on draw order, see Sort Order in §9.4); a material may override it per draw |
| `clear` | Value at the start of each view (RGBA) |
| `clearMode` | Every Frame (default) or In Use (§9.4) |
| `depthTest` | Fragments behind the scene depth are discarded (the target sits in the world) |

- At most 8 slots per project. The default project defines one: **Distortion** = RG signed UV offset (fraction of
  width, height), Add, clear 0, depth test on. A slot names no consumer: the buffer only offers its texture, and the material that reads it is the game's.
- **Runtime binding.** The plugin makes, binds and frees one texture for each slot and view; the game has nothing to
  make. Format and size can be set by the game; a material's RGBA is narrowed by the texture format.
- **Unbound slot = skipped.** When a slot has no texture, every renderer under a Target with that slot and the
  material that reads it see an empty buffer. This is not an error; the debugger lists unbound slots that effects use.
- **One reader for the engines** (#574): `liberafx::draw::readTargetSlots`, for the tools; a game reads the block that they make ([slot-list-binary.md](slot-list-binary.md)). It gives name, blend,
  clear value, clear mode, depth test and the format of each slot. A project file without a list gives the default slots, which Core
  holds; a list that is there and broken is an error that names the slot and the value. The editor has its own reader in C#; both follow the cases in
  `Core/tests/Renderer/RenderTargetSlotCases.json`. Two names that differ only in upper and lower case are the same name in one list;
  a renderer finds its slot by the exact name.
- **Editor preview** allocates preview textures from the slot list at full size, RGBA16F.

### 9.3 Material RGBA output

A renderer writes its material's RGBA output, whatever the Target. Nothing on the renderer card sets a strength:
the value is the material's.

- **Engine Material**: whatever the material outputs (free).
- **Procedural Material**: each of R, G, B and A picks its source: an operation's value channel, or a constant.
  The default mapping is the colour (Framebuffer behaviour). Values may be signed; Framebuffer clamps as today.
- **Built-in distortion material** `builtin:distortion-ring`: a Procedural Material preset that writes the
  shock-wave ring (outward from the quad centre, smooth bump at Radius with Width) into RG, scaled by Strength and
  the particle alpha. Radius, Width and Strength are material parameters, so they can be driven through the
  Material pin inputs like any material (#122). A normal-map distortion is a Procedural Material that samples a
  texture and maps RG × 2 − 1.

### 9.4 Clearing, blend and order

- [x] **When a slot is cleared** (decided 2026-12-10): a slot's `clearMode` is **Every Frame** (default; Libera clears
  to `clear` at the start of each view) or **In Use** (the content is kept while any effect writes the slot; when none
  does, Libera clears it and stops its consumer, so a finished effect leaves no stale image). There is no mode where
  Libera never clears. There is no Fade mode either (decided 2026-12-10): a fade is an ordinary draw, a quad covering the
  view placed through the Render Graph's view rows (#94), drawn first (Sort Order) with a Multiply blend. Its material
  outputs the factor `exp(−rate × Δt)`, computed in the Effect Graph from Delta Time and fed through a Material pin
  input (updated every frame, #122), so it is frame-rate independent. The author picks the channels: all of them for
  premultiplied colour, alpha only for straight colour (decaying RGB under a straight-alpha composite fades to black).
  Still open: reading a slot while drawing it (two textures). R2/R3 implement Every Frame; In Use lands with R4.
- [x] **Blend override and Sort Order** (decided 2026-12-10, for the fade above and in general): a slot's `blend` is
  the default; a draw may override it (Add, Max, Alpha, **Multiply**). Implemented (#129): the override is the
  renderer's **Slot blend** (hidden-ish `targetBlend` parameter next to `renderTarget`, shown in the Inspector and
  enabled only under a Render Texture target), written as `target.blend` in the package. It lives on the renderer, not
  the Procedural Material, so Engine Materials and shared materials work the same way; under the Framebuffer the
  renderer's own blend applies. Every renderer has a **Sort
  Order** (int, default 0); within a target, lower draws first, ties keep the package order. The Framebuffer target
  uses Sort Order for translucent ordering where the engine allows it.

### 9.5 Record of the building

Where this record speaks of a composite or a consumer, §5 replaces it.

- [x] R1 core: slot list in project settings, Target cards, `target` in packages, Procedural Material RGBA output
  mapping, `builtin:distortion-ring`, editor menus (#121 rule), docs EN/JA, MCP, tests and fixtures (2026-12-10).
  As built: slots live in the active team project's file (the user's Project settings file, a full path,
  usually `project.lfxsettings`, `renderTargetSlots`, #216; unset: one local default file; defaults and the two
  target-card definitions in `Editor/Assets/RenderTargets/RenderTargets.json`); a renderer's Target is its hidden
  `renderTarget` string (`""` = Framebuffer, else a slot name), card eligibility is `rendererCards.<place>.targets`
  in node JSON; each scope's render configuration lists `renderTargetSlots`; the RGBA mapping is lowered to pixel
  operation 46 (Output Channels) and the ring is operation 47 (Distortion Ring, `LiberaDistortionRing`). Engines get
  slot names from packages only: shipping the full slot list to engine plugins is R2. `--render-targets`,
  `--render-target-fixtures`.
- [x] R2 Unreal: slot registration API, Render Texture draws for sprites (CPU / GPU / Direct), the consumer pass.
  The plugin ships `Resources/RenderTargets.json` (a copy of the Assets file; `--render-targets` checks it) and reads
  a project override from `ULiberaRenderTargetSettings` (Auto Create Default Slots on by default: RG16F when only R
  and G carry labels, else RGBA16F). `ULiberaRenderTargetSubsystem` (world) binds a slot to a pooled per-view texture
  (format, resolution scale) or a game `UTextureRenderTarget2D` (drawn at view size, resampled into it per view);
  unbound slots skip their renderers and consumer. Drawing is a Libera RDG raster pass from the post-process view
  extension's `PrePostProcessPass` (after translucency, before tone mapping): Shader SDK module `RenderTargetSprite`
  (unreal output only until R3) draws one quad per instance, depth-tests against scene depth in the pixel shader,
  and shades with the Procedural module's material evaluator (`LiberaPixelMaterial.ush`), so Procedural Materials
  need no engine material; a sprite without a material writes its instance colour (its plain material reads it, [plain-material.md](plain-material.md)). CPU / Direct sprites upload their instance
  rows per frame; GPU sprites build theirs per view on the render thread (`GetRenderTargetSpriteSource`). The
  Distortion slot texture then feeds `AddLiberaPostProcessPass` (resolution scale aware). Models, Ribbons,
  Metaballs and Engine Material sprites under a Render Texture target draw since #132 (R4, below). Test:
  `Libera.Runtime.RenderTargets` (`-LiberaRenderTargetFixtures`).
- [x] R3 Unity (#131): built-in (camera command buffer at `BeforeImageEffects`, `_CameraDepthTexture`) and URP 17
  (`LiberaFxRenderTargetPass`, an unsafe Render Graph pass after the transparents; the composite pass imports the
  Distortion slot). `LiberaFxRenderTargetSlots` mirrors the Unreal registration API and ships
  `Runtime/Resources/LiberaRenderTargets.json`; slot textures are per camera. `RenderTargetSprite` gains a unity
  output (blend state `dynamic`: the slot or override blend is set on each draw's material) and reads the procedural
  sprite pixel interpreter. CPU / Direct sprites reuse their uploaded instance buffers; GPU sprites dispatch their
  per-camera instances when the slot pass is prepared. InUse keeps a camera's slot texture while drawn. Test:
  `LiberaRenderTargetVerification.Run`.
- [x] R3 Godot (#131): `RenderTargetSprite` gains a godot output (`src/Gpu/Shaders/LiberaRenderTargetSprite.h`; the
    pixel interpreter is now `Procedural/PixelInterpreter.lsl`, shared through the new per-backend `imports`).
    The GDExtension embeds `RenderTargets.json` (a copy, checked by `--render-targets`); `LiberaRenderTargets`
    (static methods) binds slots (auto default slots, format + resolution scale, or a game RenderingDevice texture).
    Players submit CPU / Direct sprites (batch rows, channels, material read back from the ShaderMaterial) and GPU
    sprites (the MultiMesh buffer and `spriteCustom`, no copy) to a mutex registry per frame; their scene instances
    are hidden. `LiberaPostProcessEffect` draws every bound slot of its view first (`RenderTargetPass`: one pipeline
    per blend, ordered by `target.order`, depth test against the view's depth texture) and feeds the Distortion slot
    to the composite (a distortion without a Screen runs the composite with a neutral block). In Use
    is implemented here: kept while draws exist, cleared once when none. Test: `render_target_smoke.gd` (game
    texture read back and upright, scene distorted, nothing drawn into the scene).
- [ ] R4 shock-wave sample; Ribbon and Model under Render Texture targets in each engine; Engine Materials into
  Render Texture targets in each engine.
  Godot done (#132): Model and Ribbon renderers (CPU, Direct, GPU, GPU Ribbon Renderers) and Engine Material sprites
  draw through a layer view per camera and slot (`LiberaFxGodotRenderTargetLayers`, main thread;
  `LiberaFxGodotRenderTargetLayerPass`, render thread). Their RenderingServer instances sit on the slot's visibility
  layer (bit 20 + slot index, outside Godot's default 20-layer cull mask); before each frame a RenderingServer
  viewport (child of the camera's viewport, so it renders first) with a camera copying the main camera sees only
  that layer, on a black transparent background without ambient light. `LiberaRenderTargetLayerEffect` on its
  compositor writes the main view's previous-frame depth into the layer depth (reversed z, keep the nearer) before
  the opaque and the transparent pass, and copies the linear pre-tonemap colour after the transparent pass. The
  main slot pass composites the layer once per slot (blend of the first layer renderer, at its order; all-zero
  texels discarded). Lights: the layer camera's cull mask would also cull every scene light (a light shows for the
  cameras whose cull mask holds one of its layers), so each directional, omni and spot light of the world that the
  main camera sees is mirrored onto the slot's layer, one set per scenario and slot: a light base of its own (Godot
  lights one instance per base) whose settings and transform are copied every frame, looked up again when the scene
  tree changes. Limits: in-layer blending is the materials' own, except in a slot that adds, where a Procedural Material adds its RGBA as it is (`surface::kLbSlot`, #489); lit materials get lights but no ambient;
  depth test and signed values need Forward+; materials with the depth test off ignore it. CPU, Direct and GPU
  metaball surfaces take the same layer (their instance / MultiMesh node on the slot's layer).
  Test: `render_target_smoke.gd` with `slot-direct-model`, `slot-direct-ribbon`, `slot-gpu-model`,
  `slot-engine-material`, `direct-metaball-distortion`, `gpu-metaball-distortion` (`--render-target-fixtures`).
  Unity done (#132): `LiberaFxRenderTargetDraw` is the per-slot registry (sprites and the new
  `LiberaFxRenderTargetMeshDraw`). Renderer submissions (CPU / Direct models, ribbons, metaballs, Engine Material
  sprites), GPU models, GPU metaballs, GPU Engine Material sprites and GPU topology ribbons under a Render Texture
  record CommandBuffer draws with their own material into the slot texture plus a slot depth buffer. The depth is
  filled from the camera depth by the Shader SDK module `RenderTargetDepth` (new raster state `depthOutput`: the
  pixel result's x is written as SV_Depth / gl_FragDepth, colour masked), or cleared when the slot does not
  depth-test. The slot or override blend is set on a cached material copy through whichever of `_BlendOp`,
  `_SrcBlend`, `_DstBlend` (and `_Libera*` / alpha variants) exist; a fixed-blend shader keeps its own blend, and
  the shader's own ZTest is used. `LiberaProcedural`, `LiberaSprite` and `GpuTopologyDraw`
  (blend `dynamic`) expose these properties. Test: `LiberaRenderTargetVerification.Run` (mesh slot checks, plus the model, GPU model, ribbon, Engine Material sprite and Direct / GPU
  metaball fixtures from `--render-target-fixtures`).
  Unreal done (#132): a native primitive whose placement names a slot (`FLiberaDrawPlacement::Slot`) stays in the
  scene (GPU Scene instances, mesh gathering) but out of every scene pass (main, depth, shadows, captures, ray
  tracing) and registers a mesh source with the world's registry (`LiberaNativeRenderTargets`). Static proxies (CPU /
  GPU / Direct models, Engine Material sprites) give their LOD 0 static batches; the dynamic proxy (CPU / Direct
  ribbons, metaball surfaces) gives the batches it added to the view's collector (captured per view render, stamped
  in `PreRenderView`). The slot pass (`LiberaGpuRenderTargetMeshes.cpp`) draws them with a mesh material shader
  (`LiberaRenderTargetMeshes.usf`: emissive → RGB, opacity → A; unlit or translucent Surface materials on the local
  or instanced static mesh vertex factory only, others logged once and skipped) through `AddSimpleMeshPass`, with
  the hardware depth test against scene depth (a point-sampled copy when the slot is scaled), interleaved with sprite
  draws in `target.order`. In Use: each (slot, view key) keeps its pooled texture while draws exist, the view fits
  into it, and format and scale stay the same; it drops the texture when nothing draws, so the slot clears once and the
  consumer stops (views without a view state behave as Every Frame). In Unreal the texture is as large as the scene
  textures and not as the view: with a dynamic resolution the view changes its size between frames, and a texture of the
  view's size would be new, and empty, each time; the engine sizes its own scene textures in the same way. The scene
  textures also grow with any other, larger view, so their size does not decide whether a slot is kept. Two things follow.
  The texture can be larger than the view, with old content around the view's part: the copy to the registered texture
  reads the texels of that part only (no filter), and everything else reads that copy. And a view that was large once keeps
  the large texture until nothing draws into the slot, or until the view has not been drawn for 120 frames: it does not
  shrink before. The content is not scaled when the view changes its size;
  `SetLiberaRenderTargetSlots` replaces the slot list (tests). A GPU ribbon draws there as a surface;
  without a material, whose strip pass draws into the scene only, with the unlit vertex color (`builtin:slot-ribbon`). Test: `Libera.Runtime.RenderTargets` (the `--render-target-fixtures` mesh
  fixtures, host bindings to an unlit material, the Direct / GPU metaball fixtures with the built-in unlit surface,
  and an In Use run).
  Metaball cards under a Render Texture target (#132, decided 2026-12-11): `CpuParticleMetaballRenderer` (CPU and
  Direct cards) and `GpuParticleMetaballRenderer` declare `targets: [framebuffer, renderTexture]`, so + Add Renderer
  and + Add Target offer them under a slot and `RenderTargets.Resolve` accepts them. The compiler already wrote the
  `target` of CPU metaball payloads and GPU `builtin:metaball` bindings, and all three engines already routed
  them (Unreal: the dynamic proxy's batches; Unity: `LiberaFxRenderTargetMeshDraw`; Godot: the layer view). Fixtures
  `direct-metaball-distortion.lfxp` (the DirectMetaball sample at (1, 2, 3)) and `gpu-metaball-distortion.lfxp`
  (`RenderTargetMeshFixtures`), checked by `--render-targets` and each engine's slot test.
  Samples done (#132, `Editor/Assets/Samples`): `DistortionShockwave` (a CPU particle,
  one quad every 2 s, Render Graph grows the quad and fades alpha, `builtin:distortion-ring`) and
  `DistortionTrailFade` (a Direct Draw ring that its Draw Matrix moves on a circle, Strength `0.16 × (1 − f)`, plus a Direct Draw fade
  quad first in the slot with blend override Multiply: Render View places it at twice the near distance and sizes it
  to cover the view; a Constant Procedural Material mapped to RGBA takes `f = exp(−1.5 Δt)` from Delta Time through
  its pins). Samples cannot carry project slots, so the trail needs the user to set the Distortion slot to InUse
  (documented in render-targets.md §Samples); both compile against the default slot list, so the past-asset run
  checks them. Checked by `--particle-samples` and frozen in `Tests/PastAssets`.

## 10. Radial blur: points, and a buffer that says where to blur (#556)

Status: decided on 2026-12-26 after a trial outside the engines (§10.9). Built: Core, the C ABI, the Output Properties and the
renderer card, in Godot, Unity and Unreal. Not built yet: free shapes. What the engine showed: the grain of the moved taps is seen at a length of 0.55 when one looks for it, and
temporal antialiasing weakens it without removing it.

Wanted by the user: as many places and strengths as one likes; each blast with its own look, also a small one beside a big one; no blur from
a blast behind the camera; nothing blurred that stands in front of the blast; and more to set than strength and centre.

```
Output Properties (one point) ─┐
Radial Blur Renderer (many) ───┼─► Core: points of this camera ─► quads ─┐
                               │                                         ├─► buffer Radial Blur ─► one pass along the vector ─► picture
sprite, ribbon, mesh with a material of its own ─────────────────────────┘    (a quarter of the size)
```

A point draws the vector along which the picture is smeared. The pass over the screen knows no points: its cost does not grow with their number.

### 10.1 The values of a point

As Output Properties they are `PostProcess.RadialBlur.<name>`; on the renderer card they are outputs of its Render Graph.

| Name | Type | Range | Without it | Meaning |
| --- | --- | --- | --- | --- |
| Strength | Float | 0 to 1 | 0 | scales length and spin; 0 is off. As today |
| Center | World Position | | the effect (card: the particle) | as today |
| Reach | Float, metres | 0 and more | 0 = the whole screen | the blur ends at this distance from the centre |
| Falloff | Float | 0.25 to 8 | 1 | how it weakens towards the reach: `a / (a + falloff × (1 − a))` with `a = 1 − (r / reach)²`. Large = close around the centre. Nothing without a reach |
| Length | Float | −1 to 1 | 0.25 | how far it smears, as a part of the way to the centre. Negative: inwards |
| Spin | Float, degrees | −45 to 45 | 0 | smears around the centre; the sign is the direction |
| InnerRadius | Float | 0 to 1 | 0 | stays sharp around the centre: a part of the reach; without a reach, of the screen's height |
| Softness | Float | 0.05 to 1 | 0.5 | how much of the inner radius is the soft edge |
| DepthTest | Bool | | true | what stands in front stays sharp (§10.5). Only with a reach |
| DepthMargin | Float, metres | 0 and more | 0 | how far in front of the centre the blur still reaches (§10.5) |
| AtScreenCenter | Bool | | false | the centre is the middle of the screen, wherever the camera looks (§10.4). Output Property only |
| Opacity | Float | 0 to 1 | 1 | mixes with the sharp picture. One for the screen: the average, weighted by strength |

- **World or screen.** The reach is in metres, because it is the size of a thing: a far blast covers less of the screen. The length is a part of the way
  to the centre, so it shrinks with it. Only a point without a reach is measured on the screen.
- All distances are measured in the screen's height, so a round area is round on every aspect ratio.

**Changed while building, against the design agreed on 2026-12-26:**

- Falloff is a quotient and not a power, with the range 0.25 to 8: the portable shader source has no power function that every engine compiles.
- Softness begins at 0.05, so no edge is hard.
- Reach and all depths are metres in every engine; the plugins convert.
- DepthMargin was added for solid debris.
- The taps count less and less along the way (§10.6).

Left out, with the reason:

| Not taken | Why |
| --- | --- |
| Direction as a choice | the sign of Length says it. "Both ways" looks like half the length twice |
| Spin above 45° | taps go along a straight line. Up to 30° nobody sees it; at 60° the circles become spirals |
| Number of taps | a cost, not a look: it belongs to the game (§10.6) |
| Tint | Flash and the game's colour grading do it; it cannot be kept for each point in this buffer, and in the trial its edge showed on a plain sky. Can be added later |

### 10.2 How an author gives them

- **One point**: Output Properties, as today.
- **Many**: a card **Radial Blur Renderer** in a CPU Particle, **Direct Radial Blur Renderer** in a Direct Draw. It is built like the Light Renderer: every
  live particle is a point, and no material is needed. For the points of a Point Set, spawn one particle on each. The GPU Particle's card can follow; the
  buffer needs no list on the CPU.
  *Built:* the card is evaluated in Core for each camera, among the points of `libera_spawnable_host_radial_blur_points`, so the engines draw nothing for it. It
  is draw kind 9. `libera_spawnable_host_has_radial_blur_cards` tells an engine to ask an effect that has no Output Property of the blur. The effect's weight,
  falloffs, priority and mode count for its cards too. A new card has a reach of 5 m, not the whole screen, because it is there for many points.
- **Free shapes** (not built): + Add Target offers the built-in buffer **Radial Blur** for Sprite, Ribbon, Model and Metaball. The material writes RG = the vector as a
  part of the view (right, down; as Distortion) and A = how much it counts. A blur along a blade's trail or in a ring is made this way.
- A point with Length 0 keeps its surroundings sharp inside the blur of another one, for example a face.

### 10.3 Several at one pixel

The buffer adds up, so the order does not matter: RG = Σ w · vector, B = Σ w · depth, A = Σ w. The pass divides by A.

For a point `w = strength × fall² × e / (q² + e) × 0.1 / reach`, with q = distance / reach and e = 0.1. **The nearest centre counts most, measured by its own reach, and a
small blast more than a large one.** For
free shapes, w is the material's A, and the vector is weakened by it too, so a fade of A fades the blur.

| Tried | Result |
| --- | --- |
| Today: one averaged centre | both blasts smear towards an empty place |
| Sum of the vectors | without a reach it is **the same as the averaged centre**, only longer. With a reach the small blast is dragged along by the big one; ten blasts become one cloud |
| Longest vector wins | hard edges where the winner changes; the small blast vanishes |
| **Mix by nearness** | each blast keeps its own star, also a small one inside the reach of a big one |
| One blur for each point, mixed | the best picture, but taps × points: 5.0 ms for eight points |

**The vector must change smoothly** from pixel to pixel and in time (the user saw the round edges of "longest wins" at once). `liberafx_radial_blur_tests` runs the
shader's text and allows a change of 5 for each height of the view. The largest now is 2.9; "longest wins" reaches 64, and nearness measured on the screen, which
tore streaks at the edge of a small blast, 22. The smallest limits of Falloff and Softness keep every edge soft. A second pass would not mend torn streaks: they come from the
vector, and both passes would read the same one.

Between two blasts the vectors still cancel at one place, and long streaks bend towards it. The result is never longer than the longest vector, so nothing piles
up. A vector from a free shape is cut at one screen height.

Priority and Override choose among the points as in §3.1: an Override takes away the points of lower priority. The Controller's weight multiplies every strength.

### 10.4 Where the point is

Core works it out for each camera, so split screen, orthographic views and several cameras each have their own points and their own buffer.

- **Beside the view** the true place counts, never one moved to the edge. A distance above the screen's diagonal counts as the diagonal, so the
  length does not run away when the place nears the plane of the camera. For a centre inside the view this changes nothing.
- **Behind the camera: nothing.** On the way there the strength fades: `smoothstep(0, 1, z / √(d² + n²) / c)`, with z the depth, d the distance,
  c the cosine to a corner of the view and n = the larger of 0.5 m and a quarter of the reach. It is full while the centre is in the view and
  0 at 90°; n makes it smooth when the camera flies through the centre. An orthographic view has no angle and fades over n in front of its plane.
- **The camera inside the reach**: the quad is made on the screen and not in the world, so the near plane cannot cut it.
- **Meant for the whole screen** (a hit on the player, a speed rush): `AtScreenCenter`.

This changes an existing effect in one case: today a centre behind the camera jumps to the middle of the screen and blurs with full strength. That is a
fault, and its repair goes into the release notes with `AtScreenCenter` as the way to keep the old picture. HitFlash has `FadeOffScreen` and does not change.

### 10.5 What stands in front

One function decides: `seen = smoothstep(depth of the blast − s, depth of the blast, depth of the scene)`, with s = 0.3 m + 12 % of the blast's depth.

1. **Writing.** Each point counts only where it is seen. Because the pass divides by A, a covered place next to an open one does not thin the vector there.
2. **The pixel.** The pass asks again for its own pixel, in full size, with the depth from the buffer. Without this the small buffer leaves steps at edges.
3. **Each tap.** A tap on something in front of the blast does not count. It is compared with the depth of the **blast**, not of the pixel: otherwise the street in front
   of a house would be left out too. If no tap is left, the pixel stays as it is.

- **Solid pieces of the blast itself**, such as debris models, fly in front of its centre and stay sharp. `DepthMargin` moves the tested depth that many metres
  towards the camera. The price: a person who stands within that distance blurs too, so the default is 0.
- Points without a reach and `AtScreenCenter` test nothing and pay nothing for it.
- Translucent things have no depth. They go with what is behind them.
- **Distortion** does not use this function: §11.

### 10.6 Taps and bands

Today's 12 taps show as steps at strength 1. Moving the taps by a pattern that is fixed to the screen's pixels turns the steps into fine grain. The
pattern does not change with time: one that does flickers 1.6 to 3.8 times as much without temporal antialiasing.

Difference to a blur with 250 taps (0 to 255, root mean square), and how much of it changes when the camera moves by 12 mm:

| Taps | Length 0.25 | changes | Length 0.55 | changes |
| --- | --- | --- | --- | --- |
| 12, not moved (today) | 8.2 | 3.5 | 13.2 | 6.9 |
| 12 | 7.6 | 3.3 | 12.7 | 7.1 |
| 16 | 5.7 | 2.8 | 9.8 | 6.1 |
| **24** | 3.2 | 2.1 | 7.0 | 5.1 |
| 32 | 2.3 | 1.7 | 5.3 | 4.3 |
| 48 | 1.3 | 1.2 | 3.4 | 3.2 |
| 12 + 12 in two passes, not moved | 1.5 | 0.9 | 4.4 | 2.0 |

**24 moved taps, and a number that the game sets on the Controller** (8 to 48). Two passes are better in these numbers, but then a module is no longer one material that a
game places where it likes; they stay possible later.

**The taps count less and less** from the pixel to the end of the way (`1 − t`). With equal taps straight lines bent like behind a lens at the edge of a reach, seen in the
first Godot pictures: the taps lie on one side, so the middle of the picture moves by half the length, and the length changes there.

| Tried | Result |
| --- | --- |
| Equal taps on one side | streaks outwards, but kerbs and house edges bend |
| Equal taps on both sides | lines bend much less, but the streaks reach half as far, the core of the blast shrinks, and the sign of Length means nothing |
| **One side, counting less and less** | lines stay near their place, direction and streaks stay; the middle moves by a third of the length, not by half |

It is so for every point, also over the whole screen, so the default picture is a little softer than before #556; a larger Length brings the strength back. Two centres that mix still
curve the streaks between them (§10.3).

### 10.7 The buffer

- A quarter of the view in each direction, RGBA16F. Against vectors worked out in full size, 0.03 to 0.06 % of the pixels differ by more than 8 of 255; half the size is no better.
- **It takes none of the project's 8 slots.** It belongs to the plugin, is not in the slot list, and its name is reserved. The 8 is a limit of
  the settings; the inner tables get one more place. Godot uses one visibility layer for each slot from bit 20 on, so bits 28 to 31 are left.
- Nobody writes: no buffer, no pass.
- **One way only.** Today's Strength and Center become one point in the buffer. That costs 0.01 ms for drawing it and about 0.07 ms in the pass (loaded PC, §10.9). With today's 12 equal taps the picture differed from today's by at most
  16 of 255, and by 1 or less in 99 % of the pixels; the taps that count less and less (§10.6) came later and make it softer.
- **#555** then needs a buffer only for the amounts (Negative first), with the blend Max: another built-in buffer of the same kind. The blur by the amount written is already this one.

### 10.8 Core and C ABI

Only additions; the size and meaning of `LiberaPostProcessModule` and both functions of §3.2 stay.

```c
typedef struct LiberaRadialBlurPoint {      /* 64 bytes */
    float u, v, reach, strength;            /* reach in screen heights, 0 = the whole screen; strength after all fades */
    float length, falloff, inner, softness;
    float spin, opacity, depth;             /* radians; depth in metres, 0 = no test */
    int32_t priority; uint32_t mode; uint32_t reserved[3];
} LiberaRadialBlurPoint;

libera_spawnable_host_radial_blur_points(host, cameraToWorld, projection, points, capacity, &count);
libera_spawnable_host_has_radial_blur_cards(host, &present);
libera_radial_blur_merge_points(points, count, weight, merged, capacity, &mergedCount, summary); /* opacity, largest strength, average centre */
libera_radial_blur_rows(points, count, rows); /* the 12 numbers of each place that the shader RadialBlur reads */
```

- **Every card keeps its own program.** Each Radial Blur Renderer is a draw of its own with its own Render Graph and gives its own points; no instruction of one
  card is joined with that of another. What comes together is the picture: the points add up in one buffer, and one pass reads it (§10.3, and the cost of the other way in §10.9).
- The host reads its cards from the effect's one reading of the render configuration (`EffectPlan::render`) at the renderer's Feature Level, and again when the renderer changes, so a card
  that is off at a level gives no points there.
- There is no limit to the number. Points that cannot be seen (strength 0, reach outside the view) are not handed out.
- An own engine that calls only the old functions still gets module 2 with one strength and one centre, and plays as before. The points of the new card are missing there.
- The names `LiberaRadialBlurStrength` and `…Center` stay filled for materials of a game. New: the buffer `LiberaRadialBlur`.
- `Modules.json` gets a default for each value and a mark for the values that belong to a point. Existing packages have none of the new names and get the defaults.

### 10.9 The trial and the cost

A small Direct3D 11 program: a street in HDR at 1920 × 1080, blurred before tone mapping. No engine took part, so "same picture in three engines" is still to be shown.

GPU time in milliseconds, Radeon RX 6700 XT. **The PC was loaded by other work**; each number is the lowest typical value of two or three runs and good for comparing, not for
a promise.

| One point over the whole screen, strength 1 | Length 0.25 | Length 0.55 |
| --- | --- | --- |
| 12 taps, not moved (today) | 0.12 | 0.11 |
| 8 taps | 0.20 | 0.33 |
| 12 | 0.25 | 0.37 |
| 16 | 0.27 | 0.39 |
| **24** | 0.36 | 0.47 |
| 32 | 0.45 | 0.55 |
| 48 | 0.62 | 0.71 |

Moving the taps costs more than their number: neighbouring pixels no longer read neighbouring places.

| Points (24 taps, length 0.4) | Buffer: drawing + pass | The same mix in a loop, no buffer | A blur for each point |
| --- | --- | --- | --- |
| 1, whole screen | 0.01 + 0.55 | 0.48 | 0.48 |
| 8, whole screen | 0.03 + 0.32 | 0.37 | 5.0 |
| 64, whole screen | 0.14 + 0.30 | 2.2 | |
| 8, reach a quarter of the height | 0.01 + 0.16 | 0.33 | 0.23 |
| 64, the same | 0.03 + 0.28 | 2.2 | |
| 512, the same | 0.13 + 0.27 | | |
| 4096, the same | 1.0 + 0.27 | | |

The loop wins by a little up to two points over the whole screen. From eight on the buffer is faster, and only the buffer takes free shapes and points from the GPU.

Depth, one point with a reach of 0.6 heights: writing and the pixel 0.19 with 24 taps; **testing each tap makes it 0.34** (12 taps: 0.12 and 0.21).

### 10.10 The other modules

Only a proposal, not part of #556.

| Module | What is missing |
| --- | --- |
| Vignette | a colour (only black today), where it begins and how soft it is; it is an ellipse, not a circle |
| Flash | it can only add light. A cover from 0 to 1 that replaces the picture gives a black or a plain white frame |
| Chromatic Aberration | a centre and an inner radius that stays clean |
| Negative | nothing for the whole screen; the amount for each place is #555 |

## 11. What a distortion must not bend (#525)

Status: written on 2027-01-02, not yet seen in an engine.

The module Distortion reads the finished picture, so it bends what is in front of the distortion too. **What is in front says so in the buffer: B = how much of it
covers the pixel.** The pass mixes the bent picture with the picture as it was by the larger B of two places: the pixel, and the place that the pixel would read. The
first keeps the thing where it is, the second keeps its light out of the bent picture beside it.

```
picture = mix(screen(uv - offset), screen(uv), max(B(uv), B(uv - offset)))
```

**Could the composite go between two translucent draws?** From reading, not tried:

| | Between translucent draws |
| --- | --- |
| Unreal | no. A post process material runs before or after a whole translucency pass, and the pass is a property of each material |
| Unity, URP | only with a pass of its own that draws the later things; the built-in pipeline has `OnRenderImage` after all of them |
| Godot | no. The Compositor calls before or after all transparent draws, and the picture that a material can read has only the opaque ones |

| Other ways | Why not |
| --- | --- |
| The depth of the distortion in the buffer, no shift where the sample is nearer | translucent things write no depth, and the wish is about them. R, G, front, depth and its weight are five numbers |
| What is in front drawn into a buffer of its own and laid over the bent picture | the exact picture, but without the engine's light, fog and shadow, and invisible without a Controller |
| The same mask as a slot of its own | one more texture to bind in every engine, for one number |
| A Multiply draw into R and G, which was possible before | keeps the thing where it is, but its light is still pulled into the picture beside it |

- **Who does not use it:** the default slot has no label on B, so its format stays RG16F, B reads as 0, and the picture is the same. The pass reads the buffer at a
  second place: one more read for each pixel, whose cost is not measured yet. The buffer
  that the materials of Unreal read has four channels only while the slot has them.
- **The author chooses.** B holds for every distortion at that pixel. Two distortions with something between them are not solved.
- **Half covered:** at B = 0.5 both pictures are seen at half strength. Right for glows; a glass that is thin all over shows the background twice.
- **Solid things of the game** are spared at their own pixels by the slot's depth test. Their edge can still be read from beside them. That would need the depth, see above.
