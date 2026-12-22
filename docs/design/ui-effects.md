# Effects in UI space (#125)

Status: design proposal, 2026-12-22. Nothing here is built. §1 says what must be settled before the RC.

The question: an effect made in metres shall play on a button, a gauge or a result screen. "A checkbox UI / 3D on the
effect, and hand over the top left and bottom right? With an orthographic view, 1 = 100 would make it far too big."

**The answer in short**

- The effect needs no UI / 3D checkbox. It stays in metres, Y up.
- The first way to draw it is a **texture with its own orthographic camera**, shown by a widget. The effect keeps the
  engine's ordinary basis there. 1 m = 100 units cannot make it too big, because the camera's height is given in metres
  too and grows by the same 100.
- Handing over a **pixel basis** (X right, Y down, N pixels per metre) is right only for drawing **directly** into the
  UI, which is a later step. It must not be used in the shared effect world (§2).
- The place that plays the effect decides its size. Only an effect that follows the rectangle (a frame that runs around
  a button) needs the rectangle's size, as an ordinary Input Property.

How sure each statement is: **[code]** was read in this repository at `96509bdef`; **[doc]** was read in the engine's
documentation or, for Unreal, in the 5.9 source; **[known]** is general knowledge of the engine that must be tried
before it is relied on. No engine was run for this document.

## 1. Before the RC, and what can wait

Nothing in the package format or the C ABI blocks UI effects. The parts that would have broken are already in:

| Part | State |
| --- | --- |
| Orthographic projection in the camera entry points (`libera_render_graph_set_view`, post process, frame inputs) | in, #124 **[code]** |
| Named views; `renderView` per scope, absent = `Game` | in, #127 / #128 **[code]** |
| A basis per host with signed axes and free units (`libera_spawnable_host_set_coordinate_basis`) | in; any axis may be negative, units 1e-9 to 1e9 **[code]** |
| Several effect worlds (`libera_effect_world_create`) | in the C ABI; the engine plugins do not offer the choice **[code]** |
| Clocks while the game is paused | in, #289 **[code]** |

**Settle before the RC: one name.** The view for this purpose is called `Menu`. It is public in the
packages (view name), in the plugins (`MenuCamera` in Unreal and Unity, `menu_camera_path` in Godot) and in the
documentation. A hit marker or a health bar is not a
menu. Keep `Menu`, or rename it to `UI` now. After the RC a rename needs an alias in packages and three plugins.
Recommendation: rename to `UI`.

**Decide before the RC, no code: two rules**, so that nothing published contradicts them later.

1. An effect is not marked as UI or 3D in the package. An "intended space" is only an editor setting for the preview.
2. The size of the UI rectangle reaches an effect as an ordinary **Input Property** in metres, not as a new node.

**Can wait, because it only adds:** the UI players in the three engines, a per-player "draw in this view" setting, a
separate effect world for UI, drawing directly into the UI, the orthographic preview, warnings for nodes that make no
sense in UI, correct alpha in textures (§4.2), samples and documentation.

## 2. Is the basis free for each effect?

**For one effect, yes. For the world it plays in, no.**

| Place | What was found |
| --- | --- |
| Value 100 in Unreal | Only a default: `HostUnitsPerMetre = 100` and `EffectAxes` are public properties of both components, and CPU and GPU drawing, LOD, soft particles and procedural materials read the effect's basis **[code]** |
| Remaining fixed numbers in Unreal | The bounds of a primitive are not updated for changes under 0.01 units; the material default `MetresPerUnit = 0.01` is overwritten for each effect; `LiberaEditorAssetAdapter.cpp:471` always reports 100 to the editor. All harmless for N pixels per metre above about 1 **[code]** |
| When it can change | Unity: from the next Play. Godot: `set_coordinate_basis` returns Busy while playing. So a widget that changes size must not do it through the basis **[code]** |
| **Shared effect world** | **One basis.** Fields, external shapes, queries and physics events use the basis of the **first** effect in the frame's list; others only get one warning **[code]** |
| Bounds, sort offset (1 mm per rank), sizes, velocities | converted with the effect's own basis **[code]** |
| LOD distance | distance from the camera to the anchor, divided by the effect's units. An orthographic camera therefore gives a constant that depends on where it stands, not on the size on screen **[code]** |
| Budget (#233) | ranks by priority, then by distance to the players' cameras. A UI effect standing far away is among the first to be cut. Give it a higher priority or the setting Never **[code]** |
| Soft particles | need the depth of a scene. A UI texture has none, so nothing fades; that is the documented rule for unknown depth, but whether each engine reports "far" for an empty texture must be tried |
| Shaders | none contains 100; sizes arrive converted or multiplied by the units **[code]** |

The shared world is the serious one. If a UI effect with 80 pixels per metre happens to be first in the list, the Fields
of the whole game are converted with 80 instead of 100. Unreal and Unity can take an effect out of the shared world
(`bUseSharedSimulation`, `useSharedSimulation`); no such switch was found in Godot. So:

- A UI effect that keeps the engine's basis (texture way) is safe in the shared world.
- A UI effect with a pixel basis (direct way) must not join it. It needs a second effect world for the UI.

Even with the same basis, World Fields reach every effect in the world. A UI effect standing at the world's origin
would feel the wind there. The UI stage should stand far from the game, or have its own effect world.

**One axis turned over.** X right, Y down, Z forward is `{1, -2, 3}`. It is valid, and angular values change sign
correctly **[code]**. It mirrors compared with the normal basis of Unity and Unreal; Godot's normal basis already
mirrors, so there `{1, -2, 3}` has the usual handedness and `{1, -2, -3}` the unusual one. Procedural models and metaballs turn their triangles round in all three engines, and
Unreal's ribbons do too **[code]**. Two costs or gaps remain:

- Unity turns instancing off for a matrix with a negative determinant, so every model becomes its own draw **[code]**.
- An engine mesh (not procedural) depends on the engine's own handling of negative scale. No test was found that plays
  a whole effect with a mirroring basis other than the engine's own.

With the texture way no axis is turned over: the camera looks at a Y-up stage and the widget shows the picture.

## 3. Size

### 3.1 Who decides

The player (the widget) has two modes. Both work in the UI's own layout units, so DPI, UI scale and window size are
handled by the engine's UI and not by LIBERA FX.

| Mode | Meaning | Use |
| --- | --- | --- |
| **Pixels per metre** (default 100) | 1 m is always N layout pixels; a larger rectangle shows more of the stage | hit markers, sparkles, icons: the same size everywhere |
| **Fit height** (H metres) | the rectangle's height shows H metres | a full-screen result effect, a portrait |

At 100, a 1 m effect is 100 pixels, about the size of an icon on a 1080-pixel screen. Fit width can come later. A
separate scale for X and Y should not be offered, because it squashes round particles.

For the texture way the two modes are one formula:

    camera height in metres = rectangle height in layout pixels / pixels per metre
    texture size            = rectangle size x UI scale, rounded up

- **Output resolution, not 3D resolution.** Dynamic resolution of the game must not touch the texture. This agrees with
  the issue.
- **Window changes** change the texture size and the camera height, not the basis; the effect keeps playing. While a
  window is dragged, round the texture up in steps so that it is not made again each frame.
- **Margin.** A glow reaches outside its button. The player needs a margin in layout pixels that enlarges the camera and
  the texture but not the layout rectangle.
- **Origin** at the centre of the rectangle, with an anchor setting for a corner. Aspect ratio, safe area and anchors on
  screen are the UI's own work.

The issue's other convention (normalised by the screen height, FHD pixels = normalised x 540) is "Fit height" with
H = 2 m on a full-screen widget. It does not need a rule of its own.

### 3.2 When the effect needs the rectangle

A frame that runs around a button of any size must know the size. Use an **Input Property** of type Vector2, by
convention named `UiSize`: width and height in metres, without the margin. The player sets it when a port with this name
exists and when the size changes. This needs no new node, format or ABI, and the author can test it by typing numbers.

Current Camera already gives the orthographic height and the aspect of a named view **[code]**, which is the size of the
picture. It is not enough here, because it includes the margin.

Top left and bottom right are not needed: with the origin at the centre they are plus and minus half of the size.

## 4. Drawing in each engine

### 4.1 The two ways

| | Texture with an orthographic camera | Directly into the UI |
| --- | --- | --- |
| What can be drawn | in principle everything the plugin draws: sprites, models with depth, ribbons, metaballs, GPU particles; exceptions below | only what is rebuilt for the UI: first CPU sprites and ribbons |
| Order between widgets, clipping, masks | like any image widget | like any UI element |
| Additive | needs correct alpha, see §4.2 | exact |
| Cost | one camera and one texture for each widget, and the effect is drawn twice (into the texture, then to the screen) | no texture; more work on the CPU |
| Work in the plugins | small | a new drawing path for each engine |

Many small effects should share one full-screen texture and one camera. They then lie in one layer of the UI, all above
or all below a given widget. Effects at different depths between widgets need one texture for each depth.

### 4.2 Alpha and additive drawing

A widget should show the texture as **premultiplied** colour: colour + background x (1 - alpha). Then additive light has
colour with alpha 0, and smoke has colour with alpha. This works only if the effect's drawing writes alpha that way.

- **Unity: not today.** `LiberaSprite.shader` and `LiberaProcedural.shader` use one blend for colour and alpha
  (`Blend SrcAlpha OneMinusSrcAlpha`, or `SrcAlpha One`). In a transparent texture the alpha becomes a x a, and additive
  sprites also write alpha, which darkens the background **[code]**. The fix is a separate blend for alpha.
- **Unreal:** `SceneColor (HDR)` gives inverse opacity in alpha **[doc]**, so the widget's material must invert it.
- **Godot:** a transparent SubViewport is reported to look dark with ordinary blending because its colour is
  premultiplied (a forum answer, not the manual). `CanvasItemMaterial` has a premultiplied mode **[doc]**. How additive
  3D materials write alpha must be tried.

**Bloom.** The game's bloom does not normally see the UI. Bloom inside the texture must also write alpha, or the glow is
cut off. Recommendation: no bloom in the first step. Authors draw the glow as a soft additive sprite.

### 4.3 Unreal: UMG and Slate

- *Texture:* a Scene Capture 2D, orthographic, transparent target, shown by a widget with a UI material. A tagged
  capture draws exactly its views **[code]**.
- *Limit found:* our own GPU pass (fluids, and GPU ribbons that do not draw as a material surface) hangs on the **Tonemap** pass
  (`LiberaGpuEffectRuntime.cpp:97`) **[code]**. A capture of scene colour, the one that has opacity, runs with post
  processing off **[doc]**. These draws are therefore expected to be missing. GPU sprites and models use engine
  instancing and are not affected by this.
- *Alpha after post processing* needs the project-wide setting Alpha Output **[doc]**. A plugin should not demand it.
- *Direct:* `SMeshWidget` takes meshes and instances with a UI material **[doc]**; `ICustomSlateElement` gives a render
  graph hook with the output texture **[doc]**. Our sprite materials are surface materials, so UI versions are needed.
  A free third-party renderer for the engine's own particles draws CPU sprites and ribbons only, which shows what this
  way can carry.

### 4.4 Unity: uGUI and UI Toolkit

- *Screen Space - Camera canvas:* the canvas is drawn by a camera at a distance **[doc]**. Effects can stand between
  canvases by sorting order, without a texture **[known]**. RectMask2D and masks do not clip them.
- *Screen Space - Overlay canvas:* drawn on top of the scene **[doc]**, so nothing of the scene can lie above it. Use a
  texture in a `RawImage`.
- *Direct in uGUI:* `CanvasRenderer.SetMesh` takes a readable mesh **[doc]**: CPU sprites and ribbons. GPU particles
  would have to be read back.
- *UI Toolkit:* a RenderTexture can be a background (`Background.FromRenderTexture`) **[doc]**. Direct drawing has to go
  through its mesh generation callback **[doc]**; its shaders are its own, so this comes last.
- URP keeps alpha through post processing only with **Alpha Processing** on **[doc]**. Without post processing on the UI
  camera it is not needed.

### 4.5 Godot: CanvasItem and CanvasLayer

- *Texture:* a SubViewport with `transparent_bg`, `own_world_3d` and an orthographic Camera3D, shown by a `TextureRect`
  with a premultiplied material. The properties exist **[doc]**. A world of its own also hides the effect from the
  game's cameras. The effect world of LIBERA FX is still the shared one under the tree's root **[code]**.
- *Direct:* the RenderingServer can draw a mesh or a **2D** MultiMesh on a canvas item **[doc]**. Our draws are 3D
  MultiMeshes with spatial shaders **[code]**, so canvas versions of the shaders are needed.
- *Glow* in 2D needs the project's HDR 2D setting **[doc]**.
- At most four views besides `Game` exist in one process **[code]**. All UI players must share one view.

### 4.6 Smallest first step

Each is one component or node that owns the camera, the texture, the size and the margin.

| Engine | First step | Proof |
| --- | --- | --- |
| Unreal | `ULiberaEffectWidget` (UMG): own capture and target, CPU and GPU sprites and models | a picture with an additive and an alpha sprite over a grey widget, at two DPI scales |
| Unity | `LiberaFxUiEffect` on a `RawImage`, with the separate alpha blend | the same, on an Overlay canvas |
| Godot | `LiberaEffectControl` (Control) with a SubViewport | the same |

These class names are proposals. Godot needs the least new code and is the best place to prove size, margin and alpha.

The components also need a **view override**: play this effect in view `UI`, although its scopes say `Game`. Without it
the author must set Render View in the effect, and one effect could not play in both places. The override belongs to the
player, not to the package, and replaces only `Game`.

## 5. What an author sees

- **Preview:** a switch 3D / UI in the preview. UI means an orthographic view from the front, a rectangle with editable
  width and height in pixels, pixels per metre, and a background that can be light, dark or a picture. No orthographic
  preview was found in the three editor packages today **[code]**. The choice is saved as editor data.
- **`UiSize`** follows the rectangle in the preview, so a frame effect can be tested by dragging it.
- **Nodes that make little sense in UI** are not forbidden, because the same effect may also play in the world. In the UI
  preview they get a note, not an error:

| Node or feature | In UI |
| --- | --- |
| Depth Fade, Soft distance | no scene behind; no fade |
| Collision with the scene, scene depth, engine meshes as shapes | nothing there to hit |
| Decals | no surface to land on |
| Lit materials | no lights on the stage; use unlit |
| Camera Fade, LOD distance, distance falloff | a constant, by where the camera stands |
| Camera Wrap, Camera Anchor | follow the UI camera; rarely wanted |
| Post Process card, Distortion slot | act on the texture or on nothing, never on the UI behind |
| World Fields | reach the effect if it shares the world; use Local Fields |

- **Depth inside the effect** works in the texture way. With an orthographic view a particle that flies toward the
  viewer does not grow. An author who wants that can choose a perspective camera; the stage plane then keeps its size.

## 6. Clocks

The settings exist **[code]**: Unreal **Use Real Time**, Unity **Use Unscaled Time**, Godot **Process Mode** and
**Ignore Time Scale**. The shared effect world runs while the game is paused.

- A UI player should have the unscaled clock **on by default**, the opposite of the 3D components, because pause menus
  are the common case. In Godot that is Process Mode Always and Ignore Time Scale.
- The camera must keep drawing too. Whether Unreal's scene capture and Godot's SubViewport do so in a paused game must
  be tried in the first step.
- An effect that nobody sees should cost nothing: a hidden or collapsed widget stops its camera, and the effect pauses.

## 7. Questions for the user

1. **The name of the view:** keep `Menu`, or `UI`? Recommended: `UI`, before the RC. It is the only one that is urgent.
2. **The default size:** 100 pixels per metre, or fitted to the rectangle's height? Recommended: 100 pixels per metre.
3. **Which engine first?** Recommended: Godot for the proof, then Unreal and Unity.
4. **Is a texture good enough for the first release of this feature?** It takes models and most GPU draws from the start,
   and costs a camera and a texture for each layer. Recommended: yes; direct drawing later, for screens with many small
   effects.

## 8. Order of work

1. Before the RC: question 1, and the two rules of §1.
2. View override on the players; separate alpha blend in Unity's shaders.
3. Godot player with size, margin and `UiSize`; pictures over a grey background; then Unreal and Unity.
4. Preview switch and notes on nodes; sample (a button frame that follows its size); documentation EN / JA; MCP.
5. Measure: 1, 10 and 50 UI effects, one texture each against one shared texture. The result decides on direct drawing.

## Sources

Unreal: [DPI scaling](https://dev.epicgames.com/documentation/en-us/unreal-engine/dpi-scaling-in-unreal-engine); 5.9
source `SMeshWidget.h`, `RenderingCommon.h`, `EngineTypes.h`, `RendererSettings.h`, `SceneCaptureRendering.cpp`;
[third-party UI renderer](https://forums.unrealengine.com/t/niagara-ui-renderer-free-plugin-for-ue4-ue5/211365).
Unity: [Canvas](https://docs.unity3d.com/Packages/com.unity.ugui@2.0/manual/UICanvas.html),
[Canvas Scaler](https://docs.unity3d.com/Packages/com.unity.ugui@2.0/manual/script-CanvasScaler.html),
[CanvasRenderer.SetMesh](https://docs.unity3d.com/6000.3/Documentation/ScriptReference/CanvasRenderer.SetMesh.html),
[MeshGenerationContext](https://docs.unity3d.com/6000.3/Documentation/ScriptReference/UIElements.MeshGenerationContext.html),
[Background.FromRenderTexture](https://docs.unity3d.com/6000.3/Documentation/ScriptReference/UIElements.Background.FromRenderTexture.html),
[URP asset](https://docs.unity3d.com/6000.3/Documentation/Manual/urp/universalrp-asset.html).
Godot: [Viewport](https://docs.godotengine.org/en/stable/classes/class_viewport.html),
[CanvasItemMaterial](https://docs.godotengine.org/en/stable/classes/class_canvasitemmaterial.html),
[RenderingServer](https://docs.godotengine.org/en/stable/classes/class_renderingserver.html),
[glow in 2D](https://docs.godotengine.org/en/stable/tutorials/3d/environment_and_post_processing.html),
[dark transparent SubViewport (forum)](https://forum.godotengine.org/t/subviewport-with-transparent-background-darkening-sprites/142900).
