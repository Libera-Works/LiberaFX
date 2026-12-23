# Bones and sockets as points (#165)

Status: **stage 1 is built and tested in the three engines (2026-12-23). Stages 2 to 5 are design.** Section 9 has the questions for the user. Stage 1 does not depend on them.

Builds on [Point Sets](point-sets-attributes.md), [shared Point Sets](shared-point-sets.md), [splines by slot](spline-point-sets.md) and [units](units.md).

## In short

- **The bones of a character become a Point Set of one effect.** The effect names a slot, for example `Bones`. The placed component says which bones fill it. Two characters never mix.
- **The same effect joins two hands on one character and two feet on another.** Only the list on the component changes, not the graph and not the package.
- **A point's number is its place in the list**, never the engine's bone index. It is the same in Unreal, Unity and Godot.
- **No new node type.** External Points already reads a slot of this effect. It gets a default list of bones, and the add menu gets an entry *Bones and Sockets* that makes such a card.
- **A particle follows its bone with nodes that exist**: it keeps its Location and reads the point again in Update.
- **A missing bone keeps its number**, is left out of lines, and is named in a warning.

## 1. What exists (read in the code of batch/15 at 7215ed3f1)

| Part | What it does | What is missing |
| --- | --- | --- |
| **Source** node (`SkeletalPoseSchema.cs`) | One bone as a Matrix and Valid. Target owner or key; Bone Local, Component or World | One node a bone, the name is fixed in the graph, key and path at most 63 bytes. Root graph only, not in a Spawnable Group. Bones only: Unreal compares the full path in the reference skeleton, so a **socket is not found**; Unity takes only transforms in the renderer's `bones`. **Godot has no code for it.** The owner needs an extra target component. A name that is not found gives Valid 0 **without a message** |
| **Skeletal Mesh** Point Set | Vertices of a skinned mesh in the present pose, in all three engines. Point Set Weight picks by bone names, `Name*` as a prefix | Points are vertices, not bones |
| **Libera Point Source** | Sockets (Unreal), Transforms (Unity) or nodes (Godot) in the order of a list. A missing one keeps its place with `Alive` 0 and one warning (#374) | The name is shared by the world: the points of all characters come together. Positions only, unless the game sends more |
| **External Points, This effect's slot** (table kind 7) | Points of this effect only, in the space of its owner. Works on CPU and GPU, in groups too | Filled by game code only (`SetPointSetPoints`): position and colour. No list on the component |
| **Engine Spline** slot (table kind 6) | The same idea for curves: the graph names the slot, the component's `SplineSlots` fill it, else the splines of the owner | The pattern to copy |
| Libera Field components | Shapes at bones or sockets by name | They make Fields, not points |

Readers of a Point Set today: Point Set Sample and Read in particles (CPU and GPU), Point Set Count in Emission, Topology (then ribbons and beams), Constrain Points, Field, Copy to Points. **So a bone list needs only an entrance; every reader is there.**

Other branches: none has bones as points. The branch `feat/367-375-380-land` (#367, not in the batch yet) gives point attributes fixed names with a meaning: `Normal`, `Velocity`, `Rotation` (a quaternion) and `Radius`. This design uses the same names.

Found on the way:

- **Unreal, Skeletal Mesh Point Set and Source, on a placed `ULiberaEffectComponent`:** the component that ticks is the placed one, and its playback component has its own tick off. The later tick group (`LiberaSpawnableComponent.cpp:350`) and the wait for the mesh (`LiberaSkeletalPoseRuntime.cpp:220`) are set on the playback component. So they probably have no effect there, and the effect may see the pose of the previous frame. Read in the code, not measured. Bone slots make the component that ticks wait.
- **Topology over points with `Alive` 0:** `CpuParticleWorld::readField` leaves absent points out only when a Constraint owns the set. A plain line through a Point Source with a missing socket still goes to its place.

## 2. From the skeleton to points

### Contract

- **Domain:** Attribute. It makes points. It does not join, move or draw them.
- **Takes:** from the package, a slot name (and from stage 2 a default list). From the component, a list for that slot. From the engine, the names of bones and sockets once, and the transforms of the chosen ones before each step.
- **Gives:** one Point Set of this effect instance, in the space of the owner, as splines and slots are today. Move it with the Emitter Input matrix.
- **Missing input:** no skeleton gives an empty set and one message, never an error that stops the effect.

### Two characters do not mix

The points belong to the native host of one placed effect (`pointSetMeshes`), like a spline slot. There is no name in the world. Groups inside the effect read the same slot.

**Which skeleton:** the one the component names, else the one the effect is attached to, else the only one on the owner. If there are several and none is named, the set is empty and the message lists them. A guess would be right on one character and wrong on the next.

### The list and the numbers

A list is text: names with commas. `;` starts a new **group** (stage 2, question 4; stage 1 refuses it with a message).

```
hand_l, hand_r                      2 points, one group
hand_l, hand_r; foot_l, foot_r      4 points, two groups: a line joins the hands, another the feet
hand_*                              every bone whose name starts with hand_
```

1. Points are numbered in the order of the list, from 0. A name always makes one point, also when it is not found, and also when it is written twice (a line can return to its start).
2. A pattern gives all names that fit and that no plain name and no earlier pattern in the list has. **They are sorted by name, with numbers read as numbers** (`finger_2` before `finger_10`). The order of the bones in the skeleton is not used: importers and engines change it.
3. Names are compared exactly, then without upper and lower case if nothing was found, because Unreal does not tell them apart. If a name is there twice (possible in Unity), the first in the hierarchy counts, and a message says so.
4. A `*` may stand anywhere (`*_hand`). The function is Core's `matchesName`, which Point Set Weight uses too, so both learn it together.
5. At most 256 points a slot. More is a message, and the first 256 stay.

These rules are one function in Core. An engine hands over its names and gets back which transform belongs to which point.

### Values of a point

| Name | Type | Stage | Meaning |
| --- | --- | --- | --- |
| Position | Float3 | 1 | Owner space, metres |
| Alive | Float | 2 | 1, or 0 for a missing bone |
| Group | Float | 2 | The group in the list, from 0 |
| Rotation | Float4 | 3 | Quaternion, as in #367 (question 2) |
| Velocity | Float3 | 3 | Metres a second |
| Parent | Float | 5 | Number of the nearest bone above it that is in the list, else -1 |

- **Number:** the index of the point; every reader has it already.
- **Name:** text is not a value that particles can read. Names are shown in the editor's table of the Point Set and in messages. To choose by name, write the name in the list.
- **Velocity is made in Core** from two positions in the world, so it needs no code and no unit in an engine. It contains the movement of the character, and is given in the space of the owner, like Position and Rotation. It is 0 in the first frame, after a restart, after a reported jump of the owner, and when a bone returns.

### A missing bone

As #374 decided for sockets: **it keeps its place.** The other numbers do not move.

- Alive is 0. The point stays at its last position, or at the origin of the effect if it never had one.
- **Lines leave it out.** The set carries `Chains` (which points exist, and their strips), and the topology uses them for bone slots also without a Constraint. A pair with one missing hand draws nothing; a chain of five goes from the second to the fourth.
- **At run time:** one warning a name, with the effect, the slot, the skeleton and up to three similar names.
- **In the editor** (stage 2): with an engine connected, a name that is not there is red on the card. It is a warning and does not stop the export, since the effect may be meant for another character.

## 3. How an author chooses

| Where | What | Who changes it |
| --- | --- | --- |
| Graph | The slot name, and a default list | The author of the effect |
| Placed component | *Bone Slots*: slot, skeleton (optional), list. It replaces the default list as a whole | The level or character designer |
| Game code | `Set Bone Slot(slot, list)`, also while the effect plays | The programmer |

- The replacement is whole and never a mix, so what one reads on the component is what plays.
- **Numbers and rules** stay in the graph: "point 0", Particle ID as the index, one strip a group. So the graph says *what happens between the first and the second point*, and the list says which bones these are.
- When the list changes while playing, the set changes at the next step. A particle that kept number 1 then follows the new bone 1.

## 4. A particle that follows its bone

**CPU and GPU particles, no new node:**

1. Spawn: **Point Set Sample** (Points, Index = Particle ID or random), store its **Location**.
2. Update: **Read Point Attributes** at the stored Location, then **Transform Point** with the Emitter Input matrix, then Position.

This is how particles stay on a moving surface today (`GpuPointSetBand`). With an offset from the bone (stage 3): Position + **Quaternion Rotate Vector**(Rotation, offset). To be tried first on the GPU, where only the CPU form of that node was checked.

To let go, stop writing the position and keep Velocity: the particle then flies on. For particles that lag behind, use the Point's position as the Target.

## 5. The engines

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| Skeleton | Skinned Mesh Component | Skinned Mesh Renderer, or a root Transform | `Skeleton3D` |
| Bones | Reference skeleton | Transforms under the root | Bones of the skeleton |
| Sockets | Sockets of the mesh and the skeleton | Any child Transform | `BoneAttachment3D` and `Node3D` below the skeleton, by node name (a bone with the same name goes first) |
| Transform | `GetSocketTransform` (bones and sockets) | `localToWorldMatrix` | `get_bone_global_pose`, or the node's global transform |
| Read | After the mesh component's tick (a tick prerequisite) | In the shared step in `LateUpdate`, order 32000, after the Animator | In the effect's process, priority last |
| Known limit | A mesh that is not drawn may not update its pose; this is the engine's setting | *Optimize Game Objects* removes the Transforms: only exposed ones are found, and the message says so | `get_bone_global_pose` does not have what a `SkeletonModifier3D` (IK) does; a `BoneAttachment3D` has it. Measured with a bone that a modifier lifts by 5: the bone reads 2.8, the attachment 7.8 (`bone_slot_smoke`). How late the attachment is in a moving pose is not measured |

**Axes and units:** the engine gives a 3 x 4 matrix in the space of the owner, in its own axes and units. Core converts it once with the effect's basis as a `Transform`, as it does for skin poses and the Owner Matrix. No conversion in an engine or in the graph.

**Which frame:** Core takes new points at the start of the particle step (`LbCpuParticleSimulation.cpp:209`), and the topologies and the GPU block after it. So CPU particles, lines and GPU particles all see **the pose of the same frame**, if the engine reads it after its animation. In Unreal the effect moves to a later tick group only if its mesh ends in one.

### Cost for 100 characters

100 effects with 8 bones are 800 transforms a frame, and 100 small sets. The names are compared only when the list or the skeleton changes, not each frame. **In Core only:** 0.03 ms a frame for all 100, with every bone moving, and 1.2 ms once to compare the names (`liberafx_bone_points_tests <fixtures> --timings`, on a machine that did other work too, without a world that reads the points). The aim was 0.1 ms. It was 0.28 ms when each pose built its set anew. Now a slot keeps two sets and writes only the positions, into the set that nobody reads any more; a set that a reader holds is never written. A character that stands still makes no new set. The engines are not measured.

One known risk: new points make Core pack the effect's whole GPU block again. For a few bones this is nothing. For an effect that also has a large mesh as a Point Set it is not. A skinned set avoids this, since only its pose words are written again (`patchGpuPoses`). A bone list can be stored in the same way, one point fully bound to one matrix. Do that only if the measurement asks for it, because Constrain Points refuses skinned sets.

## 6. Finding it

- **Add menu, Attribute Graph:** *Bones and Sockets*. It makes an External Points card with **From = Bones and sockets**, as the Shape entries make a Procedural Model. One node type, two names in the menu.
- **Search words** (`keywords` in the node JSON): bone, socket, skeleton, joint, attach, hand, ボーン, 骨, ソケット, スケルトン. The same words on **Source** as long as it exists.
- The card shows the slot, the default list and, with an engine connected, how many of the names were found.
- The guide gets a page *Bones and sockets* (EN and JA) with the three tasks people search for: emit from a hand, stay on a bone, join two bones.

## 7. Domains

A bone slot opens these at once: bones -> particles, bones -> Topology -> ribbon or beam, bones -> Field, bones -> Constraint (a rope that hangs between two hands), bones -> Copy to Points. None of these domains learns the word "bone".

## 8. Stages

| | Stage | Contains | Tests |
| --- | --- | --- | --- |
| **1** | **The component fills a slot with bones** | Core: list rules without groups, missing points, points from matrices, lines leave missing points out. C interface. *Bone Slots* on the component and `Set Bone Slot` in three engines. The effect uses the External Points slot of today: **no change to the package or the editor** | Native: order, patterns, a missing name, a line that leaves it out, the axes and units of the three engines, cost for 100. Each engine: particles that follow hands, then feet, by the list alone; two characters with one effect; a missing name in the middle; the pose of the same step |
| 2 | The default list on the card | From = Bones and sockets, menu entry, search words, groups with `;`, Alive and Group, names and found or missing from a connected engine, MCP, page EN and JA. New table kind in the package: **before the release candidate** | .NET: compile, menu, warnings; the fixtures of stage 1 without a component list |
| 3 | Rotation and Velocity | Needs #367 landed and the answer to question 2 | Turned and moving bone, three engines, the same numbers |
| 4 | Samples | Two hands -> two feet -> both, by the list alone; sword trail; magic that stays on the hand. A preview pose in the editor, so that the picture is not empty without an engine | Pictures in three engines |
| 5 | Along the skeleton | Parent, and lines from each bone to its parent as primitives: particles spread along the limbs, lightning along the skeleton with the Mesh Edges rule planned in #192 | Native and one sample |

Stage 1 is useful alone: an effect with an External Points slot works with bones without being exported again.

## 9. Questions for the user

1. **No new node: External Points gets "Bones and sockets", with its own entry in the add menu.** Recommended: yes. One node type less to learn and to maintain, and the name in the menu says what it does. The other way is a node of its own, with a clearer title but the same settings.
2. **What is the Rotation of a bone?** Engines and importers give the same bone different axes, so an offset "10 cm along X" goes another way in each engine. Recommended: **for a bone, how far it has turned since the rest pose**, so that the axes are those of the character and the same offset works in all engines; **for a socket or a node, its own axes**, because somebody placed them on purpose. The other way is the engine's own axes everywhere: simpler to explain, but not portable.
3. **What happens to the Source node?** It reads one bone with a fixed name, only in the root graph, and not in Godot. Recommended: remove it before the release candidate, once stage 3 is there and a point can be read in the Effect Graph too; do not build Godot support for it. The other way is to keep it, add Godot and sockets, and have two ways to one bone.
4. **Groups with `;` in the list.** Recommended: yes. Then "hands", "feet" and "both" differ only in the list, and lines split without another card. The other way is a rule in the graph (every two points are a pair), which needs no new sign but cannot mix a pair and a chain of five.

Not questions, because they follow from decisions: a missing bone keeps its place (#374), the axes are converted in Core (#367, #375), and the names Rotation and Velocity (#367).

## 10. Read, supposed and open

- **Read in the code:** sections 1 and 5 for Core, converter, editor and the engines' files, without a run.
- **Checked in stage 1:** Unreal registers the wait for the mesh on the component that ticks; a full game frame with an animated mesh was not run.
- **Supposed, no test yet:** that `Chains` on a slot changes nothing for Constrain Points except leaving out missing points; a drawn line in an engine (the points that a line reads are checked in Core).
- **Open:** whether reading a point in the root Effect Graph needs more than the nodes of today (question 3).
