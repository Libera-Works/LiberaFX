# Axes and units of the values a material reads (#375)

Status: **proposal**, 2026-12-22, changed the same day. §8 is built (Rotation and Length in the conversion helpers, the
guide's lines). §11 answers "nobody should have to choose which value is converted" and **recommends another way than
§2-§4 and §6**: the engine's side says it, once. §2-§4 and §6 stay as the description of the first way until the user has decided;
nothing of them is built. #367 is the way into an effect (shared points), and §11.6 changes who says it there too.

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

The three questions of the first way (where to choose an animated parameter's kind, one form of Position, events as
computed) are replaced by §11.7.

## 11. Nobody chooses: can the converter work the kind out?

An effect author should not have to say which value is converted. A forgotten choice gives no error and looks wrong only in
another engine. This section studies the converter finding the kind itself, and compares it with leaving the kind to the side that
knows it: the material, or the game's call.

### 11.1 Rules for values that leave

Kinds: **P** position, **V** vector (axes and units), **D** direction, **Q** rotation, **L** length, **N** plain, **C** a
constant (says nothing by itself), **?** not known.

| Source | Kind |
|---|---|
| Position, Home, a Point Set's or a curve's position, a matrix's translation | P |
| Velocity, acceleration, a Field's force | V |
| Normal, tangent, facing axes, a point on the unit sphere | D |
| A matrix's axes | D, but as long as the matrix's scale |
| Orientation, quaternion nodes | Q |
| Particle size, distance to the owner | L |
| Color, age, life, time, random number, index, seed, UV, curve over life | N |
| Typed number or vector | C |
| Noise vector, Random Vector, particle Custom, Input of a card with nothing wired | ? |

Operations of `Editor/Assets/Vm/Operations.json`, with the nodes built from them:

| Operation | Result |
|---|---|
| Add | P+V = P; V+V = V; D+D, D+V = V; L+L = L; same kind + C = that kind; P+P, P+N = contradiction |
| Subtract | P−P = V; P−V = P; P−C = **?** (another place, or an offset); else as Add |
| Multiply, by N or C | V, L stay; D becomes **V**; P becomes **?** (a scaled place, or a noise coordinate) |
| Multiply, others | D·L = V; N·N = N; the rest ? |
| Divide | L/L = N; V/L = D; by N or C as Multiply |
| Normalize; Length | V, D → D; V → L, D → N, P → distance from the origin (L) |
| Dot; Cross | D·D = N, V·D = L, V·V = ? (metres squared); D×D = D, else ? |
| Lerp, Min, Max, Clamp, Select | one kind on all sides stays; D with V = V; mixed = contradiction |
| TransformPoint; TransformDirection | P; the kind of the input |
| QuaternionRotateVector; the other Quaternion operations | the kind of the input; Q |
| DecomposeTransform, MatrixAxes | position P, rotation Euler degrees = ?, scale N; axes D |
| Matrix operations, Transform | a matrix, not one of these kinds |
| Function, FastFunction, Convert, comparisons | N (a sine of metres is a plain number) |
| Move, Reroute, Resize, Broadcast, card and group pins | the input's kind; four numbers from three keep it, two do not |
| Break, Mask, one lane | "x of P": keeps its kind only when all three lanes come back in their order, else ? |
| Compose from separate numbers | N if all are N, else ? |

### 11.2 How well it does: numbers

**Values that really go to a material: none.** The bundled samples, the modules and the past assets hold no Engine Material
node, no renderer that passes a material parameter and no Particle Output node. So there is nothing to check the rules on
directly.

Instead a prototype ran the rules over every wire of the 102 samples and 13 modules (and the two test projects), and compared
the result at each pin whose kind is fixed by what the pin is (position, velocity, axes, size, color, life). These pins
stand for a material that wants such a value. The past assets are older copies of the same effects and give the same share.

| Pin wants | Pins | Right | Wrong | Not known | Only a constant |
|---|---|---|---|---|---|
| position | 641 | 515 | 21 | 69 | 36 |
| vector | 294 | 223 | 4 | 59 | 8 |
| direction | 433 | 433 | 0 | 0 | 0 |
| size | 312 | 135 | 98 | 12 | 67 |
| **all in space** | **1,680** | **1,306 (78 %)** | **123 (7 %)** | **140 (8 %)** | **111 (7 %)** |
| plain (color, life, amount) | 728 | 536 | 2 | 77 | 113 |

- Many "not known" would close with a full source table (emitter shapes, card pins); the wrong ones and the constants would not.
- Most directions are the drawing axes of the default Render Graph, so 433 of 433 says little about directions an author computes.
- Not covered: the 40 kernels of the 20 GPU particles. Their operations are the same, their Custom attributes carry no kind.

Every different wrong case of position and vector was read back through its graph (two or three nodes deep); the sizes were
read by node only. One, a contradiction in `GpuStandardModules` (*Velocity over Life*), may be the prototype's own fault with
card pins. The others are real, for example:

| Example | Rules say | It is |
|---|---|---|
| 98 sizes: random number × curve | N | a length. A size built from typed numbers has no metre anywhere before the size pin |
| `FieldExplosion`, *On the ground* + *Offset*: direction × (4, 0.6, 4) + (0, 0.3, 0) | V | a place; O is missing |
| `DistortionTrailFade`, *Around the owner*: position + (sin × 2, 0, cos × 2) | contradiction | a place; the offset comes from plain numbers |
| `CpuDroneShow`, *Place on the pad*: composed from row and column | N | a place |
| `Fireworks`, *Launch velocity*: a typed vector turned by the emitter | D | a velocity: 100 times too small in Unreal |
| `DirectRubberBand`, *× 1000 (ends)*: x of a position × 1000 | x of P | an on/off amount |

And one operation gives two answers in two bundled samples: position × number is a place in `CpuDroneShow` (*Globe by row*)
and a noise coordinate in `ReferenceAura` (*Position \* Frequency*). No rule can tell them apart.

### 11.3 Where it cannot be known

Split lanes, mixed kinds, typed vectors, Custom attributes, noise. The only safe result is **as computed**, because that is what
every material gets today. The quiet line "sent as: direction" with an override under advanced settings is the right way to
show it, and a contradiction can be a problem in the list. But two things remain:

- The override is the choice we wanted to avoid. It would be needed for 15 % of the values above, and for the wrong ones
  only by someone who already noticed.
- "Not known, so as computed" is wrong in Unreal for every direction among them, and nothing says so there.

### 11.4 When it is wrong and nobody notices

- **A small edit flips the kind.** `normalize(v)` is a direction. Adding "× 2" to make a glow stronger makes it a vector, and
  Unreal's material suddenly gets 200 instead of 2. In Unity and Godot nothing changes. The author changed a strength, and
  the line "sent as" changed on another node.
- **A material that turns the axes itself.** Every Unreal material that works today swizzles by hand. It would be turned
  twice after an update, without an error.
- **A colour made from a position.** (x / 8 + 0.5, y / 8, 0, 0.75) is what our own test effect sends. Split lanes make it
  "not known", so it stays right. Written as position × 0.125 + 0.5 the rules see a scaled position, and a rule that calls that a
  place would turn the colour.
- **A distance used as an amount.** `distance × 0.1` for a fade is a length to the rules: ten times too large becomes a thousand
  times too large in Unreal.
- **Better rules later change old effects.** Any new rule changes what shipped materials receive on the next export.

The author of the effect works in the editor's preview, where all of these look right.

### 11.5 The other way: the material says it

The person who writes the engine material decides what the number is used for, knows the engine, and sees the result at
once in that engine. They need a tool, not a rule in the effect:

- **Libera Parameter node** (it exists in all three engines and is needed to read a value per particle): a second choice,
  **Read as**: *Value* (default), *Direction*, *Vector*, *Rotation*, *Length*. In text shaders `LIBERA_DIRECTION(v)`,
  `LIBERA_VECTOR(v)`, `LIBERA_ROTATION(q)`, `LIBERA_LENGTH(v)` in the shipped include files.
- **Animated Engine Material parameters** are the engine's own parameters, so there the same functions are a small node: an
  Unreal material function, a Unity sub graph, a Godot Visual Shader node.

| | The converter works it out | The material says it |
|---|---|---|
| Effect author | must read "sent as", override 15 % | nothing |
| Material author | must know what arrives | picks once, per material |
| A mistake shows | in another engine, later | in the engine where it is made, at once |
| Existing materials | those that turn by hand break | unchanged |
| A graph edit | can change the kind | cannot |
| Color from a position | needs the right rule | right: nobody asks for a direction |
| Cost | conversion for every particle that sends one | in the shader that uses it: reordering, one multiplication for units |
| To build | rules on the CPU graph, GPU kernels and cards; package field; Core; two kernels; three adapters | three nodes, one include per engine, tests |

Limits of the second way: each engine's material needs the choice once (they are separate assets anyway). A project with its
own Effect Axes needs them in the file the `parameters` command writes; one component with other axes than the project is not
covered. A world position still needs O: the guide's vector from the particle stays the way.

### 11.6 Values a game sends (#367)

What the calls know today:

| Call | Knows |
|---|---|
| Points, `SetPointSetPoints` | positions and colours |
| `FireGameSignalAt`, At Location; Set Game Location / Transform Property; a signal of type World Position | position, transform |
| Color and Float signals | plain |
| Spatial property and signals | the kind the programmer names |
| `SetPointAttribute` | nothing: Unreal `FVector4`, Unity `Vector4`; only Godot accepts a `Quaternion` |

An engine's type tells a colour, a rotation and a transform. It does not tell a location from a direction or a scale: all are
`FVector`, `Vector3`. So the call must have a name, as the location calls do.

The other source is the graph: what the attribute drives. It works backwards by the same rules and has the same holes, and one
attribute may drive two pins of different kinds.

In the bundled effects 6 things come from a game: 3 signals of type World Position and 3 sets of points. All 6 are
decided by their type or call, none by a choice. The only attribute read is *Alive*, which LIBERA makes.

Recommended: **the call says it**. `SetPointDirections`, `SetPointVectors`, `SetPointLocations`, `SetPointRotations`,
`SetPointLengths`, with the engine's own types; `SetPointAttribute` stays for plain numbers. The kind travels with the published
points, and Core's conversion of #367 stays as it is but takes the kind from the publisher. The choice in Settings ▸ Shared Names then goes.
The graph is used for a warning only: when a plain attribute drives a position, a velocity or a direction, the *engine's* log
says once which call to use, so the programmer reads it, not the designer.

### 11.7 Recommendation, and what the user decides

**The side that knows the engine says it, once: the material for values that leave, the game's call for values that come in.
The effect author chooses nothing and sees nothing new.** The converter does not guess: it is right for about four of five
values, and its mistakes appear in another engine than the one the author looks at.

1. Values to materials: *Read as* on the Libera Parameter node and the functions (§11.5), instead of a kind in the effect?
   Recommended: yes. The unfinished conversion per kind in Core and the shader is then dropped.
2. Shared points: named calls instead of the meaning in Settings ▸ Shared Names (§11.6)? Recommended: yes. It changes the
   accepted #367 before it lands.
3. Particle Output events stay as computed, with the helpers (§5)? Recommended: yes.
