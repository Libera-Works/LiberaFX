# Bones and sockets as points (#165)

Status: **stages 1 to 3 are built (2026-12-24). Stages 2b, 4 and 5 are design.** The user decided the four questions on 2026-12-23 (section 9).

Builds on [Point Sets](point-sets-attributes.md), [shared Point Sets](shared-point-sets.md), [splines by slot](spline-point-sets.md) and [units](units.md).

## In short

- **The bones of a character become a Point Set of one effect.** The effect names a slot, for example `Bones`. The placed component says which bones fill it. Two characters never mix.
- **The same effect joins two hands on one character and two feet on another.** Only the list on the component changes, not the graph and not the package.
- **A point's number is its place in the list**, never the engine's bone index. It is the same in Unreal, Unity and Godot.
- **No new node type.** External Points already reads a slot of this effect. It gets a default list of bones, and the add menu gets an entry *Bones and Sockets* that makes such a card.
- **A particle follows its bone with nodes that exist**: it keeps its Location and reads the point again in Update.
- **A missing bone keeps its number**, is left out of lines, and is named in a warning.

## 1. What existed before (read in the code of batch/15 at 7215ed3f1)

| Part | What it does | What is missing |
| --- | --- | --- |
| **Source** node, removed with stage 3 (`SkeletalPoseSchema.cs`) | One bone as a Matrix and Valid. Target owner or key; Bone Local, Component or World | One node a bone, the name is fixed in the graph, key and path at most 63 bytes. Root graph only, not in a Spawnable Group. Bones only: Unreal compares the full path in the reference skeleton, so a **socket is not found**; Unity takes only transforms in the renderer's `bones`. **Godot has no code for it.** The owner needs an extra target component. A name that is not found gives Valid 0 **without a message** |
| **Skeletal Mesh** Point Set | Vertices of a skinned mesh in the present pose, in all three engines. Point Set Weight picks by bone names, `Name*` as a prefix | Points are vertices, not bones |
| **Libera Point Source** | Sockets (Unreal), Transforms (Unity) or nodes (Godot) in the order of a list. A missing one keeps its place with `Alive` 0 and one warning (#374) | The name is shared by the world: the points of all characters come together. Positions only, unless the game sends more |
| **External Points, This effect's slot** (table kind 7) | Points of this effect only, in the space of its owner. Works on CPU and GPU, in groups too | Filled by game code only (`SetPointSetPoints`): position and colour. No list on the component |
| **Engine Spline** slot (table kind 6) | The same idea for curves: the graph names the slot, the component's `SplineSlots` fill it, else the splines of the owner | The pattern to copy |
| Libera Field components | Shapes at bones or sockets by name | They make Fields, not points |

Readers of a Point Set today: Point Set Sample and Read in particles (CPU and GPU), Point Set Count in Emission, Topology (then ribbons and beams), Constrain Points, Field, Copy to Points. **So a bone list needs only an entrance; every reader is there.**

Other branches: none has bones as points. The branch `feat/367-375-380-land` (#367, not in the batch yet) gives point attributes fixed names with a meaning: `Normal`, `Velocity`, `Rotation` (a quaternion) and `Radius`. This design uses the same names.

Found on the way:

- **Unreal, Skeletal Mesh Point Set and Source, on a placed `ULiberaEffectComponent`:** the component that ticks is the placed one, and its playback component has its own tick off. The later tick group (`LiberaSpawnableComponent.cpp:350`) and the wait for the mesh (`LiberaSkeletalPoseRuntime.cpp:220`) are set on the playback component. So they have no effect there. With default settings the mesh ticks before physics and the placed component during physics, so the pose should still be the one of the same frame. It can be late when the mesh ticks later or when physics moves its bones. Read in the code, not measured; `Libera.Runtime.BoneSlotFrames` prints it (its `OBS` lines) and has not run yet. Bone slots make the component that ticks wait.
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

A list is text: names with commas. `;` starts a new **group** (stage 2; stage 1 refuses it with a message). An empty group keeps its number.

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
| Rotation | Float4 | 3 | Quaternion, as in #367; relative or absolute, see below |
| Velocity | Float3 | 3 | Metres a second |
| Parent | Float | 5 | Number of the nearest bone above it that is in the list, else -1 |

- **Number:** the index of the point; every reader has it already.
- **Name:** text is not a value that particles can read. Names are shown in the editor's table of the Point Set and in messages. To choose by name, write the name in the list.
- **Velocity is made in Core** from two positions in the world, so it needs no code and no unit in an engine. It contains the movement of the character, and is given in the space of the owner, like Position and Rotation. It is 0 in the first frame, after a restart, after a reported jump of the owner, and when a bone returns. The time is that of the effect: a pause keeps the velocity, and the way made in it is no speed. Core makes it at the start of the advance, because only then the time of the step is known; a slot whose velocity is read gives its sets to the worlds there. The place of the owner comes with `FrameInputs::publish`.

### Rotation: relative or absolute

Decided by the user: the card has a check **Absolute rotation**, off by default. It is stored per card, so two cards that read one slot may differ, and it travels in the package. It came with stage 3, together with the Rotation itself.

| | Relative (default) | Absolute |
| --- | --- | --- |
| A bone | How far it has turned since the rest pose. In the rest pose it is no turn (0, 0, 0, 1) | The bone's own axes as the engine has them now |
| A socket or a node | How far **its bone** has turned since the rest pose: the socket is fixed to the bone, so both turn by the same amount. How the socket itself is turned on the bone is not in it | The socket's own axes: the turn of the bone and of the socket on it |
| Good for | An offset that works on every skeleton: its axes are those of the character | A socket that somebody turned on purpose, for example along a blade |
| Between engines | The same numbers for the same character | Differs when the importers give the bone other axes; the conversion of axes and units is the same |

- **Space:** both are given in the space of the owner, in LIBERA's axes, like Position. With C the change of axes from the engine to LIBERA, *now* the rotation in the owner's space and *rest* the one in the rest pose: relative is `C * now * inverse(rest) * inverse(C)`, absolute is `C * now * inverse(C)`. Core does it in one place; an engine only hands over the two rotations.
- **Rest pose:** Unreal the reference skeleton; Unity the bind poses of the renderer, and for a Transform that is no bone the nearest bone above it; Godot the bone's rest. A node that somebody moves relative to its bone while playing keeps the turn of the bone in the relative form. Without any bone above it, relative is the turn since the slot was filled.
- **How it is given:** each step the engine gives the matrix of the point. For the relative form it also gives the matrix of the bone that the point hangs on, now and in the rest pose, all three to the owner (`setPointSetBonePose`). `pointSetBoneTurns` says whether anybody wants them. Core takes the rotation out of the matrices, so a scale does no harm. A bone that is hidden with a scale of 0 keeps its last rotation. The rest pose stands in the skeleton as it is now, so an effect that is not on the character does not see the character's own turning.
- **One of two quaternions:** w is never below 0, so that every engine gives the same numbers.
- **Cost:** the converter notes whether anything reads the Rotation or the Velocity (`PointSetLibraryColumns.Reads`). If nothing does, the package has no column for it (255 in table kind 16) and no engine asks for a rest pose.
- **Checked:** a bone and a socket on it, turned by 90 degrees about up, with a rest pose that has a turn of its own. The expected numbers of the relative form are the same constants in the tests of Unreal, Unity and Godot; the absolute form is compared with the axes that the engine itself gives.

### A missing bone

As #374 decided for sockets: **it keeps its place.** The other numbers do not move.

- Alive is 0. The point stays at its last position, or at the origin of the effect if it never had one.
- **Lines leave it out.** The set carries `Chains` (which points exist, and their strips), and the topology uses them for bone slots also without a Constraint. A pair with one missing hand draws nothing; a chain of five goes from the second to the fourth.
- **At run time:** one warning a name, with the effect, the slot, the skeleton and up to three similar names.
- **In the editor** (stage 2b): with an engine connected, a name that is not there is red on the card. It is a warning and does not stop the export, since the effect may be meant for another character.

## 3. How an author chooses

| Where | What | Who changes it |
| --- | --- | --- |
| Graph | The slot name, and a default list | The author of the effect |
| Placed component | *Bone Slots*: slot, skeleton (optional), list. It replaces the default list as a whole | The level or character designer |
| Game code | `Set Bone Slot(slot, list)`, also while the effect plays | The programmer |

- A slot that the component does not list, or lists with an empty list, takes the default list of the graph. So a component can name only the skeleton.
- The replacement is whole and never a mix, so what one reads on the component is what plays.
- **Numbers and rules** stay in the graph: "point 0", Particle ID as the index, one strip a group. So the graph says *what happens between the first and the second point*, and the list says which bones these are.
- When the list changes while playing, the set changes at the next step. A particle that kept number 1 then follows the new bone 1.

## 4. A particle that follows its bone

**CPU and GPU particles, no new node:**

1. Spawn: **Point Set Sample** (Points, Index = Particle ID or random), store its **Location**.
2. Update: **Read Point Attributes** at the stored Location, then **Transform Point** with the Emitter Input matrix, then Position.

This is how particles stay on a moving surface today (`GpuPointSetBand`). With an offset from the bone: Position + **Quaternion Rotate Vector**(Rotation, offset). This node is for CPU particles only. A GPU particle reads the same Rotation; its graph has no quaternion node, so the turn is written with cross products: `p + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v)`.

To let go, stop writing the position and keep Velocity: the particle then flies on. For particles that lag behind, use the Point's position as the Target.

## 5. The engines

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| Skeleton | Skinned Mesh Component | Skinned Mesh Renderer, or a root Transform | `Skeleton3D` |
| Bones | Reference skeleton | Transforms under the root | Bones of the skeleton |
| Sockets | Sockets of the mesh and the skeleton | Any child Transform | `BoneAttachment3D` and `Node3D` below the skeleton, by node name (a bone with the same name goes first) |
| Transform | `GetSocketTransform` (bones and sockets) | `localToWorldMatrix` | `get_bone_global_pose`. A node below the skeleton: the pose of its `BoneAttachment3D`'s bone and the nodes between; its global transform when a modifier moves the skeleton |
| Read | After the mesh component's tick (a tick prerequisite) | In the shared step in `LateUpdate`, order 32000, after the Animator | When the effects step together: after every other node of the frame, so also after an `AnimationPlayer` below the effect in the tree |
| Known limit | A mesh that is not drawn may not update its pose; this is the engine's setting | *Optimize Game Objects* removes the Transforms: only exposed ones are found, and the message says so | `get_bone_global_pose` does not have what a `SkeletonModifier3D` (IK) does; a `BoneAttachment3D` has it. Measured with a bone that a modifier lifts by 5: the bone reads 2.8, the attachment 7.8 (`bone_slot_smoke`). The attachment itself gets the pose of the frame before, so it is read only when a modifier is active: then the point has the modifier, one frame late |

**Axes and units:** the engine gives a 3 x 4 matrix in the space of the owner, in its own axes and units. Core converts it once with the effect's basis as a `Transform`, as it does for skin poses and the Owner Matrix. No conversion in an engine or in the graph.

**Which frame:** Core takes new points at the start of the particle step (`LbCpuParticleSimulation.cpp:209`), and the topologies and the GPU block after it. So CPU particles, lines and GPU particles all see **the pose of the same frame**, if the engine reads it after its animation. In Unreal the effect moves to a later tick group only if its mesh ends in one.

### Cost for 100 characters

100 effects with 8 bones are 800 transforms a frame, and 100 small sets. The names are compared only when the list or the skeleton changes, not each frame. **In Core only:** 0.03 ms a frame for all 100, with every bone moving, and 1.2 ms once to compare the names (`liberafx_bone_points_tests <fixtures> --timings`, on a machine that did other work too, without a world that reads the points). The aim was 0.1 ms. It was 0.28 ms when each pose built its set anew. Now a slot keeps two sets and writes only the positions, into the set that nobody reads any more; a set that a reader holds is never written. A character that stands still makes no new set. The engines are not measured.

One known risk: new points make Core pack the effect's whole GPU block again. For a few bones this is nothing. For an effect that also has a large mesh as a Point Set it is not. A skinned set avoids this, since only its pose words are written again (`patchGpuPoses`). A bone list can be stored in the same way, one point fully bound to one matrix. Do that only if the measurement asks for it, because Constrain Points refuses skinned sets.

## 6. Finding it

- **Add menu, Attribute Graph:** *Bones and Sockets*. It makes an External Points card with **From = Bones and sockets**, as the Shape entries make a Procedural Model. One node type, two names in the menu.
- **Search words** (`keywords` in the node JSON): bone, socket, skeleton, joint, attach, hand, ボーン, 骨, ソケット, スケルトン. They are on External Points, so the assistant's node search finds it too.
- The card shows the slot, the default list and, with an engine connected, how many of the names were found.
- The guide gets a page *Bones and sockets* (EN and JA) with the three tasks people search for: emit from a hand, stay on a bone, join two bones.

## 7. Domains

A bone slot opens these at once: bones -> particles, bones -> Topology -> ribbon or beam, bones -> Field, bones -> Constraint (a rope that hangs between two hands), bones -> Copy to Points. None of these domains learns the word "bone".

## 8. Stages

| | Stage | Contains | Tests |
| --- | --- | --- | --- |
| **1** | **The component fills a slot with bones** | Core: list rules without groups, missing points, points from matrices, lines leave missing points out. C interface. *Bone Slots* on the component and `Set Bone Slot` in three engines. The effect uses the External Points slot of today: **no change to the package or the editor** | Native: order, patterns, a missing name, a line that leaves it out, the axes and units of the three engines, cost for 100. Each engine: particles that follow hands, then feet, by the list alone; two characters with one effect; a missing name in the middle; the pose of the same step |
| 2 | The default list on the card | From = Bones and sockets, menu entry, search words, groups with `;`, Alive and Group, MCP, guide EN and JA. New table kind in the package (16): **before the release candidate**. **2b, on its own:** the names of a character from a connected engine, found or missing on the card. No message between engine and editor carries bone names today | .NET: compile, menu, warnings; the fixtures of stage 1 without a component list |
| 3 | Rotation and Velocity | The check *Absolute rotation* on the card, stored in the package. The **Source** node is removed, without a replacement layer and with a release note | Turned and moving bone and a socket on it, relative and absolute, three engines, the same numbers |
| 4 | Samples | Two hands -> two feet -> both, by the list alone; sword trail; magic that stays on the hand. A preview pose in the editor, so that the picture is not empty without an engine | Pictures in three engines |
| 5 | Along the skeleton | Parent, and lines from each bone to its parent as primitives: particles spread along the limbs, lightning along the skeleton with the Mesh Edges rule planned in #192 | Native and one sample |

Stage 1 is useful alone: an effect with an External Points slot works with bones without being exported again.

## 9. Decided by the user (2026-12-23)

1. **No new node.** External Points gets "Bones and sockets", with its own entry in the add menu. One node type less to learn and to maintain.
2. **Rotation is a check on the card: relative or absolute.** Relative, the turn since the rest pose, is the default; absolute is the bone's or the socket's own rotation in the engine, converted to LIBERA's axes and units. The definition is in section 2.
3. **The Source node (Skeletal Pose Source) is removed: done with stage 3.** No shim that keeps old graphs working, but a release note. The components that named its target went too (`LiberaSkeletalPoseTarget` in Unreal, `LiberaFxSkeletalPoseTarget` in Unity). No Godot support is built for it.
4. **`;` in the list starts a new group.** "Hands", "feet" and "both" then differ only in the list, and lines split without another card.

These follow from earlier decisions: a missing bone keeps its place (#374), the axes are converted in Core (#367, #375), and the names Rotation and Velocity (#367).

## 10. Read, supposed and open

- **Read in the code:** sections 1 and 5 for Core, converter, editor and the engines' files, without a run.
- **Checked in stage 1:** Unreal registers the wait for the mesh on the component that ticks; a full game frame with an animated mesh was not run.
- **Written after stage 3, not run yet:** a character with a walk or a wave in real frames, in all three engines. After every frame the particles are compared with the bone itself: position, rotation (relative and absolute) and velocity (`Libera.Runtime.BoneSlotFrames`, `LiberaBoneSlotVerification`, `bone_slot_smoke`). Godot's test checks a node on a `BoneAttachment3D` in the same way (#459).
- **Read in the code, to be measured by the same test:** a ragdoll in Unreal. Physics writes the bones after the tick that the effect waits for, so the points should be one frame late.
- **Supposed, no test yet:** that `Chains` on a slot changes nothing for Constrain Points except leaving out missing points; a drawn line in an engine (the points that a line reads are checked in Core).
- **Answered in stage 3: reading a point in the root Effect Graph does need more than the nodes of today.** Point Set Sample and the two Read nodes work in particle graphs only; the root graph has no value that comes from a point. So what only Source could do there, a Direct Draw or a group at a bone, is done in another way: place the effect on the bone, or draw the model with a system of one particle that follows the bone. If effects need the value in the root, the way is a named input that Core fills from a point of the slot. No engine would need code for it.
