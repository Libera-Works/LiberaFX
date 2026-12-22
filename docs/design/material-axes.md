# What a material and a game's points get: plain numbers and a few special ports (#375, #367)

Status: **proposal**, 2026-12-22, after the user's direction: *a material is a world of UV and plain numbers, and LIBERA FX decides
what they mean there; only a few special ports, such as a world position offset, are converted.* Built so far: the helpers and guide
lines of §7. Everything here about the engines is read from the code; no picture was made for it.

**The rule: the port decides, by its name.** Nobody chooses a kind for a value. A plain parameter is never converted, a special port
always is.

## 1. The material world

A plain parameter (UV, colour, strength, time) has the same numbers in every engine. LIBERA FX guarantees for its own materials and
textures:

| | Rule |
|---|---|
| U, V | (0, 0) is the picture's top left; U grows to the right, V **down** |
| A flow or offset of (0, 1) | adds to V: the sampling place goes down, so the picture moves up |
| Rotation in UV (Transform UV) | a positive angle turns the sampling place clockwise as seen, the picture the other way |
| Procedural Texture | the same texel at the same UV in every engine |
| Normal Map | red to the right, green **down** (Flip Y = 0) |
| Speed 1 | one UV unit a second, whatever the size of the plane |

**Do the engines agree today?** The pixel program, its textures and the UVs of LIBERA's shapes and ribbons use the same numbers in all
three. LIBERA's sprite pass in Unity turns V over before the program, because Unity's quad starts at the bottom. What does not agree:

| Case | Unreal, Godot | Unity | Proposal |
|---|---|---|---|
| Engine Material on a **sprite** | V grows down | V grows **up**: a flow of (0, 1) runs the other way | stays: Unity's own textures need it. A line in the guide: use `1 - v` for LIBERA's flow |
| Procedural Texture in an Engine Material on a sprite | upright | upside down | the same line |
| Procedural Material on an imported **Engine Model** (CPU and Direct; the GPU renderer refuses the pair) | upright | upside down: the mesh's V grows up and the shader takes it as it is | a defect: turn V for engine meshes in Unity's shader |
| Engine texture on a LIBERA shape | upright | upside down (the guide says it for Point Texture) | stays, a line in the guide |
| Normal Map in an Engine Material | Unreal reads green down: right. Godot reads green up | reads green up | the texture stays the same; Unity's and Godot's material turns green over. A line in the guide |

The shared function `LiberaDistortionOffset` would read a normal map with green *up*, against LIBERA's own Normal Map. Nothing calls
it that way today; it is made to agree when something does. The Unity cases need one picture each before the guide says them.

## 2. The special ports

Two, both optional input pins on the **Render Output** of a Sprite or Model Renderer (CPU, GPU, Direct Draw), Float3:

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
- *Cost*: a draw without the ports is unchanged: same bytes, same shader. A port takes four floats per instance, counts as one of the
  10 parameters of a renderer, and needs three multiplications and a reordering.

**Bounds.** Vertices that leave the draw's box are culled too early.

- *Auto* (CPU, Direct): the box grows by the longest World Offset of the frame. That holds while the material's weight is 1 or less.
- *Fixed* (all GPU renderers): the author's box and padding must contain it; the pin's help says so.

**Shadows.** Our draws cast none, except a Unity GPU Model with an Engine Material. That shader must apply the offset in its
ShadowCaster pass as well; Shader Graph does it by itself.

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

It arrives as computed. The guide has the table for turning it by hand (built, §7) and will name the two ports first. No hint and no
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
- *The effect* reads them as pins of **Read Point Attributes**, beside Position and Color.
- *Limit*: one of each per name. A second velocity is a plain attribute and is turned by the game with the convert helper.
- *Shared Names* keeps the names, groups and attributes with their types. The **meaning column, its choices and the hint go**. A fixed
  name fills in its own type.
- *Other Point Sets*: Velocity is zero, Rotation is none and Radius is 0 until a source fills them. Custom attributes may no longer
  use these three names.

## 7. What stays and what goes

| Commit | Stays | Goes |
|---|---|---|
| #367 15fd517c4 (Core converts at the read; package) | all of it but Position as a chosen meaning; the compiler writes the kind from the fixed name | that one case |
| #367 4658a6396 (registry, Settings, MCP, hint) | the compiler and table part | the choice in Settings and MCP, the stored meaning, the hint |
| #367 3c9535946 (engine checks, guides, Godot Quaternion) | checks and Quaternion, with the fixed names | the guide's paragraphs about choosing |
| #367 46925cd46 (the hint inside GPU particles) | — | all |
| #375 f565469c9 (Rotation and Length in the convert helpers, guide table) | all: a game's own code needs them, and §5 | — |
| #375 conversion per kind (unfinished, never committed) | the axis and unit part, for the two ports | Position, Rotation, Length, the kind per parameter |

Particle Output events stay as computed, with the helpers, as Game I/O.

## 8. Considered and not taken

- **A kind chosen per parameter.** A forgotten choice gives no error and looks wrong only in another engine, and an effect author cannot
  be expected to know which value needs one.
- **The converter works the kind out.** A prototype ran rules over the 102 samples and 13 modules and compared 1,680 pins of known kind:
  78 % right, 7 % wrong, 8 % unknown, 7 % only typed constants. Position × number is a place in `CpuDroneShow` and a noise coordinate in
  `ReferenceAura`. Normalize followed by × 2 turns a direction into a vector, so a small edit would change an Unreal look by 100 while
  the author's preview stays right.
- **The material says it** ("Read as" on the parameter node). Safe, but still a setting per value, and it leaves the conversion of
  one effect to every material.

## 9. Test

One package in all three engines, in the existing material parameter fixtures: a turned, scaled and moved effect, two effects in one batch,
CPU and GPU, sprite and model.

- A marker object stands 2 m from each particle. The material compares the way to it, as the engine sees it, with World Offset and World
  Direction, and draws green or red. No table of expected numbers is needed.
- A material that bends to the full World Offset at the edge of the view is not culled in Auto.
- A package without ports has the same bytes as before.
- UV: one arrow picture per row of §1, in Unity against Unreal.
- Points: the shared directions check of #367, with the fixed names.

## 10. Questions for the user

1. Two ports, **World Offset** and **World Direction**, for Engine Materials first; an offset in the Procedural Material later as its own
   issue (§4)? Recommended: yes.
2. Points: the fixed names **Normal, Velocity, Rotation, Radius** instead of a meaning in Shared Names (§6)? Recommended: yes, before #367 is
   handed in.
3. In Unity, a Procedural Material on an imported model is turned the right way up (§1). It changes how such effects look there.
   Recommended: yes, after a picture confirms it.
