# A VAT model of our own: what is left (#351, stage 4)

Status: design, 2026-12-26, agreed with the coordinator (section 8). A (GPU particles), B (the moved normal) and D (finished textures) are built since; C (the sample) is not. What sections 1 to 3 say about the code was **read**, not run.

A VAT (vertex animation texture) holds the place of every vertex, or of every piece, for each frame.

## 1. Most of it exists

The "VAT model" of the issue is the card **Vertex Animation** ([vertex-animation.md](vertex-animation.md)). It plays alike in the three engines, for CPU
particles and Direct Draw, with a Procedural Material. A second card for the same thing would only ask authors to choose between two. So:

> **Recommendation: no new card.** The card learns to read finished textures, and GPU particles learn to draw it. Then the issue can close.

| Left | Size | Order |
| --- | --- | --- |
| **A.** GPU particles draw it (section 3) | about 600 lines, all engines | 2 |
| **B.** Unreal gives a Procedural Material the moved normal (section 2, normals) | about 60 | 1 |
| **C.** The sample: a box that breaks at a Signal | about 250 | 3 |
| **D.** Finished textures as a source (section 4) | about 1,100, editor only | 4 |

B is a wrong picture today. A comes before C and D because of the rule of `cpu-gpu-parity.md` (#562): every basic feature works on both.

## 2. The points of the issue

| Point | State | Recommendation |
| --- | --- | --- |
| **Kinds** | Soft bodies (*Vertices*) and rigid bodies (*Pieces*) are built | Keep these two. Section 5 shows that the file has room for liquids, after the RC. No sprite kind: a sprite or a model with a goal does that |
| **Playback** | One value from 0 to 1 per particle, on the pin **Animation** of the Render Output. Without a wire: age at the file's rate, Loop, Start *Together* or *Random* | The same on GPU particles, pin and first values included. "Over the life" is a wire from Normalized Age. No new setting |
| **Interpolation** | Places straight, rotations on the shorter way, always on | Keep it. Only liquids need it off |
| **Normals** | In the texture: 16 bits a vertex, or turned with the piece. Unity and Godot hand the moved normal to the material. **Unreal hands over the resting one** (`LiberaProceduralMaterial.cpp`, `TangentToWorld[2]`), so a rim that follows the view stays where it was at rest. Its masters were written before a Procedural Material could read a normal (#410) | Repair in Unreal (B): the vertex step gives the normal too. A finished texture without normals gets them from the triangles of each frame |
| **Bounds** | The file holds the box around every vertex in every frame, and the mesh has that box | Keep it. GPU particles measure their reach from the mesh's box already, so they need nothing. The range of a finished texture is worked out from its own numbers, never asked for |
| **Import settings** | None: LIBERA makes the texture when the effect loads. No engine can compress it | Keep it. For finished textures the *editor* reads the file; section 4 has its messages. For an Engine Material with a texture of the user the guide stays the only help |
| **Procedural Material on top** | Works: the movement is in the vertex step, the material in the pixel step | The same on GPU particles. An Engine Material stays refused on this card in all engines (it would need the movement in the user's shader) |

## 3. GPU particles

The Render Graph on the GPU has what the automatic playback needs: age and seed. Material parameters per particle exist on GPU models in the three
engines (#300), and the place in the movement already travels as one of them (channel 22). So no engine needs a new buffer for it.

| Where | What changes |
| --- | --- |
| Converter | `GpuProgramDelivery.RendererPins` refuses the card today. It passes on the resource and `animationOffset`; `VertexAnimationPins.Supports` takes the GPU Model Renderer |
| Core | A GPU renderer may name a Vertex Animation where it names a Procedural Model. The reader of the parameters is shared and knows the channel |
| Unreal | The model's shared mesh and the *Moving* masters, as on CPU particles. The writer of the GPU Scene fills the channel as a parameter |
| Unity | `LiberaProceduralGpuModel.shader` reads the frames in its one vertex function, so depth and normal passes move too. A variant, made only when used. No copies of the mesh: less memory than on CPU particles |
| Godot | The animated form of the model shader exists; the GPU model takes it |

**A particle that is not alive must cost nothing.** GPU models draw one instance for each slot, and dead ones collapse to a point. The vertex step
skips the texture reads for them. Otherwise a card with 10,000 slots and 100 particles pays for 10,000.

**What stays different:** a Signal cannot start the movement of a GPU particle. Its age does, or an attribute, or an input once #561 is there.

### What it costs

Counted, not measured. A measurement belongs to A.

| Per vertex | *Vertices* | *Pieces* |
| --- | --- | --- |
| Texture reads | 2 | 5 |
| Other work | one blend, one normal | one blended rotation, two turns |

Per particle and frame: one number. Memory: once per file and engine axes, whatever the number of particles or effects.
Example: 1,000 particles with 1,000 vertices each make 2 million reads (*Vertices*) or 5 million (*Pieces*) per pass that draws them.

## 4. Finished textures (D)

The editor turns them into the frames that the card has today. The game never sees the other tool's layout.

**What is read.** A mesh as `.glb` with a second UV, and one or two `.exr` files: place, and rotation or normal. There was no `.exr` reader in the repository.
Ours reads flat pictures with 16 or 32 bit floats, uncompressed or with ZIP, ZIPS, RLE or PIZ. Everything else is refused by name.
The mesh reader takes only the first UV today; it has to give the second one here. FBX meshes come later.

**The layout is found, not asked.** Tools differ in offsets or places, first frame above or below, up axis, mirrored axis, unit and the order of a rotation.
A wrong answer tears the mesh, and torn edges can be measured. So the editor tries the known combinations and compares the length of the edges with the mesh at
rest; pieces must stay rigid. The best one fills the form, the picture shows it, and the author can change it. When no combination is clearly the
best, the card says so and shows the form. The search has a limit: a sample of the edges and frames, and a time after which the form is shown.
These files come from outside, so every size in them is checked before memory is taken. Two things cannot be measured and are asked: **frames** (proposed from the height) and **frames a second**.

**As built** (`Editor/Services/Bake/FinishedAnimation*.cs`, `Editor/Services/Files/Exr`; tests `FinishedAnimationTests`, .NET suite `--finished-textures`)

- The reader takes PIZ, too: the first file that our own code had not written, from an engine's own writer, used it.
- 192 axes and signs, four units, places before offsets and large units before small ones: every movement looks harmless in a unit that is small enough.
- One row a frame does not tell the direction: played backwards no edge tears. The card says how to turn it round.
- Without a second UV the order of the vertices counts, when the picture is as wide as the model has vertices.
- A skeleton in the same `.glb` is left out: the textures start from the raw mesh.
- Normals from 0 to 1 and normals of a flat model look alike; their length tells them apart.
- Real files, read by hand with `--finished-textures <folder>` (not in the repository, 2 to 26 MB each): three exports of a modelling program under free licences, one row a frame,
  offsets as 16 bit floats. Two are found and are sure (4,546 vertices and 119 frames in 0.3 s; 3,990 and 711 in 0.6 s); a separate calculation of the edges gives the same axes.
  The third (24,037 vertices, 419 frames) does not fit into one texture and is refused. A model beside a texture that was not made from it is reported as not sure.
  No free export with rotations of parts, or with a second texture of floats, was found, so these rest on our own files.
- Not built: the range out of a file beside the texture.

**Messages**

| Found | What happens |
| --- | --- |
| lossy compression, tiles, several layers | refused, with what to choose in the other tool |
| All numbers lie between 0 and 1 | the tool has scaled them. Many tools write the range into the mesh or a file beside it. The card asks for the smallest and largest value |
| No second UV, or UVs that do not hit the middle of a texel | refused: the mesh and the texture do not belong together |
| More vertices, frames or rows than the limit | refused with the number (`vertex-animation-size`) |

sRGB, mips and filters cannot go wrong: they are import settings of an engine, and no engine imports these files.

**What is stored**

| Where | What | Format change |
| --- | --- | --- |
| Project | the frames, as today, and the answers of the form for **Read Again** | no: new parameters of the card |
| Package | the same LFBK entry (kind 5) as from a `.glb` | no |
| Package, GPU renderer | the resource and `animationOffset`, only when used | no. Tool and plugin ship together, so an older plugin gets no mechanism of its own; what it does is only looked at |

## 5. Room for liquids

A liquid has other triangles in every frame. The file can hold it as *Vertices* whose triangles share no corner: the number of corners is that of the
largest frame, and unused triangles collapse to a point. Only the blend between two frames must be off, because corner 7 of one frame is not corner 7 of the next.

- It becomes movement number 2 with the texels of *Vertices*. Older plugins refuse the number (`LbVertexAnimation.cpp`); nothing that exists is read in another way.
- Limit: 87,381 triangles (262,144 corners). Size: 5,000 triangles and 60 frames are 7 MB.

So nothing has to be decided for the format before the RC.

## 6. What an engine cannot do

| Engine | Limit |
| --- | --- |
| Unreal | Forward and Mobile are not tested. Unreal's motion vectors may miss the movement of the vertices, which smears with temporal anti-aliasing: looked at in A |
| Unity | Needs compute shaders, for CPU and GPU particles |
| Godot | Compatibility has no GPU particles, so A changes nothing there |
| All | No shadows from a Procedural Material, no Engine Material on this card, no collision with the moved shape |

Cells of the engine table stay `unknown` until a test has run there.

## 7. Tests

| Part | Test |
| --- | --- |
| A | The flag and the breaking box of `Tools/Write-VertexAnimationData.py`, on a turned and scaled effect: the same picture from a CPU and a GPU particle of the same age, in each engine. With a wire, without one, with Start *Random*, loop and end. A dead particle draws nothing. Depth passes in Unity |
| B | A rim material on the flag in Unreal: red with the resting normal, green after the repair |
| C | The sample's box is whole before the Signal and in pieces after it |
| D | A script writes the same flag and box as `.exr` in several layouts, among them turned axes, places and offsets, and rows upside down. The found frames must equal those of the `.lfbk` files. A layout that fits nothing asks. Damaged files are refused |

A file from a real modelling program has never been tried. The scripts can only prove the layouts that we thought of.

## 8. Decided (coordinator, 2026-12-26)

1. No second card, only the present one with a new source.
2. B first, because it is a wrong picture today. Then A, C, D.
3. The layout of a finished texture is found by trying; the author sees the result and can change it.
4. Our own small `.exr` reader.
5. Liquids after the RC.

**Open, for the user:** one real export, soft and rigid, from a modelling program. D does not wait for it.
