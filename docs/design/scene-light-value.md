# The main light of the scene as a value (#529)

Status: **built, 2027-01-02**; not yet run in an engine.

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
| **Godot** | Nothing: an `unshaded` material never runs `light()` | `light()` runs once for each light, after `fragment()`. The color of the surface cannot read it before |

So there is no common form in the shader. Each way would need its own code, and Godot has none at all.

## 2. What each engine gives outside of the material

A lit Fluid 3D already asks for the same thing, once per frame and world: `LiberaSceneLight.cpp`, `LiberaSceneLight.cs` and
`LiberaFxGodotSceneLight.cpp` (rules in [fluid-3d-light.md](fluid-3d-light.md) section 4). This needs no new way into an engine:

| | Light | Not included |
|---|---|---|
| Unreal | the brightest directional light of the level | the color that the atmosphere gives it |
| Unity, built-in and URP | the Sun Source, else the brightest directional light | |
| Unity, a pipeline of your own | not read: its light can have other units | everything |
| Godot | the brightest visible `DirectionalLight3D` | with physical light units, and without a 3D world: everything |

In no engine: shadows (whether the place is in the shade), cookies and light functions, point and spot lights.

**The meaning is the same in the three:** Color is the linear light that a white matte surface facing the light shows. A cloud painted with
`picture × Color × Dot` is then as bright as a white wall beside it, at any exposure.

## 3. The smallest form

- **A card Scene Light** in the Effect Graph, beside Current Camera. Outputs: **Direction** (Vector3, towards the light, length 1, LIBERA's axes of the world)
  and **Color** (Vector3, linear, brightness included).
- **No settings.** Without a main light, Color is 0 and Direction is (0, 1, 0), straight up, the same in the three engines. Color is then what every other
  object there shows too. A light that cannot be read (section 2) gives the same, and the log says so once.
- **The world, also in a placed effect.** An Effect node that is turned turns its Current Camera with it, but not this direction: a material compares it
  with **Surface Normal** (World), which is the real world too.
- The component or node can name a light: `SceneLight` (Unreal, Unity), `scene_light` (Godot). It is one property for this card and for a lit Fluid 3D;
  it was `FluidLight` before.
- **No new step in the pixel program and no new constant of a draw.** An effect without the card pays nothing. With it: one look at the cached light and two
  written values per play and frame. Nobody looks for a light when no card and no lit Fluid 3D reads it.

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

## 5. Where it is

| Place | What |
|---|---|
| Core | `LbSceneLight.h`: the light of a scene, for a fluid and for the card. `FrameInputs::needsLight` and `setLight` (in C `libera_frame_inputs_needs_light`, `libera_frame_inputs_set_light`) turn it into LIBERA's axes and write the reserved properties `__LFX_LIGHT_DIRECTION` and `__LFX_LIGHT_COLOR`. What "no light" means is decided here |
| Each plugin | the search that Fluid 3D had (`LiberaSceneLight.cpp`, `LiberaSceneLight.cs`, `LiberaFxGodotSceneLight.cpp`), and one line beside the camera |
| Converter | `SceneLightLowering`: the card becomes two Input Properties with the reserved names, before the cards inside groups go to the root. So everything that an Input Property can do works for it, and no other list has its name |
| Tests | Core `FrameInputsTests` (axes, length, no light, a light that goes), `SceneLightTests`, and one question for the three engines: `Tests/Engines/scene_light.py` |

## 6. Why a card and not a node in the material

A node in the material would save one wire for a cloud. It needs a new step in the pixel program and two more constants in every kind of draw (sprite, ribbon,
model, decal, metaball; CPU and GPU) in the three engines, and it serves only the material. The card is one place in Core, leaves the shaders free of light
code, and serves Engine Materials, moving particles and signals too. A node can still be added later, on top of the same value.
