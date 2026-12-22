# Axes and units of the values a material reads (#375)

Status: **proposal**, 2026-12-22. Built already: §8 (Rotation and Length in the conversion helpers, the guide's lines).
Everything else waits for the decisions in §10. It is the way out of an effect; #367 is the way in (shared points).

## 1. Today

A value goes to a material as the graph computed it: X right, Y up, Z forward, metres, a position relative to the
effect's origin O. Nothing on the way converts it:

- per particle, CPU: `MaterialParameters::write` (Core), `LiberaFxParameterRows` (Unity);
- per particle, GPU: the shared shader `GpuInstanceParameters.lsl`;
- animated Engine Material parameters (model, ribbon, metaball): each adapter sets the number it gets.

One effect at O = (10, 20, 30) m that passes six directions, the position (1, 2, 3) m and the length 0.25 m. *Should* is
`libera_coordinate_convert` of the built library with each engine's basis; *gets* is read from the code.

| Value | Every material gets | Unreal should get | Unity should get | Godot should get |
|---|---|---|---|---|
| right / left | (±1, 0, 0) | (0, ±1, 0) | (±1, 0, 0) | (±1, 0, 0) |
| up / down | (0, ±1, 0) | (0, 0, ±1) | (0, ±1, 0) | (0, ±1, 0) |
| front / back | (0, 0, ±1) | (±1, 0, 0) | (0, 0, ±1) | (0, 0, ∓1) |
| position | (1, 2, 3) | (3300, 1100, 2200) | (11, 22, 33) | (11, 22, −33) |
| length | 0.25 | 25 | 0.25 | 0.25 |

In Unreal "right" is read as forward, "up" as right and "front" as up; no direction is right. In Godot front and back are
swapped. In Unity only the position is wrong. The engine pictures come with the test (§9).

## 2. A meaning per parameter

The words of #367: **Value** (the default), **Position, Vector, Direction, Rotation, Length**. A parameter has one
meaning for its four numbers.

| Meaning | x, y, z | w |
|---|---|---|
| Value | as computed | as computed |
| Position | axes, units, + O | as computed |
| Vector | axes, units | as computed |
| Direction | axes | as computed |
| Rotation | axes and handedness | as computed |
| Length | units | units |

A length together with another kind of number needs two parameters. Value writes the same package bytes as today.

**Where it is declared**

- *Per particle*: a column **Kind** in the project's list (Settings ▸ Project ▸ Material Parameters, and MCP). The list's
  existing "Meaning" is a free text and stays. The kind belongs to the name: every effect and every material agree on it.
  Changing the kind of a used parameter changes what materials read, so the page says so.
- *Animated*: a choice beside the parameter on the Engine Material or Engine Model node, kept by name and slot when the
  material is read again. A scalar parameter offers Value and Length only, a texture none.

**What the author sees**: the pin's tooltip and the Inspector name the kind and the result ("Direction: arrives along
the engine world's axes").

**Defaults**: an engine material's own default is already in the engine's numbers and is never converted; only a wired
value is. A default in the project's list is in effect axes and metres and is converted, in the package and in the shader
file `parameters` writes. A default Position is a point of the world: axes and units, without O. The shader file knows the
engine's standard axes, not a project's own Effect Axes; `parameters` gets an option for those.

**A forgotten meaning**: a hint, not an error, as in #367. The compiler walks back from a parameter without a meaning
through simple math; when it reaches a source that is in space (Render Particle Position, Velocity, Tangent or
Orientation, a view or matrix axis, the Owner Matrix) it names the parameter and the likely kind. Choosing Value ends the
hint, so "not chosen" and "Value" are stored differently and act the same.

## 3. Which space

**The engine's world**: its axes, its units, O added to a Position. Not camera-relative: a value is computed once per
frame, but a frame has many views (shadows, reflections, split screen).

- *Turned or scaled effect*: as in #367, the owner's turn and scale are not added by the meaning. The author adds them
  with the Owner Matrix or Draw Matrix. Render Particle Position and Velocity already have them; Orientation has not
  (simulation space), so the hint says so for it.
- *Moving effect*: O is fixed at the first update (`docs/site/large-worlds.md`), so a Position stays right.
- *What to compare with*: Unreal Absolute World Position and PixelNormalWS. Unity world position and normal; in HDRP the
  *Absolute World* position, because *World* is camera-relative there. Godot's `fragment()` has view space: turn a
  direction with `VIEW_MATRIX`, or compare in `vertex()` with `MODEL_MATRIX`.

**Large worlds.** O is added in double, but a material parameter is a float. One step of a world position is:

| Distance from the engine's zero | Unreal (cm) | Unity, Godot (m) |
|---|---|---|
| 10 km | 0.06 cm | 0.1 cm |
| 100 km | 1 cm | 0.8 cm |
| 1,000 km | 8 cm | 6 cm |

Unreal's own world position is more exact than that, so there the parameter is the limit. The way out needs no other
kind: pass the **Vector** from the particle to the place and add it to the engine's own instance position in the material.
Both are small or exact at any distance. The guide shows it as the usual way for large worlds.

## 4. Where it is converted, and the cost

One Core function turns four floats with a basis, O and a kind. It serves CPU particles and animated parameters. Unity's
own loop and the adapters call it or use the same numbers; Core hands them out through one additive C ABI function.

For GPU particles the shared shader gets a table of 5 vectors per kind (a 4×4 matrix and an offset; 25 vectors, 400
bytes), so no engine has a shader of its own. The kind goes in unused high bits of the block's offset word.

| | Cost |
|---|---|
| Parameter without a meaning, in a draw without any | none: the kernel used is today's |
| Parameter with a meaning, GPU | per instance 16 multiply-adds, 4 additions and 5 constant reads |
| Value parameter in a draw that has another with a meaning | one comparison per instance |
| CPU particle or animated parameter | the same arithmetic once in Core, no allocation |

These are counted from the planned code, not measured. "None" needs two kernels, `Write` and `WriteTurned`, made from
**one source** with a define; the draw chooses. Nobody maintains two.

**Batches.** Several effects' CPU sprites may share one dispatch (`draw-batching.md`), and their origins differ: the batch
moves only the sprite's own position output. A Position parameter there also needs its member's offset, which the batch
already holds (`Segments`, `SegmentOf`). So `WriteTurned` has a batch variant that adds it, from the same source; an offset
is at most 1 km, so it costs no precision. Other kinds need nothing. Which draws merge does not change. An opaque
constant (an unwired Position) gets no offset.

## 5. Particle Output events: raw

Recommended: as computed, like Game I/O. An event says a width and four numbers but not what they mean; games that read
events today convert them themselves and would be converted twice; and one rule ("what an effect hands to code is in
effect space; a helper converts it") is easier to remember than two. Materials differ because a material cannot call a
helper. The guide now says it at both places.

## 6. Package and versions

Additive, format versions stay 1: a parameter block and an animated input get an optional kind, written only when it is
not Value. An old package has none and plays as before. Decide before the RC, because a kind added to a shipped
parameter later changes what its materials read.

## 7. What changes for existing effects

Nothing until someone chooses a kind. The samples that pass a direction or a place get one in the same change, and their
materials lose the turning they do by hand, if any.

## 8. Built with this note

`SpatialValueKind` Rotation = 7 (4 numbers) and Length = 8 (1 to 4 numbers) in Core, the C ABI, Unreal, Unity and Godot:
the convert helpers, Set Game Spatial Property and the spatial signals. 6 stays a draw's own transform and is refused
from a game, as before. The guides (EN, JA) say what a material gets today and how to turn it by hand; those lines are
replaced when kinds exist.

## 9. Test

One package, played in all three engines through the existing material parameter fixtures: an owner that is moved,
turned and scaled; six directions, a position, a vector, a rotation and a length; as per-particle parameters on CPU and
GPU sprites and models, and as animated parameters on a model. Two of the effects are batched at different origins.

- The material draws each value as a colour; the test compares it with the expected number of §1.
- The scene has a marker object at each target. The test compares the direction from the particle to the marker, as the
  engine sees it, with the value the material read. This needs no table of expected numbers, so a wrong table cannot hide.
- A package without kinds has the same bytes as before and uses the old kernel.

## 10. Questions for the user

1. **Where to choose the kind of an animated Engine Material parameter.** Recommended: on the node. It is seen where the
   value is wired, but two effects with the same material choose twice. The other way: once per material in the project.
2. **A Position is the engine's world position, one form only.** Recommended: yes, with the vector from the particle as
   the way for large worlds. The other way: a second kind "Position from the origin", exact anywhere, but the material
   must then get the origin too.
3. **Particle Output events stay as computed.** Recommended: yes (§5).
