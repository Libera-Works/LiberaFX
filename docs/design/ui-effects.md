# Effects in UI and in 2D games (#125)

Status: design, 2026-12-23. Decided by the user: no special view besides `Game`, the author gives a tag, and the game
says where the tag is drawn (§1). The public names in §2 are a proposal until the user has seen them. Nothing is built.

The question: an effect made in metres shall play on a button, a gauge, a result screen, or in a 2D game that is built
in pixels.

**The answer in short**

- An effect says nothing about UI, 2D or 3D. It stays in metres, Y up.
- The author may give a scope a **tag**: its Render View, any name the project chooses (`Button`, `Result`, `Hud`).
- The game adds a **View Place** for a tag: where on the screen, how large, and how many pixels one metre is (100 unless
  said otherwise). One call, with the same name and meaning in the three engines.
- A View Place is a picture made by its own orthographic camera. 1 m = 100 units cannot make an effect too big there,
  because the camera's height is given in metres too and grows by the same 100.
- Handing over a **pixel basis** (X right, Y down, N pixels per metre) is right only for drawing **directly** into the
  UI, which is a later step. It must not be used in the shared effect world (§3).

How sure each statement is: **[code]** was read in this repository at `96509bdef` or `ea56f2807`; **[doc]** was read in the engine's
documentation or, for Unreal, in the 5.9 source; **[known]** is general knowledge of the engine that must be tried
before it is relied on. No engine was run for this document.

## 1. What is decided, and what changes

**Decided (user, 2026-12-23)**

1. **`Game` is the only name with a meaning.** `Menu` is no longer special: a menu can be 3D, and a 2D game is not a
   menu. Render View already takes any name (1 to 32 letters, digits or `_`), so the project chooses its tags. The editor
   offers the names that the project already uses. A proposal to call the view `UI` was not taken, for the same reason.
2. **The place has the pixels, not the effect.** No checkbox and no format change. The same effect can play in the world
   and on a button.
3. **The texture way first** (§5.1), Godot first, then Unity and Unreal.

**What changes for existing projects**

| Was | Now |
| --- | --- |
| Render View `Menu` in an effect | Still valid, as a name like any other. The package does not change and need not be exported again |
| **Menu Camera** on the effect (Unreal, Unity `MenuCamera`; Godot `menu_camera_path`) | Gone, without a replacement of the same name. What was set there is not read any more. Call `SetCameraView("Menu", camera)` / `set_camera_view("Menu", path)`, or tag the camera (Unreal **Libera Render Views**, Unity `LiberaFxRenderViews`, Godot group `libera_view_Menu`) |
| An effect in the world with only `Game` | Nothing changes |
| A UI camera and render texture built by hand | Goes on working. A View Place does the same work and can replace it |

No sample and no past asset of ours uses `Menu` **[code]**.

**What is already in, and needs no change**

| Part | State |
| --- | --- |
| Orthographic projection in the camera entry points (`libera_render_graph_set_view`, post process, frame inputs) | in, #124 **[code]** |
| Named views; `renderView` per scope, absent = `Game` | in, #127 / #128 **[code]** |
| A basis per host with signed axes and free units (`libera_spawnable_host_set_coordinate_basis`) | in; any axis may be negative, units 1e-9 to 1e9 **[code]** |
| Several effect worlds (`libera_effect_world_create`) | in the C ABI; the engine plugins do not offer the choice **[code]** |
| Clocks while the game is paused | in, #289 **[code]** |

So nothing here needs a new package format or C ABI. What is public, and therefore settled before the RC, is the removal
of `Menu` and the names of §2.

## 2. The View Place

### 2.1 What it is

A rectangle of the screen that shows one tag. It owns an orthographic camera, a transparent picture and the image that
shows it. The camera looks at a **stage**: a spot in the game's world, far from the game, that belongs to this place
alone. The place draws the scopes whose Render View is its tag, and nothing else of the world.

There are two ways for an effect to be seen in it:

| | Who does what | For |
| --- | --- | --- |
| **The game puts it in** | `AddEffect(package)` makes an effect at the centre of the place and returns it. Its scopes with Render View `Game` are drawn in this place too, so **the author need not have given a tag** | a button, an icon, a result screen |
| **The game stands it there** | Any effect of the game with the tag is drawn when it stands on the stage. `PlaceToWorld(point)` gives the position in the world for a point of the place | many effects in one place: hit marks, a 2D game |

- Two places may have the same tag, for example ten buttons. Each has its own stage, so an effect shows only in its own
  place.
- An effect whose scopes have different tags still has **one** position. A hit that sparks in the world and flashes in a
  `Hud` place is therefore two effects, or its `Hud` group takes its position from **Current Camera** with the view `Hud`
  through a **Camera Anchor** card. That works today with one place for the tag.
- The place never takes clicks or touches; the button below it does.
- The place does not change an effect's clock. An effect for a pause menu needs its real-time setting (§7), and a 2D
  game wants the ordinary one.

### 2.2 The names

They follow [game-api.md](game-api.md) §3 and are added there when they are built. "Pixels" are the layout pixels of the
engine's UI, so DPI and UI scale stay the engine's work.

| Meaning | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| The place, also placed by hand in the engine's UI editor | `ULiberaViewPlace` (a User Widget) | `LiberaFxViewPlace` (component on a RectTransform, uGUI) | `LiberaFxViewPlace` (a Control) |
| **The call that adds one** | `ULiberaViewPlace::AddViewPlace(WorldContext, Parent, View, Position, Size, PixelsPerMetre = 100)` | `LiberaFxViewPlace.AddViewPlace(parent, view, position, size, pixelsPerMetre = 100)` | `LiberaFxViewPlace.add_view_place(parent, view, position, size, pixels_per_metre = 100.0)` |
| … its parent | `UPanelWidget*`; none = the player's screen | `RectTransform` in a Canvas; required | `Node`: a Control, CanvasLayer or Node2D; required |
| … position and size | `FVector2D` | `Vector2` | `Vector2` |
| Tag | `View` | `View` | `view` |
| Pixels per metre | `PixelsPerMetre` | `PixelsPerMetre` | `pixels_per_metre` |
| Or: the rectangle's height in metres; 0 = off, else it wins | `HeightInMetres` | `HeightInMetres` | `height_in_metres` |
| Room around the rectangle for a glow, in pixels (0) | `Margin` | `Margin` | `margin` |
| Put an effect in | `AddEffect(Package)` → `ULiberaEffectComponent*` | `AddEffect(package)` → `LiberaFxEffect` | `add_effect(package)` → `LiberaFxEffect` |
| A point of the place as a position in the world | `PlaceToWorld(Point)` → `FVector` | `PlaceToWorld(point)` → `Vector3` | `place_to_world(point)` → `Vector3` |
| Follow the 2D camera (§2.4) | – | – | `follow_canvas` (off) |

- **Position** is the top left corner in the parent, X right and Y down, in all three engines, although a RectTransform
  counts Y up: the call converts it once. After the call the place is an ordinary widget and is moved, anchored and
  removed like any other. **Size (0, 0)** fills the parent.
- **Points** of `PlaceToWorld` are counted from the place's top left corner, in the same pixels.
- **Which one lies above** is the order of the engine's UI: the order of widgets, canvases or `z_index`. The call takes
  no third number for it. Depth *inside* an effect works as in 3D.
- **A wrong tag** (empty, `Game`, or not a valid name) and a missing parent are refused with one message, and the call
  returns nothing.
- **`AddEffect` plays the effect at once**, as an effect with Auto Play does; `Stop()` and `Play()` on the returned effect do the rest.
- **Removing** the place removes the effects added with `AddEffect`. Effects of the game that only stood on its stage stay.
- A static function named like the class's own purpose reads twice in Godot and Unity
  (`LiberaFxViewPlace.add_view_place`). It is kept so that the call has one name in all three.

### 2.3 Examples

**A button** (Godot). The glow is 40 pixels wider than the button on each side. The effect was made without any tag.

```gdscript
var place := LiberaFxViewPlace.add_view_place(button, "Button", Vector2.ZERO, button.size)
place.margin = 40
var glow := place.add_effect(preload("res://fx/button_glow.lvfxp"))
button.pressed.connect(func(): glow.send_signal("Pressed"))
```

**A result screen** (Unity). The place fills the panel, and its height is always 2 m, on a phone and on a television.

```csharp
var place = LiberaFxViewPlace.AddViewPlace(resultPanel, "Result", Vector2.zero, Vector2.zero);
place.HeightInMetres = 2;
var confetti = place.AddEffect(confettiAsset);
confetti.UseUnscaledTime = true;   // the game is paused behind the result
```

**The same in Unreal** (C++; in Blueprint the node is **Add View Place**).

```cpp
auto* Place = ULiberaViewPlace::AddViewPlace(this, nullptr, TEXT("Result"), FVector2D::ZeroVector, FVector2D::ZeroVector);
Place->HeightInMetres = 2;
auto* Confetti = Place->AddEffect(ConfettiAsset);
```

**A 2D game** (Godot). One place for the whole screen; the game stands its effects at 2D positions.

```gdscript
# once, in the level: between the actors (z_index 0) and the foreground (z_index 10)
var place := LiberaFxViewPlace.add_view_place(level, "Battle", Vector2.ZERO, Vector2.ZERO)
place.follow_canvas = true
place.z_index = 5

# at each hit
hit.position = place.place_to_world(enemy.global_position)
hit.restart()
```

Here `hit` is a `LiberaFxEffect` of the level whose author gave the tag `Battle`.

### 2.4 Does a 2D game want the place to move with its Camera2D?

**The rectangle no, the camera behind it yes.** Both simple answers are wrong:

- If the place were an ordinary child of the level, it would scroll away with it. It would have to be as large as the
  level, and so would its picture.
- If it stood still on the screen with a still camera, an effect at an enemy would have to be moved against the scrolling
  every frame. The effect would believe that it moves: trails would bend, Inherit Velocity would add the camera's speed, and
  smoke left behind would stick to the screen.

With `follow_canvas` on, the rectangle always covers the screen, and the stage camera makes the same movement, zoom and
rotation as the canvas (the inverse of the viewport's canvas transform), in the same frame. Then

- 1 canvas pixel is always 1 / `pixels_per_metre` metres, and an effect that stands still in the level stands still in
  metres. Trails, velocities and World Fields are right.
- the picture is never larger than the screen, however large the level is;
- zooming in makes the effect larger and stays sharp, because the camera's height changes and not the picture's scale;
- the points of `place_to_world` are positions in the level (`global_position`), not on the screen;
- position and size of the place are not used: it is always the whole screen.

**Tested in Godot 4.8, in the three renderers:** a Camera2D jumped between four views (moved, zoomed 2x, zoomed 0.75x and turned by 0.35
radians). A point of the level stayed within 0.03 pixels of its place on the screen. With a smoothed camera (idle and physics step)
a drawn square was in the right place in every frame; no frame came late.

The effects of one place lie in one layer between the sprites. Effects behind *and* in front of the actors need two
places with two tags. Sorting an effect between two single actors by their Y position is not possible this way; that
needs direct drawing (§5.1). A `CanvasLayer` with its own movement (parallax) needs a place in that layer.

**Unity and Unreal need no such setting.** Their 2D games are a 3D world seen by an orthographic camera, so an effect
stands in it in the ordinary way, in the `Game` view, and the camera moves over it **[known]**. A sprite of 100 pixels per
unit is exactly 1 m for 100 pixels in Unity. What must be tried there is the order between effects and the 2D sprites'
sorting layers. Their View Place is for UI only.

### 2.5 What has to be built for it

- **An effect of a place has a tag from outside.** `AddEffect` tells the effect to draw its `Game` scopes in the place's
  view. This belongs to the player, not to the package, and is not public by itself.
- **The stages.** Each place takes the next free spot, 200 m apart (a place of 4000 pixels shows 40 m; a larger one takes
  more spots), away from the game. Far enough that the game's local lights and ranges do not reach it, near enough that a
  float still resolves less than 1 mm. A directional light and World Fields without a range do reach it (§3).
- **The camera of a view.** An effect made by `AddEffect` gets its own place's camera. For other effects Godot keeps one
  camera for each view in the process **[code]**: with several places for one tag, Facing and sorting come from the first.
  All place cameras look in the same direction, so sprites still face each of them. Camera Anchor and Camera Wrap follow the
  first place only.
- **Godot has four views besides `Game`** in one process **[code]**. That limits the tags, not the places. A fifth tag
  draws as `Game` and is logged today; a place must refuse it with a message instead.
- **Budget (#233)** ranks by the distance to the player's camera, and a stage is far away. An effect in a place counts
  with the distance to its place's camera.
- **The size.** An effect that runs around the rectangle can ask for it (§4.2).

## 3. Is the basis free for each effect?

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
would feel the wind there. The stages stand far from the game (§2.5); a Field without a range still reaches them.

**One axis turned over.** X right, Y down, Z forward is `{1, -2, 3}`. It is valid, and angular values change sign
correctly **[code]**. It mirrors compared with the normal basis of Unity and Unreal; Godot's normal basis already
mirrors, so there `{1, -2, 3}` has the usual handedness and `{1, -2, -3}` the unusual one. Procedural models and metaballs turn their triangles round in all three engines, and
Unreal's ribbons do too **[code]**. Two costs or gaps remain:

- Unity turns instancing off for a matrix with a negative determinant, so every model becomes its own draw **[code]**.
- An engine mesh (not procedural) depends on the engine's own handling of negative scale. No test was found that plays
  a whole effect with a mirroring basis other than the engine's own.

With the texture way no axis is turned over: the camera looks at a Y-up stage and the widget shows the picture.

## 4. Size

### 4.1 Who decides

The View Place has two modes. Both work in the UI's own layout units, so DPI, UI scale and window size are
handled by the engine's UI and not by LIBERA FX.

| Mode | Meaning | Use |
| --- | --- | --- |
| **Pixels per metre** (default 100) | 1 m is always N layout pixels; a larger rectangle shows more of the stage | hit markers, sparkles, icons: the same size everywhere |
| **Height in metres** (H) | the rectangle's height shows H metres | a full-screen result effect, a portrait |

At 100, a 1 m effect is 100 pixels, about the size of an icon on a 1080-pixel screen. Fit width can come later. A
separate scale for X and Y should not be offered, because it squashes round particles.

For the texture way the two modes are one formula:

    camera height in metres = rectangle height in layout pixels / pixels per metre
    texture size            = rectangle size x UI scale, rounded up

- **Output resolution, not 3D resolution.** Dynamic resolution of the game must not touch the texture. This agrees with
  the issue.
- **Window changes** change the texture size and the camera height, not the basis; the effect keeps playing. While a
  window is dragged, round the texture up in steps so that it is not made again each frame.
- **Margin.** A glow reaches outside its button. The place has a margin in layout pixels that enlarges the camera and
  the texture but not the layout rectangle.
- **Origin** of an effect from `AddEffect`: the centre of the rectangle; its position can be changed afterwards. Aspect ratio, safe area and anchors on
  screen are the UI's own work.

The issue's other convention (normalised by the screen height, FHD pixels = normalised x 540) is "Height in metres" with
H = 2 on a full-screen place. It does not need a rule of its own.

### 4.2 When the effect needs the rectangle

A frame that runs around a button of any size must know the size. Use an **Input Property** of type Vector2, by
convention named `PlaceSize`: width and height in metres, without the margin. The place sets it for the
effects of `AddEffect` when a port with this name exists and when the size changes. This needs no new node, format or ABI, and the author can test it by typing numbers.

Current Camera already gives the orthographic height and the aspect of a named view **[code]**, which is the size of the
picture. It is not enough here, because it includes the margin.

Top left and bottom right are not needed: with the origin at the centre they are plus and minus half of the size.

## 5. Drawing in each engine

### 5.1 The two ways

| | Texture with an orthographic camera | Directly into the UI |
| --- | --- | --- |
| What can be drawn | in principle everything the plugin draws: sprites, models with depth, ribbons, metaballs, GPU particles; exceptions below | only what is rebuilt for the UI: first CPU sprites and ribbons |
| Order between widgets, clipping, masks | like any image widget | like any UI element |
| Additive | needs correct alpha, see §5.2 | exact |
| Cost | one camera and one texture for each widget, and the effect is drawn twice (into the texture, then to the screen) | no texture; more work on the CPU |
| Work in the plugins | small | a new drawing path for each engine |

Many small effects should share one full-screen texture and one camera. They then lie in one layer of the UI, all above
or all below a given widget. Effects at different depths between widgets need one texture for each depth.

### 5.2 Alpha and additive drawing

A widget should show the texture as **premultiplied** colour: colour + background x (1 - alpha). Then additive light has
colour with alpha 0, and smoke has colour with alpha. This works only if the effect's drawing writes alpha that way.

- **Unity: not today.** `LiberaSprite.shader` and `LiberaProcedural.shader` use one blend for colour and alpha
  (`Blend SrcAlpha OneMinusSrcAlpha`, or `SrcAlpha One`). In a transparent texture the alpha becomes a x a, and additive
  sprites also write alpha, which darkens the background **[code]**. The fix is a separate blend for alpha.
- **Unreal:** `SceneColor (HDR)` gives inverse opacity in alpha **[doc]**, so the widget's material must invert it.
- **Godot:** a transparent SubViewport is reported to look dark with ordinary blending because its colour is
  premultiplied (a forum answer, not the manual). `CanvasItemMaterial` has a premultiplied mode **[doc]**. Tried in Godot
  4.8 (Forward+) with a hit mark, smoke and fire over dark, grey and light, against the same effects in the 3D scene:

  | How the texture is shown | Mean difference to the 3D scene (0 to 1): hit mark, smoke, fire |
  |---|---|
  | as an ordinary image | 0.081, 0.006, 0.014: light and glow are mostly lost |
  | premultiplied | 0.090, 0.006, 0.009: light is too strong, smoke gets a light rim |
  | premultiplied, additive sprites write alpha 0 | 0.094, 0.006, 0.011: light never darkens, but is still too strong |
  | the same, added in linear light by a shader that reads the screen | 0.0004, 0.0001, 0.0001: the same picture |

  **The rule: a place looks like the same effect in the 3D scene of the renderer it runs in.** So the place adds colours the
  way that 3D scene does. One shader serves all; it reads the screen only where the canvas adds in another way:

  | Renderer | The 3D scene adds | The canvas adds | The place |
  |---|---|---|---|
  | Forward+, Mobile | linear light | sRGB values | reads what is behind it and adds linear light: a copy of its rectangle |
  | Forward+, Mobile with HDR 2D | linear light | linear light | premultiplied blending, no copy |
  | Compatibility | sRGB values | sRGB values | premultiplied blending, no copy |

  `view_place_smoke` (Godot 4.8) compares the place with the 3D scene in each renderer, with the same limits for all: a mean
  difference of 0.003 and 4 steps of 255. Hit mark, smoke, fire, and a hit mark over a soft grey quad, at UI scales 1 and 1.5;
  in Compatibility, where procedural textures do not play, only the first and the last:

  | Renderer | Largest mean difference | Largest difference in steps of 255 |
  |---|---|---|
  | Forward+ | 0.0005 | 3 |
  | Mobile (the picture has HDR 2D: an ordinary one has 2 bits of opacity there) | 0.0012 | 3 |
  | Compatibility | 0.0027 | 4 |

  **Additive light without opacity.** Only on the layer of a tag, an additive material of LIBERA FX draws with premultiplied
  blending and alpha 0 (`surface::inView`). Effects of the view `Game` keep their shader. In the 3D scene a tagged view looks
  the same: at most 1 step of 255 in Forward+ and Compatibility and 3 in Mobile, which is the rounding of 8 bits.
  Differences remain in fog only: Compatibility gives such light no fog, and Mobile cuts light brighter than 2 off before
  the fog instead of after it. A place has no fog. An additive **Engine Material** still writes its opacity and
  darkens what is behind the place.

**Bloom.** The game's bloom does not normally see the UI. Bloom inside the texture must also write alpha, or the glow is
cut off. Recommendation: no bloom in the first step. Authors draw the glow as a soft additive sprite.

### 5.3 Unreal: UMG and Slate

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

### 5.4 Unity: uGUI and UI Toolkit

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

### 5.5 Godot: CanvasItem and CanvasLayer

- *Texture:* a SubViewport with `transparent_bg` and an orthographic Camera3D, shown by a canvas item with
  the shader of §5.2 that adds in linear light. It shares the game's 3D world (no `own_world_3d`): an effect of
  the game with the tag must be visible in it. The camera's cull mask has only the tag's layer, and its own Environment
  keeps the game's sky and fog out.
- *The copy of the screen.* Godot copies the whole screen once for each canvas, before the first item that reads it, and not
  again **[code]**. A second place would then show the screen without the button drawn since. A shared copy is right only if
  nothing is drawn between two places, and Godot offers no way to know that. So each place copies its own rectangle
  (`canvas_item_set_copy_to_backbuffer`), also in a `CanvasLayer`; the smoke test has three places over each other with a
  button and a title between them. Each copy ends a render pass. With HDR 2D there is none. In a `CanvasGroup`, or under
  a parent with Clip Children, Godot does not copy, and the place looks wrong **[code]**.
- *Asleep.* A place that is hidden, off the screen, or without a playing effect draws no picture, no item and no copy.
- *Cameras.* Of all places an effect is drawn only for the one it stands in. So many places with one tag do not multiply its
  cards, and a place needs none of the 8 camera layers (`libera_fx/lod/view_layer_count`) that quality, LOD and
  camera-dependent cards need for the game's own cameras. Twelve places at once are tested, also when the game's
  cameras have every layer. A camera of the game without a layer is named in a warning.
- *3D fluids* are marched along the rays of the camera, which are parallel in a place. Tested against a camera 150 m away.
  Post Process and Distortion are left out with a message (§6).
- *Direct:* the RenderingServer can draw a mesh or a **2D** MultiMesh on a canvas item **[doc]**. Our draws are 3D
  MultiMeshes with spatial shaders **[code]**, so canvas versions of the shaders are needed.
- *Glow* in 2D needs the project's HDR 2D setting **[doc]**.
- At most four views besides `Game` exist in one process **[code]**, so a project has at most four tags (§2.5).

### 5.6 Smallest first step

The View Place of §2 with the pixel size, the margin and `AddEffect`.

| Engine | First step | Proof |
| --- | --- | --- |
| Godot | `LiberaFxViewPlace` (Control) with a SubViewport; then `follow_canvas` | a picture with an additive and an alpha sprite over a grey control, at two UI scales; a trail that stays in place while a Camera2D moves and zooms |
| Unity | `LiberaFxViewPlace` with a `RawImage`, and the separate alpha blend | the first picture, on an Overlay canvas |
| Unreal | `ULiberaViewPlace` with its own capture and target, CPU and GPU sprites and models | the first picture, at two DPI scales |

Godot needs the least new code and is the best place to prove size, margin and alpha. To be tried there and in Unreal: a
User Widget written in C++ appears in the designer's palette, and a place inside a Unity prefab finds its stage again.

## 6. What an author sees

- **Render View** is a list of the tags the project already uses, with `Game` first, and takes a new name.
- **Preview:** a switch 3D / 2D in the preview. 2D means an orthographic view from the front, a rectangle with editable
  width and height in pixels, pixels per metre, and a background that can be light, dark or a picture. No orthographic
  preview was found in the three editor packages today **[code]**. The choice is saved as editor data.
- **`PlaceSize`** follows the rectangle in the preview, so a frame effect can be tested by dragging it.
- **Nodes that make little sense in UI** are not forbidden, because the same effect may also play in the world. In the 2D
  preview they get a note, not an error:

| Node or feature | In a View Place |
| --- | --- |
| Depth Fade, Soft distance | no scene behind; no fade |
| Collision with the scene, scene depth, engine meshes as shapes | nothing there to hit |
| Decals | no surface to land on |
| Lit materials | no lights on the stage; use unlit |
| Camera Fade, LOD distance, distance falloff | a constant, by where the camera stands |
| Camera Wrap, Camera Anchor | follow the UI camera; rarely wanted |
| Post Process card, Distortion slot | do nothing to the UI behind; the place says so once for each effect |
| World Fields | reach the effect if it shares the world; use Local Fields |

- **An effect that is cut** at the edge of its rectangle should be seen while it is made, not in the game: the 2D preview
  shows the rectangle and the margin as lines and draws the effect beyond them. In the engine's editor no effect plays in a
  place, so there is nothing to compare. A development build could compare the drawn bounds with the picture, but bounds are
  larger than what is seen (a soft sprite is empty at its corners), so such a hint would often be wrong.
- **Depth inside the effect** works in the texture way. With an orthographic view a particle that flies toward the
  viewer does not grow. An author who wants that can choose a perspective camera; the stage plane then keeps its size.

## 7. Clocks

The settings exist **[code]**: Unreal **Use Real Time**, Unity **Use Unscaled Time**, Godot **Process Mode** and
**Ignore Time Scale**. The shared effect world runs while the game is paused.

- A View Place leaves the clock to the effect: a pause menu needs the real one, a 2D game the scaled one, and both use the
  same class. An effect placed by hand saves the setting; one made by `AddEffect` gets it in code (§2.3).
- The camera must keep drawing too. In Godot it does: in a paused game a place goes on drawing and follows its UI, and an
  effect moves when its Process Mode is Always (tested). Unreal's scene capture must be tried.
- An effect that nobody sees should cost nothing: a hidden or collapsed widget stops its camera, and the effect pauses.

## 8. Questions for the user

Settled 2026-12-23: no special view name, a tag instead; 100 pixels per metre, or a height in metres; Godot first; the
texture way for the first release. Open:

1. **The names of §2.2**, above all *View Place* and `AddViewPlace`.
2. **Position without a third number.** The idea was (tag, xyz, size). Proposed is x and y, because which one lies above is
   already the business of each engine's UI. A z would be a second order beside it.

## 9. Order of work

1. `Menu` and Menu Camera are removed; the editor offers the project's tags. No name of §2 is needed for this.
2. The names of §2.2 are confirmed and go into game-api.md §3.
3. Godot's View Place with size, margin, `AddEffect` and `PlaceSize`, then `follow_canvas`; then Unity with the separate alpha
   blend, and Unreal.
4. Preview switch and notes on nodes; sample (a button frame that follows its size); documentation EN / JA; MCP.
5. Measure: 1, 10 and 50 places with one effect each, against one place with all of them. The result decides on direct drawing.

What Godot needs a quiet machine for (GPU and CPU time of a frame, Forward+ and Mobile, 1920x1080 and 3840x2160):

- no place in the project; ten places asleep (must equal none); one awake; ten awake, each 300 x 200;
- one place over the whole screen, and `follow_canvas`: the picture and the copy are largest there;
- the same with HDR 2D, which has no copy: the difference is the price of the copies and of the render passes they end;
- ten effects in ten places against ten in one place;
- a rectangle that changes size every frame: how often the picture is made again;
- a directional light with shadows in the game: whether the pictures draw its shadows again.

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
