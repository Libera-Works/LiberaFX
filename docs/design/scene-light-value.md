# The main light of the scene as a value (#529)

Status: **design, 2027-01-02**. Nothing is built. Section 6 has the question for the user.

Shading a cloud or smoke on a flat sheet needs the direction and the color of the light. Today the author writes both by hand, and the picture stays as it
is when the scene's light moves.

**In short:** the light is a value that the engine writes once per frame, as it writes the camera. It is not something that a shader reads from
the engine's own light code. One card, **Scene Light**, gives **Direction** and **Color**; the material reads them like any other value.

## 1. What each engine can give inside a material

From the engines' documented shader interfaces; not run for this page. LIBERA FX's own materials are all unlit.

| | Unlit material | Lit material (an Engine Material) |
|---|---|---|
| **Unreal** | The Sky Atmosphere nodes, for a light that is marked as an atmosphere light only. Else constants of the view, which are no interface for plugins and are not there in every pass that LIBERA FX draws in | The engine lights it. A material graph cannot read the light itself |
| **Unity, built-in** | The constants of the main light are only right in passes that ask for lighting (`ForwardBase`). An unlit pass has the values of the draw before | The engine lights it |
| **Unity, URP** | The main light's constants, per camera | The same, and the engine lights it |
| **Unity, HDRP** | Needs a copy of the pipeline's light loop | The engine lights it |
| **Godot** | Nothing: an `unshaded` material never runs `light()` | `light()` runs once for each light, after `fragment()`. The color of the surface cannot read it before |

So there is no common form in the shader. Each way would need its own code, and two of them a copy of the engine's.

## 2. What each engine gives outside of the material

A lit Fluid 3D already asks for the same thing, once per frame and world: `LiberaSceneLight.cpp`, `LiberaSceneLight.cs` and
`LiberaFxGodotSceneLight.cpp` (rules in [fluid-3d-light.md](fluid-3d-light.md) section 4). This needs no new way into an engine:

| | Light | Not included |
|---|---|---|
| Unreal | the brightest directional light of the level | the color that the atmosphere gives it |
| Unity, built-in and URP | the Sun Source, else the brightest directional light | |
| Unity, HDRP and a pipeline of your own | **cannot be read**: its light has other units | everything |
| Godot | the brightest visible `DirectionalLight3D` | with physical light units, and without a 3D world: everything |

In no engine: shadows (whether the place is in the shade), cookies and light functions, point and spot lights.

**The meaning is the same in the three:** Color is the linear light that a white matte surface facing the light shows. A cloud painted with
`picture × Color × Dot` is then as bright as a white wall beside it, at any exposure.

## 3. The smallest form

- **A card Scene Light** in the Effect Graph, beside Current Camera. Outputs: **Direction** (Vector3, towards the light, length 1, LIBERA's axes of the world)
  and **Color** (Vector3, linear, brightness included).
- **Two settings, Direction and Color**, are the default values of its two ports. The editor's picture uses them, and so does a pipeline whose
  light cannot be read: the engine then writes nothing, and the log says so once. The author always sees a lit cloud, never a black one.
- **A scene without a directional light:** Color is 0, as it is for every other object there.
- The game can name a light on the component. That property exists (`FluidLight`, `fluid_light`). It takes the name `SceneLight` / `scene_light`, for fluids
  and for this.
- **No new step in the pixel program and no new constant of a draw.** An effect without the card pays nothing. With it: one look at the cached light and two
  written values per play and frame.

The issue asks whether a node that reads values today can do it. Current Camera is the nearest, but it gives a value for each view and the light has none, so
its View setting would mean nothing for two of its outputs. A card of its own is clearer, and the code is that of the camera's ports.

## 4. How an author uses it

| For | Connect |
|---|---|
| A cloud with relief, per pixel | In the material: height → **Normal Map** → **Normal** of the material; **Surface Normal** (World) → **Dot** with the direction. Direction and Color come through **Particle Param**, set by **Set Material Param** |
| A lit Engine Material's own effect | The port **World Direction** of the Render Output ([material-axes.md](material-axes.md) section 2) turns it to the engine's axes |
| The light on the sheet, one value for a sprite | Current Camera → inverse **Transform Direction** of the light: X and Y are the place on the sheet |

The first row replaces the six nodes of the issue, and it is right for each camera, because the normal is turned for each pixel. Keep the **Dot** in the
material. A Procedural Texture that is computed once must not read the light: it would be computed again in each frame in which the light moves.

**Do not use it in a lit material for the surface's color:** the engine adds the same light again.

## 5. What has to change

| Place | Change |
|---|---|
| Core | `Fluid3DSceneLight` becomes the scene light of both (own header). Two reserved ports, `__LFX_LIGHT_DIRECTION` and `__LFX_LIGHT_COLOR` (3 wide), found in `FrameInputPorts`; `FrameInputs::setLight` converts the axes, `needsLight` says whether to ask. The same two calls in C |
| Each plugin | `if (needsLight) setLight(sceneLight())` beside the camera; the property's new name |
| Converter, editor | the card's file, its lowering beside Current Camera's in `GameIoSchema`, the reserved names, the lists of cards, the lift out of Spawnable Groups, translations |
| Tests | Core: axes, scale, a light that is not known leaves the default. Converter: ports and defaults. Engines, one shared question: a sheet lit from the left is bright on the left, turning the light turns it, no light is black, HDRP keeps the card's values |
| Docs | node reference, a section in Procedural Resources, engine differences, the WeatherClouds sample |

The part in Core and in the plugins is small. The part in the editor touches the lists of cards that #648 is changing, so the code waits for #648.

## 6. Question

**Is the light a value of the effect (a card in the Effect Graph), or a node inside the material?**

- **A card in the Effect Graph (recommended).** One place in Core, nothing in the shaders, also for Engine Materials, for moving particles and for sounds or
  signals. The author has to hand the value to the material.
- **A node in the material.** One wire less for a cloud. It needs a new step in the pixel program and two more constants in every kind of draw (sprite, ribbon,
  model, decal, metaball; CPU and GPU) in the three engines, and it serves only the material. It can be added later on top of the same value.
