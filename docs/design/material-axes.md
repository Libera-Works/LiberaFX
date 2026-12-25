# What a material and a game's points get: plain numbers and a few special ports (#375, #367)

Status: **built**, 2026-12-22, after the user's direction: *a material is a world of UV and plain numbers, and LIBERA FX decides
what they mean there; only a few special ports, such as a world position offset, are converted.* The fixed names of §6 are #367, the ports
of §2 and §3 are #375. The engine tests of §9 show the UV rows of §1 in pictures; what they leave out (imported models in
Unreal and Godot) is read from the code.

**The rule: the port decides, by its name.** Nobody chooses a kind for a value. A plain parameter is never converted, a special port
always is.

## 1. The material world

A plain parameter (UV, colour, strength, time) has the same numbers in every engine. LIBERA FX guarantees for its own materials and
textures:

| | Rule |
|---|---|
| U, V | (0, 0) is the picture's top left; U grows to the right, V **down** |
| Sprite | the picture is upright |
| Shape (Plane, Box, Cylinder, ...) | V = 0 at the **bottom** (`unscaledPosition`: y = v - 0.5): the picture is upside down, in every engine |
| Ribbon | V = 1 on the side tangent x reference (toward the viewer): the left of the way it runs, up when it runs to the right |
| A flow or offset of (0, 1) | adds to V: on a sprite the sampling place goes down, so the picture moves up; on a shape the other way |
| Rotation in UV (Transform UV) | a positive angle turns the sampling place clockwise as seen, the picture the other way |
| Procedural Texture | the same texel at the same UV in every engine |
| Normal Map | red to the right, green toward V = 1 (Flip Y = 0) |
| Speed 1 | one UV unit a second, whatever the size of the plane |

**Do the engines agree today?** The pixel program, its textures and the UVs of LIBERA's shapes and ribbons use the same numbers in all
three. LIBERA's sprite pass in Unity turns V over before the program, because Unity's quad starts at the bottom. What does not agree:

| Case | Unreal, Godot | Unity | Decided |
|---|---|---|---|
| Engine Material on a **sprite** or imported model | V grows down | V grows **up**: a flow of (0, 1) runs the other way | stays: Unity's own textures need it. The guide says: `1 - v` for LIBERA's flow |
| Engine image on a LIBERA **ribbon** that runs to the right | upside down | upright | stays; the guide says it |
| Engine Material on a LIBERA **shape** | drawn, V grows up | the same | works on CPU, Direct Draw and GPU (#380): the pivot is taken off the vertices when they are uploaded, so any shader sees the shape in place |
| Procedural Material on an imported **Engine Model** | V grows down | the same: the program gets `1 - v` | works on CPU, Direct Draw and GPU (#380) |

An earlier version of this page had two more rows, a Procedural Texture and its Normal Map in an Engine Material. They cannot meet: an Engine
Material's texture input takes an engine texture, not a Procedural Texture. It also said that an engine image on a LIBERA shape or
ribbon is upside down in Unity. It is the other way round, which came out when the tests of §9 were written.

The shared function `LiberaDistortionOffset` would read a normal map with green *up*, against LIBERA's own Normal Map. Nothing calls
it that way today; it is made to agree when something does.

## 2. The special ports

Two, both on the **Render Output** of a Sprite or Model Renderer (CPU, GPU, Direct Draw) with an Engine Material, Float3. They are
picked like any other parameter, in the Render Output's Material parameters list, and then have a pin. A Procedural Material reads
neither, so picking one there is refused:

| Port | Give it, in the effect | The material gets | For |
|---|---|---|---|
| **World Offset** | metres, X right, Y up, Z forward | the engine's world axes and units | moving vertices; the way from the particle to a place |
| **World Direction** | the same axes, any length | the engine's world axes, same length | light, wind, a surface's normal |

For (1, 2, 3): World Offset is (300, 100, 200) in Unreal, (1, 2, 3) in Unity, (1, 2, −3) in Godot. World Direction is (3, 1, 2) in Unreal
and the same as World Offset in the other two.

Not in the list, and why:

- **World position** (a hit point): World Offset from the particle to the place, added to the particle's own position in the material. A
  float cannot hold a far place exactly (1 cm steps at 100 km in Unreal), and batched effects have different origins; an offset
  has neither problem.
- **World length**: it is the length of a World Offset, or 100 times in an Unreal material.
- **Rotation**: two directions, or the particle's own orientation, which the model already has.

As for every value, the effect's own turn and scale are not added; the author does that with the Owner Matrix or Draw Matrix.

## 3. Engine Materials

LIBERA FX never changes a user's material, so the material reads the port, with what exists already: two new names in LIBERA's own list,
`libera.params/WorldOffset` and `libera.params/WorldDirection` (channels 24-27 and 28-31, unused today).

| | Read it | Connect it |
|---|---|---|
| Unreal | **Libera Parameter** node, `libera.params/WorldOffset` | to **World Position Offset** |
| Unity | sub graph **LiberaParameter**, or `LIBERA_PARAMETER(libera, WorldOffset, v.liberaRow)` | add to the world position in the vertex stage |
| Godot | **Libera Parameter** node, or `LIBERA_PARAMETER(libera_WorldOffset)` | `VERTEX += inverse(mat3(MODEL_MATRIX)) * offset` in `vertex()` |

**One vector per particle moves the whole particle**, which its Position does already. To bend a shape, the material multiplies the vector
by its own weight per vertex (height, UV, noise). That is the use of the port, and the guide shows it so.

- *Per particle or per draw*: the same pin. A constant or Effect Age wired in gives every particle the same value.
- *Ribbon, Metaball, Decal*: no port. They have no values per particle; the reason is the one for material parameters.
- *Animated Engine Material parameters*: plain. They are the engine material's own names.
- *Conversion*: once in Core for CPU particles, once in the shared instance parameter shader for GPU particles, with the component's own
  basis. So a game with its own Effect Axes is right too, and no material function has to know the engine's axes.
- *Cost*: a draw without the ports is unchanged: the same 752 bytes of constants, the same shader. The ports take no room of their own there: a
  port's block has a constant that is always 0, so its four floats say instead how the port turns (`EffectToHost::code`), and a bit
  in its offset says that it is a port. A port takes four floats per instance, counts as one of the 10 parameters of a renderer, and
  needs a multiplication and a reordering.

**Bounds.** Vertices that leave the draw's box are culled too early.

- *Auto, drawn on the CPU path*: the box grows by the longest World Offset of the frame.
- *Auto, drawn through the GPU chain*: the CPU does not know the values. The pass that measures the instances' reach on the GPU has a second
  kernel, which leaves the longest offset in a second word; until the first result arrives the box is the whole scene's, as for
  any reach not known yet. A draw without the port runs the first kernel alone and reads one word back.
- Both hold while the material's weight is 1 or less.
- *Fixed* (all GPU renderers): the author's box and padding must contain it; the pin's help says so.
- *Unreal, each instance*: the engine also culls every instance by the mesh's own box, for the view and for the pages of virtual shadow maps.
  It knows no box per instance that could follow the offset, so a draw with World Offset gives a box that always passes.
  The cost: such a draw is culled as a whole, not per instance. The help of the port and the guide say what that means for many
  particles far apart.

**Shadows.** Our draws cast none, except a Unity GPU Model with an Engine Material. It draws with the material's own ShadowCaster
pass, where the parameters can be read as in the other passes. So the shader adds the offset in both; the guide says so, and the
test's shader does it.

## 4. LIBERA's own materials

A Procedural Material has **no** offset today: its program runs per pixel, and the vertex stages only place the shape.

Adding one means a World Offset input on the **Result** card, evaluated per vertex:

- the program's interpreter in the vertex stage of every engine: 24 Unreal master materials, each Unity shader pass (an extra copy of
  the interpreter has cost us minutes of compile time before, #195), and Godot's shader;
- a run of the program per vertex. A sprite has 4 vertices, so it only gains a skew; models and ribbons gain;
- the same bounds rules, but the size is not known to the CPU, so Auto needs a stated maximum.

Procedural Models already bend per vertex with **Wave, Noise, Twist, Bend** and others, the same for all particles. So: **not now**. It becomes
an issue of its own when a look needs a different bend per particle without an Engine Material.

## 5. A world vector through a plain parameter

It arrives as computed. The guide has the table for turning it by hand and names the two ports first. No hint and no
warning in the editor: a colour made from a position is a good use.

## 6. Points a game sends (#367)

"The destination decides" works here only if the destination is a **name**, not the pin a value ends in. Between a read and a pin stands
arithmetic, and one attribute may feed a velocity and a colour. Following it has the holes of §8.

So the same idea as in the material: **a few attributes with a fixed name are always converted, all others are plain.**

| Attribute | Type | Conversion |
|---|---|---|
| Position (exists) | — | axes, units, origin |
| **Normal** (the name exists; shared points always say "up" today) | Float3 | axes |
| **Velocity** | Float3 | axes and units |
| **Rotation** | Float4 | a quaternion: axes and handedness |
| **Radius** | Float | units |
| any other name | any | none |

- *Is it safe when one name feeds both?* Yes. The value is converted once, when it is read, and is in effect axes and metres
  wherever it goes.
- *The game* calls what it calls today: `SetPointAttribute("Velocity", …)` with its own axes and units. No C ABI change.
- *The effect* reads Position and Normal as pins of **Read Point Attributes**; Velocity, Rotation and Radius with **Read Point Attribute**, by
  name.
- *Limit*: one of each per name. A second velocity is a plain attribute and is turned by the game with the convert helper.
- *Shared Names* keeps the names, groups and attributes with their types. There is no meaning to choose. A fixed name fills in its own
  type, and another type under it is refused: "For other content choose another name".
- *A game that uses one of the names already*: with another type it is refused at the next export. With the same type its values are
  converted from the next export on, so a game that converts by itself, or means something else, takes another name. Packages exported
  before stay as they are.
- *Other Point Sets* have no fixed names: an attribute called Velocity that a source inside the effect writes is in effect axes already.

## 7. A game's own code

The helpers that turn a position, direction, rotation or length stay public in every plugin: a game needs them for its own values and
for §5. Particle Output events stay as computed, with the helpers, as Game I/O.

## 8. Considered and not taken

- **A kind chosen per parameter.** A forgotten choice gives no error and looks wrong only in another engine, and an effect author cannot
  be expected to know which value needs one.
- **The converter works the kind out.** A prototype ran rules over the 102 samples and 13 modules and compared 1,680 pins of known kind:
  78 % right, 7 % wrong, 8 % unknown, 7 % only typed constants. Position × number is a place in `CpuDroneShowBreak` and a noise coordinate in
  `ReferenceAura`. Normalize followed by × 2 turns a direction into a vector, so a small edit would change an Unreal look by 100 while
  the author's preview stays right.
- **The material says it** ("Read as" on the parameter node). Safe, but still a setting per value, and it leaves the conversion of
  one effect to every material.

## 9. Test

The packages `world-{cpu,gpu}-{sprite,model}` of the material parameter fixtures give both ports the way from the particle to one place, the
marker. Four effects play them in each engine, turned, scaled and moved, CPU sprites in one batch; also on the CPU paths.

- The material adds each port to the world position the engine gives it. It must arrive at the marker: green, else red.
- The material moves its vertices by the full World Offset. A camera that has the marker and none of the particles still draws them, so
  neither the draw's box nor an instance's hides them.
- Unity: the shadow of a GPU Model stands where the moved model throws it.
- .NET: the ports' pins, channels and refusal. A package without ports has the same entries as before.
- Points: the shared directions check of #367, with the fixed names.

Tests: Unreal `Libera.Render.MaterialParameters.WorldPorts`, Unity `LiberaMaterialParameterVerification`, Godot
`material_parameter_smoke.gd`.

- **The same picture in every engine** (`world-ports-*`, `Tools/engine-capture-pairs.json`): the same turn, size, places and camera; the vertices
  move half the way, a quarter by each port, and the colour is World Direction in effect axes. The comparison only reports.
- **UV, one picture per row of §1**: Unity, an image file and a model file that Unity itself imported, on CPU and GPU sprites, CPU and GPU models and a
  ribbon, with the mesh's own UV and with `1 - v`, and how far a flow of (0, 0.25) moves the picture (`LiberaUvCases.cs`). Unreal
  (`Libera.Render.MaterialParameters.Uv`) and Godot: V on a sprite and on a ribbon.
