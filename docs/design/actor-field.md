# Actor Field (#100): actors and bones as World Field sources

Status: implemented (#100, stage 2 of #93). Builds on W7a (`world-layers.md` §8: Libera Field Source, Collect External Shapes) and #99 (`particle-goal.md`: Spring brings particles home).

"Actor Field" is the name for the use, not a new component: a **Libera Field Source** on an actor, a character's bones or sockets puts tagged shapes into the World Field, and effects read them with **Collect External Shapes**. Particles come closer (attract), scatter (repel) or wrap around (around) when an actor comes near, and a Spring (#99) takes them home when it leaves. A shape can also carry values of its own (Channels), such as the charge building up in an arm.

## 1. What #100 adds to W7a

| Item | Before | Now |
|---|---|---|
| Strength | The node's Push strength only | Each shape carries a **Strength** that multiplies the node's (1 = as the node says, 0 = no push, negative = the other way) |
| Values | Velocity of the nearest shape | Also **Channels**: four numbers per shape; readers get the nearest shape's Channels |
| Shapes per component | One, at the component | One per entry of a **bone / socket list** (none listed = the component itself), posed every frame |
| On / off | Remove the component | **Enabled** setting; **Ignored effects** (effect instances this source never affects) |
| Push | Out along the surface normal | **Out** or **Around** (tangent: wraps around the shape's axis) |
| Local Field | Not collectable | Still not collectable (decision §6) |

## 2. Core guarantees (the meaning)

All of this lives in Core (`LbEffectWorld`, `LbWorldField*`, the `WorldField` shader module) and is identical for CPU and GPU particles.

### 2.1 Shape data

`ExternalFieldShape` (C++) / `LiberaExternalFieldShape` (C ABI) per registered id:

- type (0 sphere, 1 capsule, 2 box), center, three unit axes, extent, velocity — unchanged (W7a).
- **strength** (finite, any sign). The engines default it to 1.
- **channels[4]** (finite). Default 0.
- **ignored effects**: the effect instances (Spawnable hosts) that never see this shape. C++ passes `const SpawnableHost*` pointers, the C ABI host handles (`libera_effect_world_set_external_shape` takes `ignoredHosts`, `ignoredHostCount`; an unknown handle is `LIBERA_INVALID_HANDLE`; at most 64). The world keeps the host addresses; a released host simply never matches again.

A non-finite strength or channel, more than 64 ignored effects, or a null entry is `InvalidArgument`; nothing is registered.

### 2.2 Collecting (bind)

A Collect External Shapes row binds, per consumer instance, every registered shape whose tags match, **except shapes that list that consumer's instance as ignored**, in registration-id order, up to Max shapes (the rest is counted as truncation, #128). The GPU block is packed from the same binding, so exclusion holds on the GPU without extra work.

### 2.3 Sampling

For each bound shape with signed distance `d < R` (R = the node's reach):

- `w = 1` inside (`d <= 0`), else `1 − d / R`;
- `s = node strength × shape strength`;
- **Out** (Push 0): `force = n × s × w`, `n` the outward normal (W7a, now with the shape's strength);
- **Around** (Push 1, package force mode 2 = Vortex): `force = t × s × w` with `t = normalize(a × n)`, `a` the shape's third axis (the capsule axis). On the axis itself (`|a × n| = 0`, for example the pole of a sphere) the push is zero. The cross product is taken in effect axes, so a positive strength turns the same way in every engine; a negative one turns the other way.
- The reader's Combine adds forces (Add) or keeps the single strongest / weakest by `w × |s|` (Max / Min).

Per sample, the nearest shape gives Distance, Inside, Direction (outward normal, also in Around mode), Nearest Point, Velocity and **Channels**. Influence is the largest `w` (Add) or the chosen one (Max / Min); a shape's strength does not change its influence. No shape within reach: Channels 0.

Composite: Channels travel with the nearest side like Color (Add takes the nearer side's, Blend lerps them, Max / Min take the chosen side's).

### 2.4 Outputs

- CPU World Field node: new advanced output **Channels** (Float4). Runtime selector 27..30 of the World Field read (the Color read op 0x75 reads 23 or 27; the compiler adds a Color → Vector4 conversion).
- GPU `worldField("Name:channels", p)`: selector 27, Float4. Packet validation (Core) accepts 27 as Float4.

### 2.5 Package and GPU layout

- Package (CPU program world field rows): Collect External Shapes uses the existing force-mode byte: 0 Out, 2 Around. 1 is invalid for that kind.
- GPU pack (`world_field::pack`): a shape is 24 words — center.xyz, type, axis0.xyz, extent.x, axis1.xyz, extent.y, axis2.xyz, extent.z, velocity.xyz, strength, channels.xyzw. Field word 21 is the force mode for kind 4. `WorldField` shader module version 2.

## 3. Engines carry out (the execution)

The engines only turn their objects into shapes each frame and decide when a shape exists:

- **Posing.** Each frame (before the shared Libera frame) a Field Source registers one shape per entry: its own transform when the bone list is empty, else each listed bone / socket's world transform (Unreal: `GetSocketTransform` on the attach parent — bones and sockets; Unity: the listed `Transform`s; Godot: bones of the given `Skeleton3D`, default the nearest ancestor). A missing bone registers nothing (and removes its earlier shape). The scale of that transform scales the shape, as for the component.
- **Axes.** The shape's third axis is the transform's up axis in every engine (Unreal Z, Unity Y, Godot Y), for spheres, boxes and capsules, so Around turns the same way in all three engines. Box extents follow their axes.
- **Velocity** per shape from its own previous position and the frame's delta (0 on the first frame).
- **Ids.** Entry `i` of a source uses a stable id derived from the source and `i`; entries that went away are removed.
- **Enabled.** Turning the source off removes its shapes; turning it on registers them again next frame (Unity uses the component's own `enabled`).
- **Ignored effects.** The engine resolves each referenced effect component to its current Spawnable host at every registration (a replayed effect gets a new host). Effects that are not playing are skipped.
- **Strength and Channels** are plain properties (Blueprint / script settable every frame).

## 4. Edge cases

- A shape with strength 0 still answers Distance, Inside, Direction, Velocity, Channels and Influence; it only stops pushing.
- An effect that advances outside the shared world (preview, a host advanced on its own) sees no external shapes, as before.
- Ignoring an effect hides the shape from every Field row of that effect (CPU systems, GPU particles, child scopes), not from other effects.
- GPU: floats; CPU: doubles. CPU / GPU agree within 1e-4 for the fixture values.

## 5. Verification

- Native ctest `liberafx_world_field_write_tests` (`actorShapes`): strength product, Around direction and its zero on the axis, nearest Channels, the 24-word pack with word 21 = Around, an ignored instance, Max combine by w·|s|.
- .NET `--world-fields` (`ActorFields`, `Tests/WorldFieldTests.Actor.cs`): compiler rows (Push → force mode 0 / 2, Push 2 rejected, selector 27); through the C ABI the Pebble / Spinner readers get strength × weight, Around = axis × normal, Channels from the nearest shape, a shape that ignores one host and still pushes another, and the rejections (unknown host handle, non-finite strength or Channels).
- Fixture `--world-field-fixtures`: the Pebble effect also carries the CPU **Spinner** (Spin: Push Around, radius 2, strength 2) and a GPU particle at the same place reading Spin on the GPU (`field-actor.txt` names both). The engines (`Libera.Runtime.FieldGlue`, `LiberaFieldGlueVerification`, `field_glue_smoke.gd`) set the Hand's strength 0.5 and Channels (0.1, 0.2, 0.3, 0.4) and check: CPU Around push |0.75| perpendicular to the way to the Hand, Channels x 0.1; GPU force, influence 0.75 and Channels x / w equal to the CPU within 1e-4; then Ignored effects, a bone (Unreal: a Static Mesh socket of the attach parent, and a missing bone registers nothing; Unity: a Transform; Godot: a Skeleton3D bone) and Enabled.
- Sample `FieldActorSwarm` (Scatter Out, Gather Out with negative strength, Circle Around, all with a Spring to Home), checked in `ActorFields`: a player shape at Scatter's center spreads it (0.77 → 2.07 mean distance after 0.5 s), one at Gather's center draws it in (0.77 → 0.14), and 10 s after both are removed Scatter is back at its rest spread.

## 6. Decisions (2026-12-12)

1. **Strength is a multiplier, Channels are the nearest shape's.** The node keeps the artistic strength; the game scales it per shape (a charging hand). Taking the nearest shape's Channels matches Velocity, Direction and Nearest Point, which are all the nearest shape's; a sum would double when two shapes overlap.
2. **One geometry per component, many bones.** A source has one shape setting and a list of bones / sockets, one shape each. Different sizes are different components. This keeps the three engines' editors simple and avoids per-entry structs in Godot.
3. **Exclusion by effect instance, in Core.** World Fields already decide "who reads what" in Core (tags, Exclude this effect). An actor's own aura must not be pushed by its own hand, and tags cannot say "this one effect"; the host identity can, and it covers CPU and GPU through one bind.
4. **Around is the World Field Vortex.** The package reuses ForceMode Vortex (around the direction through the center), with the shape's axis as the direction, like Primitive Field Swirl. Cling = Around + a weak Out with negative strength (Composite Add) or a Spring.
5. **Up axis.** The third shape axis was each engine's local Z (Unreal up, Unity forward, Godot back) for spheres and boxes. Around needs one meaning, so all engines now use their up axis, like the capsule already did.
6. **Local Field does not collect external shapes.** A Local Field has no tags and belongs to one effect scope; the shapes are world-wide, matched by tags (`field-kinds.md` §10 keeps every Collect kind World-only). Use a World Field Collect External Shapes; to keep a source to some effects, use a tag only they read, or Ignored effects.
7. **Name.** The component stays **Libera Field Source**; "Actor Field" is how the docs explain the use.

## 7. Progress

- [x] Per-shape strength and Channels (Core, C ABI, GPU pack, shader).
- [x] Several shapes per source from a bone / socket list, posed every frame.
- [x] Enabled and Ignored effects.
- [x] Around (tangent) push.
- [x] Local Field decision (no).
- [x] Sample FieldActorSwarm.
- [x] GPU parity fixture in the three engines.
- [x] Godot USAGE.txt; Actor Field docs (EN/JA).
