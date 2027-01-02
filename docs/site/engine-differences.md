---
title: Engine differences
---

[Documentation home](index.md) · [SDK and runtime reference](engine-integration.md)

# Engine differences

Every feature works the same in Unreal Engine, Unity and Godot **except the
items on this page**. The first table holds what differs whatever renderer the
project uses. What depends on the renderer is in
[What each renderer can draw](#renderers).

<!-- engine-table:begin -->

| Feature | Unreal | Unity | Godot |
| --- | :---: | :---: | :---: |
| [The model's own space](material-parameters.md#model-space) in an Engine Material: CPU particles and Direct Draw | ✓\* | △ | ✓\* |
| [GPU particle Constraints](gpu-particles.md#gpu-constraints) | ✓ | △ | △ |
| [A node with a shader function](node-packs.md#own-shader-nodes) of the project | ✗\* | ✓ | ✓ |
| [Effect statistics](limits-and-costs.md#read-the-numbers-in-an-engine): GPU slots, instances, vertices, fluid drops | △\* | △\* | ? |
| [Render views](render-graph.md#render-view): each scope draws only into the cameras that draw its view | △ | △ | △ |
| [Large worlds](large-worlds.md): drawing far from the world origin, camera-relative in double | ✓ | △ | △ |
| [Preview pictures](mcp-guide.md) for an AI assistant (`libera_preview_pictures`) | ✗\* | ✗\* | ✓ |
| [View Place](view-place.md): effects in a rectangle of the screen, for UI and 2D games | ✗\* | ✗\* | ✓ |
| [Quality and LOD](quality-lod.md): each camera draws its own LOD band | △ | △ | △ |
| Movement of opaque and masked model particles for temporal anti-aliasing and motion blur | ? | ? | ✗\* |

<!-- engine-table:end -->

✓ works · △ works with a limit (see the [notes](#notes)) · ✗ not there · ? built,
but not checked yet · \* read in the plugin's code, not shown by a test of its own

## What the marks mean {#marks}

Both tables use the same marks. **✓ and △ stand for a test that runs in the engine
itself**, not for code that only compiles. A mark with \* comes from reading the
plugin's code. Where nobody has checked, the mark is **?**: try that feature in your
own project before you rely on it. The tests run on Windows; see
[Supported platforms](engine-integration.md#platforms) for which platforms
effects run on, and [Verification boundaries](engine-integration.md#verification-boundaries)
for what is checked.

## What each renderer can draw {#renderers}

The renderers of an engine differ too. This table is made from the engine
definitions that the editor reads.

Choose the renderers that your game can run with under **Settings ▸ Project ▸
Target Renderers**. Check every one that may occur, on every platform and
quality level. The page also shows how many features nobody has checked yet for
a renderer (the question marks below).

The first row is the renderer's **Feature Level**: 1 (minimal), 2 (reduced) or
3 (full). It is LIBERA FX's own scale, not the feature level of the engine or of
Direct3D. It only groups renderers, and your project can choose another level
for each; what a renderer draws is in the rows below.

### Grey nodes {#grey-nodes}

A node that a chosen renderer does not draw is **grey** in the graph, with a
small mark (a screen with a line through it) before its name. The tooltip and
the Inspector say in which renderers, what happens there and what you can do.
It is not an error: you can edit the node, and it plays in the other renderers.
A node with an error keeps its red frame, grey or not.

- A node that contains such nodes is grey too, and its mark shows **how many**.
  Click the mark to go to the first one; click it again later for the next. The
  mark of an Effect node opens the effect's file.
- The cards and tiles of the root page show the same number for the graphs
  behind them.
- A renderer counts only when its engine is one of the effect's
  [target engines](editor-reference.md).
- A limit, or something that nobody has checked yet, does not make a node grey.
  The Inspector says it.
- Click the mark in the Inspector to open the Target Renderers page.

With no renderer chosen, no node is grey. A row that you
[switch off at the renderer's Feature Level](quality-lod.md#feature-levels) is
handled, so it is not grey for that renderer either.

### The table

<!-- renderer-table:begin -->

| Feature | Unreal Engine Deferred | Unreal Engine Forward | Unreal Engine Mobile | Unity URP | Unity Built-in | Godot Forward+ | Godot Mobile | Godot Compatibility |
| --- | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: |
| LIBERA FX Feature Level (1 minimal, 2 reduced, 3 full) | 3 | 3 | 1 | 3 | 2 | 3 | 2 | 1 |
| [CPU sprites](cpu-particles.md) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| [CPU models](cpu-particles.md) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| [Vertex Animation](vertex-animation.md) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| [CPU ribbons](ribbon-renderer.md) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| [CPU metaballs](render-graph.md) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| [GPU particles](gpu-particles.md) | ✓ | ✓ | ✗ (1) | ✓ | ✓ | ✓ | ✓ | ✗ |
| [Engine Material on a GPU metaball or GPU ribbon](engine-integration.md#engine-materials) | ✓ | ✓ | ✗\* (1) | ✓ | ✓ | △ (2) | △ (2) | ✗\* |
| [Fluids](fluid.md) | △ (3) | △ (3) | ✗\* (1) | ✓ | ✓ | ✓ | ✓ | ✗ |
| [Procedural Texture that stays the same](procedural-resources.md) | ✓ | ✓ | ✓ (4) | ✓ | ✓ | ✓ | ✓ | ✓ (4) |
| [Procedural Texture that moves](procedural-resources.md) | ✓ | ✓ | ✗ (5) | ✓ | ✓ | ✓ | ✓ | ✗ (5) |
| [Procedural Material](procedural-resources.md) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| [Opacity above 1 or below 0](procedural-resources.md#opacity-range) | △ (6) | △\* (6) | △\* (6) | ✓ (7) | ✓ (7) | ✓ | △ (8) | △\* (8) |
| [Soft particles (Depth Fade)](procedural-resources.md#soft-particles) | ✓ | ✓ | ✓ | ✓ (9) | ✓ | ✓ | ✓ | ✓ |
| [Decals](decal-renderer.md) | △ (10) | △ (10) | △ (10) | △ (11) | ✗\* (12) | △ (13) | △ (14) | △ (14) |
| [Fluid texture in a decal's material](decal-renderer.md#material) | ✓ | ✓ | ✗\* (1) | ✓ | ✗\* (12) | ✗ (15) | ✗ (15) | ✗\* (15) |
| [Lights](light-renderer.md) | ✓ | △ (16) | △ (17) | ✓ | △ (18) | ✓ | △ (16) | △ (19) |
| [Scene Depth collision](fields.md#collide-with-the-scene-scene-depth) | ✓ | ✓ | ✗\* | ✓ | ✓ | ✓ | ✓ | ✗\* |
| [Post Process](engine-integration.md#post-process) | ✓ | ✓ | ✓ | ✓ (20) | ✓ | ✓ | △ (21) | ✗\* |
| [Render Target: sprites](render-targets.md) | ✓ | ✓ | ✗\* | ✓ (20) | ✓ | ✓ | ✓ | ✗ |
| [Render Target: models, ribbons and metaballs](render-targets.md) | △ (22) | △ (22) | ✗\* | ✓ (20) | ✓ | ✓ | △ (23) | ✗ |
| [Distortion](render-targets.md) | ✓ | ✓ | ✗ | ✓ (20) | ✓ | ✓ | ✓ | ✗ |

1. Needs Shader Model 5.
2. The material must be a shader that includes libera_metaball.gdshaderinc. With any other material only the color is drawn.
3. The 2D surface is not hidden behind objects and not sorted with other transparent objects.
4. Plays from the picture file that the import makes.
5. Its materials read black, fully transparent, in its place. Use a texture without time and without connected inputs.
6. Above 1 the colour gets stronger, but nothing is taken away from what is behind. Below 0 nothing is drawn.
7. Needs HDR: a picture with 8 bits takes 0 to 1.
8. The picture takes 0 to 1 there.
9. Needs Depth Texture in the URP asset.
10. There is no Max angle: a decal shows on every surface in its box.
11. The URP renderer needs the Decal feature. An Engine Material follows Max angle only when its graph has Angle Fade on, and takes the decal's color only through a property named _LiberaDecalColor.
12. Unity's decals need URP.
13. With a Max angle of 90 or more a decal shows on every surface in its box. An Engine Material gives its textures and its color, not its shader.
14. Godot draws at most 8 decals on one mesh here: more need a floor of several meshes. With a Max angle of 90 or more a decal shows on every surface in its box. An Engine Material gives its textures and its color, not its shader.
15. The decal draws without the fluid.
16. While MSAA is on, a Fake light is an engine light.
17. Without Mobile Deferred a Fake light is drawn after translucent things and lights them too. An Engine Light needs a project setting.
18. An Engine Light gets weaker with the distance a little differently there: darker close to it, brighter towards the end.
19. A Fake light is an engine light there.
20. The URP renderer needs the LIBERA FX Post Process feature.
21. Light above 2 is cut.
22. Only unlit or translucent materials draw into the target.
23. Negative values and the depth test need Forward+.

<!-- renderer-table:end -->

The marks are [the same as above](#marks). Where a part is not drawn (✗), the other
parts of the effect play, unless a note says otherwise.

An engine of your own states its renderers in the
[same form](custom-engine.md#renderers).

**Settings that the editor cannot see.** Some parts also need a setting of the engine's project. The plugins look at it and warn:

* **Unity** looks at every quality level that an installed platform uses, not only at the one you work with: **Depth Texture** in its URP
  asset for soft particles, the **Decal** feature for decals, and the **LIBERA FX Post Process** feature for post process values and
  Render Targets. The warning names the levels. It comes once after the import of an effect, and once for all effects when you build,
  because a changed quality level imports nothing again. It looks at the asset's default renderer; a camera can use another one.
* **Unreal Engine** warns at the import of an effect when one of its Engine Materials reads the scene's base color, normal, roughness or
  another GBuffer value (**Scene Texture** node) and the effect was checked for Forward or Mobile, or the project uses Forward Shading:
  Unreal draws its default material there. Shader code in a **Custom** node is not looked into. It also warns for decals when the project
  uses Forward Shading without **DBuffer Decals**.
* **Godot** warns at the import when the project uses Compatibility, when it does so only for Android and iOS, and for Web when the
  project has an export preset for it (Android, iOS and Web are [not supported yet](engine-integration.md#platforms)).

### Check your renderers {#check-renderers}

Choose the renderers that your game can run with in **Settings → Project → Target
Renderers**. Choose every one that a player can get, also the one for old devices.
The editor then shows what is not drawn everywhere:

* A node that one of them does not draw is **grey**, with a crossed-out screen
  before its title. The tooltip says where, what happens there and what you can do.
  A group or particle that holds such nodes is grey too, with their number; a click
  goes to the next one.
* The node list and the menus show the same mark. You can add the node all the same.
* **Window → Graph problems** has a list **Not drawn everywhere** with all of them.
  They are not problems of the graph.
* The log has one line when you open an effect. The export adds one line for each
  renderer that leaves something out: how many nodes, and whether the effect starts.
  The export is never refused.
* The [command line](batch-conversion.md) prints the same lines (`--target-renderers`).

Some answers depend on more than the kind of node. A Procedural Texture counts as
one that moves when its picture changes with time or an input is connected. A soft
sprite, a Render Target, the Distortion slot, an Engine Material on a GPU metaball or
GPU ribbon, and a fluid's texture in a material each need a feature of their own.
The editor does not know the settings of your engine project: for the notes under the
table, look there.

## Notes {#notes}

* **Quality Tier and Quality Branch, Godot:** they use the tier the game passes
  (`LiberaFxQuality.set_tier`, or a player's own `quality_tier_override`; without one,
  the profile's default tier, then the project's default tier, else High, as in
  every engine).
* **Quality and LOD:** in every engine a render-target slot is one texture for
  the whole scene, so a card under it draws into it while any camera's band
  draws it. Unreal and Unity place decals the same way; Godot draws decals per
  camera like other cards. Godot gives LOD bands to one camera per reserved
  layer (`libera_fx/lod/view_layer_count`, default 8, within layers 1 to 20).
  LOD Fade (the transition window, #249) gives each view its own value (see
  [LOD Fade with several views](quality-lod.md#lod-fade-views)). Decals do not
  fade in any engine: they switch at once at the border. In Unreal a Scene
  Capture that renders on demand needs **Always Persist Rendering State** to get
  its own LOD Fade.
* **Live preview:** **Connect to LIBERA FX** finds LIBERA FX on this PC on
  Windows in all three engines; on other platforms paste the invitation
  ([platform scope](production-workflow.md#platform-scope)). Unreal draws in its
  LIBERA FX Preview tab, Godot in the editor's 3D viewport and Unity in the
  Scene view, both among the edited scene.
* **Effect statistics:** CPU time, CPU particles and the runtime's counters
  are the same everywhere. Godot also reports GPU particle slots and bytes
  (with fluid grids), ribbon vertices, CPU instances, fluid drops and skipped
  builds; of these only the skipped builds are checked. Unreal reports GPU particle
  slots, CPU instances, render bytes and skipped builds; fluid drops are only
  logged. Unity reports GPU particle slots (`GpuCapacity`) and skipped builds;
  fluid drops are only logged. No engine measures GPU time per effect.
* **Orientation for each camera (all engines):** sprites, models,
  ribbons and metaballs whose Render Graph reads the camera, sprites and models
  that sort by View Depth or Distance, and ribbons that face the camera are
  evaluated for each camera that draws them; one that does not is evaluated once
  for all. A CPU metaball is meshed again for each such camera, which costs about
  as much as another metaball. Decals and render-target slots are evaluated for
  one camera; a decal that reads the camera [says so](decal-renderer.md#one-camera) on its card, and once in the log when
  more than one camera draws it. In Godot's Compatibility renderer [sprites and models follow one camera too](godot-compatibility.md).
  Unreal makes one primitive per view, for up to 16 views. Godot makes one copy
  per camera on that camera's reserved LOD layer; a camera past the reserved
  layers does not draw them (logged once).
* **Render views (all engines):** decals follow the view in Godot only, and the lights of the engine in none. In Godot, sprites in a
  [render target slot](render-targets.md) follow it, but models, ribbons and metaballs in a slot do not, and neither does a slot of a camera
  whose Compositor belongs to the whole world.
* **Render views, Godot:** a scope in another view draws on that view's
  visibility layer (layers 29 to 32), and a tagged or mapped camera gets the
  layer in its cull mask. Game effects stay on their nodes' layers, so a view
  camera also shows them unless you take those layers out of its cull mask.
  At most four views other than Game; a fifth draws into Game, with a warning.
* **Large worlds, Unity and Godot:** the effect computes the same result
  anywhere, and the origin is added in double, but the engine then draws with
  single-precision world positions (Unity always, Godot in its standard
  builds): about 6 cm steps at 1,000 km, like the engine's own objects there.
  Unreal draws camera-relative in double. Fluid 3D volumes and Scene Depth in
  Unity, and the Fluid 3D raymarch in Godot, compose their transforms in float.
* **Movement of model particles:** with temporal anti-aliasing or motion blur the
  engine needs to know where a model was in the frame before, or a fast model
  leaves a faint trail. Unreal and Unity get it for every opaque or masked model
  particle. A movement inside the model (Vertex Animation, World Position Offset,
  a shader that moves vertices) is not included. Put an effect somewhere else with
  the discontinuity calls of [Game I/O](game-io.md), and it leaves no streak on
  the way. In Unity the movement is there from the second frame after a camera
  asks for motion vectors. URP goes on asking until the camera is made again, so
  its small cost stays when you switch temporal anti-aliasing off while the game
  runs. Godot cannot be told where a particle was: its models have no movement
  there, never a wrong one, and a fast opaque model can leave a trail with TAA.
  Without temporal anti-aliasing and motion blur nothing differs and nothing is
  spent.
* **Fluids, Unreal:** the Fluid 2D surface and the Fluid 3D volume are drawn
  after the scene and its motion blur, before bloom, exposure and tone mapping.
  In views without post processing, and where Unreal's mobile renderer runs with
  Shader Model 5 (not tested), they are laid on the finished picture instead:
  no exposure, bloom or tone curve. Below Shader Model 5 fluids are left out. GPU ribbons without a material follow the same rules.
  [Exposure compensation](fluid.md#exposure-compensation) takes the exposure out
  again; it changes the picture in Unreal, and in Unity
  with URP (Post Exposure). For materials see
  [Exposure compensation](procedural-resources.md#exposure-compensation). The 2D surface is not hidden behind scene objects and is
  not sorted with other transparent objects; Unity and Godot draw it as a
  scene mesh. The 3D volume is not hidden behind objects in any engine.
* **Mobile renderer, Unreal:** below Shader Model 5 GPU particles, fluids and
  what shows a fluid's texture are left out, and the other parts of the effect
  play. A Procedural Material that reads only the `FieldOutput` of a fluid stays, in
  still air. The game warns once for each effect. Render Targets, distortion and Scene
  Depth do not work there either. A
  Procedural Texture that no file shows is [left out too](procedural-resources.md#no-picture): its materials read black, fully transparent. The editor's
  preview of the mobile renderer shows the same: an effect that plays begins again
  when the preview changes. We test it on a Windows computer; phones are not supported yet (nobody has tried Unreal on a phone).
* **Compatibility renderer, Godot:** use Forward+ or Mobile. In Compatibility GPU
  particles, fluids and what shows a fluid's texture are left out, Scene Depth
  cannot be captured, and the other parts of the effect play. A Procedural Material
  that reads only the `FieldOutput` of a fluid stays, in still air. For headless runs see
  [A server without graphics](engine-integration.md#no-graphics).
  The import of an effect with such parts warns when the project uses
  Compatibility, also when only its Android, iOS or Web export presets do (Android, iOS and Web are not supported yet), and names
  them. The game warns when it plays one, and says when the computer fell back
  to Compatibility. A Procedural Texture
  that no file shows is [left out too](procedural-resources.md#no-picture): its materials read black, fully transparent.
  [What plays in Compatibility](godot-compatibility.md) lists it all. A ComputeOnly [topology backend](engine-integration.md#topology-backend)
  builds CPU particle topologies on the CPU there (the lines are the same).
* **Values for materials in Compatibility, Godot:** the [material parameters](material-parameters.md) of all CPU particles
  and Direct Draws on the screen share one picture, and the devices of that renderer promise only 4,096 rows of pixels.
  Draws past it show the defaults of the parameters, and the log says so once.
* **Named attributes in a GPU sprite's material, Unreal:** a particle of a mesh batch carries at most 156 numbers, the limit of
  Unreal. An effect whose Procedural Material reads an attribute behind them does not start, and the log says so. Use fewer named attributes.
* **A Procedural Texture larger than the graphics memory, Godot:** Godot does not tell a game how much graphics memory is left.
  Unreal and Unity refuse such a texture with its size and what there is; in Godot its creation fails.
* **Thousands of draws at once with Direct3D 12, Godot:** each draw takes places in a table of a fixed size. When it is full, Godot's log
  says "not enough room in the RESOURCES descriptor heap" and pictures are wrong. An effect with more than 4,000 CPU particle draws at
  once filled it. Raise the project setting `rendering/rendering_device/d3d12/max_resource_descriptors`, or use Vulkan.
* **Reloading the extension, Godot:** not supported (`reloadable = false`): unloading it with `GDExtensionManager` in a
  running game after effects have played crashes Godot, so restart Godot instead.
* **Bones moved by a `SkeletonModifier3D` (inverse kinematics), Godot:** a
  [bone slot](engine-integration.md#bone-slots) that names the bone gets its pose without the modifier. To include it, put a
  `BoneAttachment3D` on the bone, give the node a name of its own and use that name in the list. While a
  modifier is active, such a node is one frame late, because Godot moves it only after the frame. Without one it has the pose of the same frame.
  The same is true for an effect that is itself below a `BoneAttachment3D`.
* **Godot:** `Model Renderer` on GPU particles with a mesh that has LODs: the picture is right,
  but the whole Particle capacity goes through the vertex shader instead of only
  the live particles, because Godot cannot combine mesh LODs with a draw count
  from the GPU. Godot makes LODs when it imports a model: for a small particle
  mesh, turn **Generate LODs** off in the Import dock, or keep the capacity
  close to the number of live particles. LIBERA FX warns once per mesh when
  this comes to a million vertices or more in a draw, and
  `lod_models_drawing_capacity` in `get_statistics()` counts these draws.
* **Metaball surface space:** Unreal and Unity write the surface in world
  space with an identity object transform, so an Engine Material that reads
  object-space position or normal sees world space. Godot keeps it in effect
  space under the draw transform, moved so that its origin is the effect
  owner's position (the draw order's sort point).
* **Model space in an Engine Material, Unity:** the models of CPU particles and
  Direct Draw are written into one mesh in world space, so an Engine Material that
  reads the object-space position or normal sees world space. The particle's rotation,
  scale and position come from LIBERA FX's sub graphs or shader functions:
  [The model's own space](material-parameters.md#model-space). A mesh without
  **Read/Write**, or with a UV channel 6 of its own when the material reads
  parameters, is drawn one particle at a time and has the usual object space; the functions
  work there too. GPU particles in Unity, and all models in Unreal and Godot, are not affected.
* **Metaball Renderer or Ribbon Renderer on GPU particles, with an Engine Material, Godot:** Godot cannot write a mesh's
  vertices from the GPU, so the surface is fetched in the vertex shader. The
  Engine Material must be a `ShaderMaterial` whose shader includes
  `libera_metaball.gdshaderinc` and calls `LIBERA_METABALL_VERTEX` (see
  [Engine materials](engine-integration.md#engine-materials)); any other
  material, such as a `StandardMaterial3D`, is not used: the colour of the surface is drawn
  without light, and Godot warns once. Procedural Materials and
  the CPU Metaball and Ribbon Renderers take materials as usual.
* **Skipping unseen draws:** Unreal uses the renderer's own result, occlusion
  and every view included. Unity and Godot test the draw's culling box against
  camera frustums only, so an occluded draw is still built. Godot tests the
  current camera of every viewport that shows the effect's world. A viewport
  with updates disabled, a hidden window or a hidden SubViewportContainer does
  not count; one that updates *When Visible* or *Once* always counts, because
  Godot does not tell whether it draws. Unity's GPU cards are evaluated for
  any camera that sees them, even while skipped.
* **Post Process:** Every engine needs a [Post Process Controller](engine-integration.md#post-process-controller) in the scene. Unity draws it in the
  built-in pipeline and in URP with the features of **Add Post Process**. Godot draws it
  in Forward+ and Mobile, not in Compatibility. On Mobile light above 2 is cut,
  because the picture keeps no more, unless **HDR 2D** is on; below that both
  renderers show the same. Godot's Mobile renderer was tested on Windows; phones are not supported yet.
* **Render targets:** Unreal and Unity (built-in pipeline and URP with
  `LiberaFxPostProcessFeature`) draw CPU, GPU and Direct sprites with a
  Procedural or default material into their slot, and the
  module Distortion reads it. Under a Render Texture target, Unreal draws Model, Ribbon and
  Metaball renderers and Engine Material sprites into the slot with their own
  material,
  unlit or translucent only (emissive to RGB, opacity to A; a lit opaque
  material, such as an engine mesh's default, draws nothing there, logged
  once); a GPU particle Ribbon without a material draws the color of its points.
  Unity draws them into the slot with their own material (the slot blend is
  set on a material copy through its blend properties). Godot draws Model,
  Metaball and Ribbon renderers and Engine Material sprites into their slot
  through a layer view (their own Godot materials; signed values and the depth
  test need Forward+; a lit material
  gets the directional, omni and spot lights the camera sees, but no ambient light). Godot runs the module Distortion in Forward+ and
  Mobile on desktop; phones are not supported yet. All three keep **InUse** slots
  while something draws into them. Framebuffer renderers draw as usual
  everywhere.
* **Draw order:** Global Order becomes Unreal's translucency sort priority,
  Godot's materials' `render_priority` and Unity's render queue (3000 + Global
  Order); in Godot and Unity a non-zero Global Order draws with a copy of the
  material, so a shared Engine Material is not changed. Unreal and Unity sort
  by the centre of a draw's bounds, so a sorted draw's bounds are a box around
  the owner that contains the renderer's bounds (Unity shifts it 1 mm per
  stack place toward each camera): culling stays correct but is looser when
  particles move far from the owner. In Unreal a Ribbon renderer of GPU particles
  without a material draws after the scene's translucency, outside the order.
* **UV in your own materials:** LIBERA FX's V grows down on a sprite in every
  engine. A Unity material turns V for a flow of LIBERA FX on a sprite or an
  imported model; an Unreal or Godot material turns it for an image of the
  engine on a ribbon. See [UV](material-parameters.md#uv).
* **Mirrored models:** a model with a negative scale shows its outside. Each
  engine draws the mirrored models of a renderer in a draw of their own. For GPU
  particles it learns from the graphics card that there are some, so the first
  ones are inside out for a few frames. In Unity an imported mesh needs
  **Read/Write** in its import settings for this. Without it a mirrored model of
  a GPU particle stays inside out, and the log says so once.
* **Point Texture with an engine texture:** each engine sends the image's
  rows in the order its own UVs use (Unreal and Godot: top row at v = 0;
  Unity: bottom row at v = 0), so on an engine mesh the colours land where
  that engine draws the texture. On a shape built in the editor, whose UVs
  are the same everywhere, an engine texture is therefore upside down in
  Unreal and Godot compared with Unity. Procedural Textures read the same in
  every engine.
* **Decal renderer (all engines):** built in every engine. A pixel check
  (a decal against a marker model with the same footprint) passes in all
  three engines (Unity with URP). Unreal Engine has no Max angle: a decal projects on every surface in
  its box. Unity draws decals with URP only (a URP Decal Renderer Feature on
  the renderer); the built-in pipeline draws nothing and logs a warning once.
  In Unity decals of one Color share one copy of the material, over all effects;
  each further colour is a material, and so a draw, of its own. At most 256
  colours of one material show at a time: a decal past them takes the nearest
  colour in use, and the effect's statistics say so (`Unmerged`). An Engine Material
  receives the colour only through a
  Color property named `_LiberaDecalColor`; without that property it is not
  tinted. In Unreal Engine the default decal and an Engine Material get the
  colour through the material's Decal Color node. In Unity
  Max angle fades the decal out between 90 % of Max angle and Max angle. An
  Engine Material follows it only when its graph has **Angle Fade** on. Godot cannot
  tell surfaces facing away from the box, so a Max angle of 90 or more
  projects on every surface in the box; Godot takes a StandardMaterial3D's
  albedo, normal and emission textures and its albedo color, not its shader.
  Its Mobile and Compatibility renderers draw at most
  [8 decals on one mesh](decal-renderer.md#eight-decals); split a large floor to show more.
  For the same reason as its shader a Godot decal cannot show the texture of a
  [Fluid 2D](fluid.md): it draws without it, and a warning says so once.
  A LIBERA FX screen-space decal that works the same everywhere is planned
  (#173).
  A Decal Renderer on GPU particles places decals from rows read back from the GPU, so
  they trail the particles: 2 to 3 frames in Unreal Engine and Godot, and
  up to about 13 frames in Unity batch runs. A frame whose readback is not
  ready keeps the previous decals.
* **Sprites and decals without a material (all engines):** a sprite is
  a plain quad and a decal fills its whole box, both in the particle colour. The
  plain sprite draws with a Procedural Material that the compiler adds, so it
  behaves like one in every engine. No engine adds a shape of its own; a round look comes only
  from what the effect wires, such as a Procedural Texture.
* **Bright additive colours in Unity:** a colour above 1 needs **HDR** on in
  the URP Asset and on the camera; without it the colour is cut to 1 before
  its alpha counts, so bright additive particles turn white or grey.
* **Colour in Unity (Gamma projects):** colours match the other engines only in
  a project set to the Linear colour space. The runtime works in linear colour;
  in a Gamma project Unity converts and blends in gamma, so colours differ.
* **Bright colours in Unreal:** LIBERA FX hands over the same colour values in
  the three engines, but with its default settings Unreal's own colour grading
  makes bright, saturated colours deeper. The core of the flame in the sample
  *FlameInWind* gets more red and less green and blue than in Unity and Godot.
  For an equal look, set **Expand Gamut** and **Blue Correction** (Color
  Grading ▸ Misc) to 0 in the Post Process Volume: the core is then within
  about 1 % of the other engines. This was measured without a tone curve.
  Unreal's tone curve itself also changes bright colours: the white cross of the
  template **Critical hit** looks cream and its yellow ring orange. With **Tone
  Curve Amount** (Film) at 0 and a fixed exposure, both have the look of Unity
  and Godot. Most games keep the tone curve; judge the colours with your own
  post process settings.
* **The light of the scene on a Fluid 3D:** every engine gives the smoke its main directional light. The light from all around
  differs: Unity gives the smoke the ambient light of the scene, also that of a sky. Unreal has no way to read its sky light, and
  Godot none to read the light of a sky (an ambient color it can read), so the smoke uses the **light from all around** of its card
  there. In Unity the scene's light needs the built-in pipeline or URP. In Godot a project with physical light units
  does not tell its light. In both cases the smoke takes its own light, and the log says so once.
* **Filter and repeat of a texture:** in Unity and Unreal they are settings of the texture, and your own material follows them. A
  texture of Godot has no such settings: there the shader says how it is read, so set them in your shader or in the
  StandardMaterial3D.

## Soft particles {#soft-particles}

**Depth Fade** and **Camera Fade** in a Procedural Material work the same
everywhere: distances are metres, and where the scene depth cannot be read
Depth Fade is 1 (nothing fades) rather than a guess. Camera Fade needs no depth
and works wherever the material draws. How each engine
reads the depth:

* **Unreal:** the Procedural Material masters (`M_Procedural_*`) are
  translucent and read **Scene Depth** and **Pixel Depth**; centimetres become
  metres. The masters are generated by the editor on first use.
* **Unity:** the camera depth texture `_CameraDepthTexture`. In the built-in
  pipeline LIBERA FX turns on the camera's depth texture once a material with
  Depth Fade is bound. In URP turn on **Depth Texture** on the URP asset (or the
  camera); without it Depth Fade is 1. URP's Render Scale works (checked at
  0.5). In XR with single-pass instanced, sprites, Procedural Materials, models
  and Fluid 2D are made for both eyes, and Depth Fade reads the depth of its eye.
  This is not checked on a headset yet. Some things show in one eye only or at the
  same place for both eyes: GPU ribbons without a material, Fluid 3D, lights,
  distortion and radial blur. Use **Multi-pass** for those.
* **Godot:** the depth texture (`hint_depth_texture`) in Forward+, Mobile and
  Compatibility, converted with the inverse projection.
* **No scene:** the editor's preview, texture bakes and passes that draw into a
  render target read no depth, so both fades are 1 there.

## Opaque and masked materials {#opaque-masked}

A Procedural Material with **Opaque** or **Masked** [blending](procedural-resources.md#blending) draws the same shape in every engine,
with its masked edge at the same place. Differences:

* **Shadows:** nothing casts them until **Cast Shadows** is on at the card of a Model Renderer or a Metaball Renderer. Then an Opaque or a
  Masked material casts them in all three engines. An Engine Material does if it can: in Unity it needs a shadow pass (`ShadowCaster`).
* **Unity, built-in pipeline:** they do not appear in the camera's depth texture, so a soft particle in front of them does not fade on them.

## Fog {#fog}

An effect receives the fog of the scene in every engine, unless its Procedural Material has
[Receive Fog](procedural-resources.md#blending) off. Your own materials follow their own settings. Differences:

* **Unreal:** the engine lays the fog over Opaque and Masked materials together with the scene, so Receive Fog has an effect on Alpha and
  Additive only.
* **Unity:** the fog of the **Lighting** window, in the built-in pipeline and URP.
* **Godot:** the fog of the Environment. **Volumetric Fog** does not make Additive weaker, and in a picture with several cameras Additive
  takes the fog of the main camera's Environment.

## Units {#units}

Effects are authored in metres with X right, Y up and Z forward. Each engine
plays them in its own units and axes, and the runtime converts at the border,
so the same `.lfxp` looks the same size everywhere:

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| Units per metre | 100 (cm) | 1 | 1 |
| Effect X / Y / Z in the engine | Y / Z / X | X / Y / Z | X / Y / −Z |

* **Converted for you:** the Owner Matrix and Draw Matrix, World Position
  properties, Field shapes, queries and physics events, Point Sets from engine
  meshes, bones and sockets, procedural meshes, and spatial
  Input Properties set with **Set Property Spatial** (Unreal),
  `SetPropertySpatial` (Unity) or `set_property_spatial` (Godot).
  **Set Property Values** (Unreal; the call without a kind in the others) passes numbers through unchanged: use it for
  values that are not positions or directions.
* **Sprite size:** a sprite's size is metres from its Render Graph times the
  Draw Scale. In a particle system the Draw Matrix (and the owner's scale)
  moves and turns the sprites but does not resize them. A Direct Draw's sprite
  or metaball is one item placed by its Draw Matrix, so the matrix's scale
  sizes it too ([Direct Draw](direct-draw.md)). Models and their meshes scale
  with the Draw Matrix in both. This is the same in every engine.
* **Actor scale is a scale, not a unit conversion:** an owner scaled ×2 puts
  particles placed by the Draw Matrix twice as far apart and makes models
  twice as big, the same in every engine. Never set an Unreal actor's scale to
  100 (or 0.01) to "convert" units: the runtime already does, and the effect
  would come out 100 times bigger (or smaller).
* **Render Graphs see metres:** a Render Graph is evaluated in the effect's
  world in metres in every engine, so a camera-distance fade, a velocity
  stretch or a decal size reads the same numbers whatever the owner's scale
  and the engine's units. Decal and metaball sizes are metres. Soft particles
  (Depth Fade, Camera Fade) measure in metres too.
* **Fixed lengths in metres:** bounds padding (not scaled by the owner), one
  Draw Stack position (1 mm toward the camera) and ribbon widths become the
  engine's units the same way.
* **Debug draw is in the engine world:** a Debug Text or Debug Model Matrix is
  effect space; it is shown at the matching place in the engine's units and
  axes, and a Debug Text's size is metres.
* **Values the effect hands out are effect space:** Output Property values and
  root values are metres, Y up, relative to the effect's origin. A **World
  Position** is absolute and needs no origin. For the others,
  **Convert Effect To World** / **Effect Location To World** (Unreal) and
  `ConvertEffectToWorld` / `EffectPositionToWorld` (Unity) give them in the
  engine world. See [Game I/O](game-io.md).
* **One world, one basis:** effects that share a world (World Fields) must use
  the same axes and units per metre. If they do not, the engine warns once
  and the world uses the first effect's basis.
* **Where the table comes from:** each engine's axes and units are written in
  its engine definition (`coordinates` in `Assets/Engines/<engine>.json`). The
  editor converts engine meshes with it, and a test holds each engine's default
  to it. An engine of your own declares its space the same way
  ([Integrate into your own engine](custom-engine.md#engine-definition)).
* **A game with its own space** (a Z-up game, other units) changes the basis
  where the effect plays: Unity `LiberaFxEffect.CoordinateBasis`
  (Inspector or script, from the next Play), Unreal **Effect Axes** and
  **Host Units Per Metre** on the Libera Effect component (Details or
  Blueprint), Godot `set_coordinate_basis()` on the player before it plays.
  Effects are still authored in metres, Y up.

## Same feature, different call

These are not gaps. The engines do the same thing in their own way:

* **Script actions** (an `action.` Output Signal running game code): Unity
  `BindScriptAction`, Godot `bind_script_action`. In Unreal, handle the
  Output Signal in the Blueprint event **On Signal** (or with **Bind Signal**) and set the Input
  Property there. See [Game I/O](game-io.md).
* **Direct Draw meshes and textures in Godot** are bound with
  `set_mesh_binding` / `set_texture_binding`. See [Direct Draw](direct-draw.md).
* **Engine mesh Point Sets** convert each engine's native axes and units
  (Unreal Z-up cm left-handed, Unity Y-up m left-handed, Godot Y-up m
  right-handed) into effect space (Y-up m), so positions, normals, tangents,
  binormals, poses, morph deltas and **Point Set Weight** height behave identically across
  all three engines; mesh pivot placement depends on the asset. See
  [Point Sets](point-sets.md#use-engine-meshes).
