# Vertex animation: models that move from a texture (#351)

Status: 2026-12-23. Stages 1, 2 and 4b of section 11 are built, and stage 4 in the three engines. The answers of the user are in section 12.
Everything about the engines here is **read in the code** of batch 15, not run, unless it says so. Section 2 is tested since 2026-12-25 (stage 3).

A vertex animation is a movement that was worked out beforehand and written into a texture: a flag, a breaking box. The vertex
shader reads the place of each vertex for the present frame. Nothing is simulated in the game, and a thousand copies can each be at
another time.

**Decided by the user:** an engine material plays such a texture first, and a guide says how (2026-12-21). A model of our own, which
plays alike in the three engines and takes a Procedural Material, may be built now; the model and its movement are inside the package,
and an animated `.glb` is read first (2026-12-23).

## 1. In short

- **An engine material can do it today** in Unreal and Godot, with an own time for each particle. In Unity it works on the GPU
  particles; on CPU particles and Direct Draw one thing is missing (section 2).
- **Our own form is a file that LIBERA FX writes itself** and that travels inside the package: the mesh, the movement and its box. The
  engines make the texture from it when the effect loads. So no import setting can break it, and the author picks nothing per engine.
- **Two kinds first**: *Vertices* (the same vertices all the time: cloth, a flag) and *Pieces* (rigid parts with a place, a rotation
  and a size: a breaking box).
- **One value from 0 to 1 per item** says where in the animation it is. By itself it runs at the file's rate with the item's own time; a wire
  replaces it. The Render Graph works it out, as it does for a sprite's flipbook.
- **The author sees two settings**, and the first value of each looks right: Loop as the file says, Start *Together*.
- Existing packages and drawings do not change. No format version changes.

## 2. Does an engine material play one today?

What such a material needs, and what a Model Renderer gives it. *CPU* means CPU particles and Direct Draw.

| Needs | Unreal | Unity, GPU | Unity, CPU | Godot |
| --- | --- | --- | --- | --- |
| The texture in the vertex stage | the material's own | the material's own | the material's own | the material's own |
| The vertex's column | a UV channel of the mesh: kept | kept | kept (the copies keep all UVs) | kept |
| The vertex's column from the vertex number | not in question: materials use a UV | works | **wrong**: the copies are one mesh, the number runs on | works |
| An own time per particle | **Libera Parameter** `libera.params/ParticleTime`: age, age / lifetime, lifetime, random number. Ticked on the Render Output | the same, `LIBERA_PARAMETER` | the same | the same |
| Another time than the age | a project parameter with a wire | same | same | same |
| To move a vertex in the **model's** space | the instance's transform is there: turn the offset from instance to world, into World Position Offset | `unity_ObjectToWorld` is the particle's | `ModelSpace.hlsl` and its two sub graphs (#403) | `VERTEX` is in the model's space |
| To stay visible when it moves out of the mesh's box | **the box is the mesh's**: enlarge it in the mesh asset | the renderer's Fixed box | Auto measures the resting mesh: padding or Fixed | the mesh's box, or Fixed / padding |

**Unity, CPU particles and Direct Draw.** With compute, `LiberaFxCpuModelExpansion` writes a copy of the model for each particle, already
in the world, and draws them as one object at the identity. A material that adds "0.3 to the left, in the model's space" therefore adds it
in the world, without the particle's turn and size. A texture that holds places instead of offsets even loses the particle's place. With
one particle that is not turned or scaled the picture is right, so the fault is easily missed.

- *Without a change*: a Render Graph without a GPU form, or a mesh without Read/Write, stays on the CPU path, where each particle has its own
  transform. Nobody can be told to rely on that.
- *Fix* (#403): the material gets the particle's transform. It existed already: the four rows per instance in `gpu.Instances`, and every copy
  carries its row (`liberaRow`, UV6). The buffer is bound beside the parameters, and `LiberaParams/ModelSpace.hlsl` has the functions:
  `LiberaModelPosition` and `LiberaModelToObjectPosition` for a vertex, the same two for a normal, and `LiberaModelToWorld`.

**Tested** (2026-12-25, `Libera.Render.MaterialParameters.VertexTexture`, `LiberaVertexTextureCases.cs`, `vertex_texture_smoke`): a strip of 18 vertices with a
texture of offsets, on turned and scaled effects, two particles in each, on every draw way of a CPU and a GPU model. Every pixel is where the texture
puts its point, and each particle has its own place. Not tested: Direct Draw, normals from a texture, pieces, and a texture that another tool wrote.

**World Offset (#375) is not the tool for this.** It gives one vector per particle; here each vertex has its own. But its handling of the
boxes in Unreal shows the limit: an instance is hidden by the mesh's own box.

**What nobody checks today:** the import settings of the material's texture. Such a texture must not be compressed, must not be sRGB,
must have no mips and must be sampled without a filter. We only read the user's assets, so for an engine material this is a
page in the guide, not a warning: LIBERA FX cannot know what a texture of a user's material means.

## 3. Our own form

### 3.1 In the package, not in the engine

The mesh and the movement are written into one file, in the container for everything calculated beforehand: LFBK, kind 5 *Vertex
Animation* ([bake.md](bake.md)). It travels inside the package, as every baked result does (decision 3 there).

| | Inside the package (chosen) | A mesh and textures picked in each engine |
| --- | --- | --- |
| Import settings | none: we make the texture | three engines, each with its own trap |
| Another engine | nothing to do | import and pick again |
| Procedural Material | works: the mesh is ours, like a Procedural Model's | needs the written materials of #380 first |
| The mesh's box | known: section 7 | the user sets it by hand |
| Size | in the package | in the engine, shared by effects |
| The engine's own compression and streaming | no | yes |

It is a **drawn model, not a source of shapes**. It goes into the Model input of a Model Renderer and nowhere else, so the rule that an
imported model enters the graphs through Attributes (#380, #192) stands. Reading its points as an Attribute can come later.

### 3.2 Which files are read

| Order | File | Gives | Why |
| --- | --- | --- | --- |
| First | one animated `.glb`: moving parts (nodes), bones (skins) and morph targets | Pieces and Vertices | an open format; mesh, movement, rate and pivots are in one file, so there is no layout to get wrong. The frames are taken at a fixed rate |
| Then | a mesh (`.glb`) and its textures (`.exr`), with the layout in a small form | both | textures that a team has already |

The layout of finished textures differs between tools: rows or columns, first frame above or below, offsets or places, axes, units,
range in a text file. A wrong one gives a torn mesh, so the editor finds it by trying ([VAT model](vat-model.md), section 4). Reading the
animation itself has no such question.

**How a `.glb` becomes frames** (`Editor/Services/Bake`): `GltfAnimatedModel` turns the scene of the one glTF reader (`Services/Files/Gltf`)
into an animated model in effect axes, `VertexAnimationSampler` takes the frames, and Core packs them.

- **Pieces or Vertices is chosen by itself.** When every part only moves, turns and changes its size as a whole, each part is a piece. When a
  part stretches, slants, is pressed flat or turns inside out, or when it has bones or a morph weight moves, every vertex is stored.
- **A piece rests where it is largest**, so its size goes from 0 to 1, also when it appears only later. A part that is never seen is left out.
- **30 frames a second** at first. The rate moves a little when the length is no whole number of frames, so the last frame is the end.
- **Loop**: a clip that ends as it began loops, and that frame is stored once.
- Without normals in the file, every triangle is flat. Vertex colours and the first UV are taken; materials and pictures are not.
- **Bones (skins)** (stage 4b; user, 2026-12-23) become *Vertices*, without a change of the file. The one glTF reader (#115) gives the matrices of the
  joints for the poses of each frame and their mean for each vertex, so there is no second skinning code. Shapes come before the bones, and the
  place of the mesh's own node counts for nothing, as glTF says. Without normals a triangle is flat at rest, and its normal turns with the bones.
  Checked by hand-worked places, and with two files of one engine's own writer (`Tools/write-animated-glb.gd`): a strip of hinged plates, and the
  same strip with a bone at every hinge, must stand alike in every frame. A file of a modelling program has not been tried: there is none here.

### 3.3 Later kinds

- *Changing mesh* (liquids): each frame has its own triangles. It needs another way of drawing: the index comes from the texture, too.
- *Sprites that turn to the camera*: a CPU or GPU particle with a goal does that already.

A reader refuses a kind it does not know, so they can be added.

## 4. The layout

For the file, and unchanged for the texture. Everything is in the effect's axes and metres.

- **One texel is four 16 bit numbers**, 0 to 1. The texture is as wide as a frame has texels, 1,024 at most. A frame takes as many
  rows as it needs; the frames follow one another.
- **Vertices**: one texel per vertex. x, y, z are the place inside the box of the whole animation; w holds the normal in two times 8 bits
  (octahedral).
- **Pieces**: two texels per piece. The first is the place of the pivot and, in w, the size (1 whole, 0 gone). The second is the rotation.
  After the last frame follows one more row block with the resting pivots.
- **A vertex finds its texel by its second UV**: x = column, y = row inside the frame. Both are below 1,024 and therefore exact even in
  the half precision that engines use for UVs. The number of the vertex is not used: engines join, split and sort vertices.

| Precision | |
| --- | --- |
| Place | box / 65,535: 0.15 mm in a box of 10 m, 1.5 mm in 100 m |
| Rotation | about 0.005 degrees |
| Normal | below 1 degree |

A half float would give 8 mm at 10 m from the middle, and a different step in each region: the surface would tremble. So the 16 bits are
a fraction of the box.

**Axes.** An engine's axes are a swap and a change of sign, and the numbers are fractions of a box. So Core writes the texture in the
engine's axes without any loss (`1 - v` for a turned axis), and no shader knows about axes. Only the box is multiplied with the units.

**Limits.** 8,192 rows (all three engines, and phones), so 8 million texels, 64 MiB; 4,096 frames; 262,144 vertices; 65,536 pieces. A file
beyond that is refused, with the number that is too large and, where a lower frame rate helps, with the rate that fits
(`vertex-animation-size` in the list of limits).

**Size.** A flag with 1,000 vertices and 60 frames: 0.5 MB. A box in 200 pieces with 60 frames: 0.2 MB, however many vertices the pieces have.

## 5. One shader function

`Core/Shared/Shaders/VertexAnimation/VertexAnimation.lsl`, a library as the sprite helpers are. Since #574 it holds the whole vertex step; an engine only says how it
reads one texel (`loads` in `VertexAnimation.shader.json`): Unreal from the texture it passes in, Unity from a buffer, Godot from a uniform.
The generator writes it for the three engines. Core compiles the same text as C++ (`LbVertexAnimationShader.generated.inl`) and shows
a frame with it (`liberafx/renderer/VertexAnimation.h`), so the editor's picture is what the engines draw. The editor also packs through that
interface: there is no second writer in C#.

| Function | Does |
| --- | --- |
| `LiberaVertexAnimationMove` | all of it: a resting vertex and its normal to their place in the animation. What an engine calls |
| `...At` | the same for a frame number. What Core and its test call |
| `...Frame` | the frame at a place, whether it came from there or from a wire |
| `...Frames` | the two frames around it, and how far between them |
| `...Texel` | the texel of a vertex in a frame |
| `...Vertex` | *Vertices*: place and normal from two texels |
| `...Piece` | *Pieces*: turns the vertex about the resting pivot, scales it and puts it at its place. From five texels |
| `...Turn` | turns a direction, for the tangent |

- **Between two frames** a place is blended straight and a rotation on the shorter way. Always on: at 24 or 30 frames the steps are visible, and
  it costs one more read. A loop blends the last frame into the first. A piece that vanishes shrinks over one frame.
- **The place without a wire** is no shader code: the converter adds it to the Render Graph (age / length, its fraction for a loop, at most 1
  without one), in 64 bit numbers on the CPU, so a long game does not make it tremble.
- **Procedural Material**: its program runs per pixel, this per vertex. They do not meet, so every picture works: colour, dissolve by age,
  Masked, additive. UV and vertex colour are those of the mesh. The colour of the Render Graph is multiplied as always.
- **Normals**: today's Procedural Materials are not lit. The normal matters for engine materials, which #380 lets draw on a mesh of ours,
  and for Unity's depth and normal passes. All passes of a shader must move the vertices, or the picture and its depth differ.
- **World Offset** (#379), when it comes, is added after this.

## 6. Where the frame comes from

**One value, 0 to 1, for everybody**: the place in the animation, whatever draws it (user, 2026-12-23: not tied to a particle's life,
because particles can live for ever, and a Direct Draw has no life at all). There is no choice between "over life" and "real time".

- **Not wired, it runs by itself** at the file's rate, with the item's own time: the *age* of a particle, however long it lives, and
  the *effect's time* for a Direct Draw. With a loop: the fraction of time / length. Without one it stops at 1. Nobody wires an age by hand.
- **Wired, that value counts**, and the time does not. Age / lifetime gives "once over the life"; a distance, an Input Property, a Signal or a
  curve work the same way. A loop goes on beyond 1 and below 0; without a loop the ends stay.

**Where the wire goes:** to a pin **Animation** on the **Render Output** of the Model Renderer (particles and Direct Draw), there only while a
Vertex Animation is connected. Not to the Vertex Animation card: that card is outside the particle and is one model for all of them, so a
wire there could not give each particle its own value. The Render Graph computes the value once for all views, as it does a flipbook's cell.

**With an engine material** (section 2) the same 0 to 1 value goes into a parameter of the project's own list. `ParticleTime` stays as it
is: its four numbers (age, age / lifetime, lifetime, random) have their meaning since #300, and it does not know how long a clip is.

| Setting | Values | First value |
| --- | --- | --- |
| **Loop** | as in the file, on, off (stops at the last frame) | as in the file: a clip that ends as it began loops |
| **Start** | *Together*, *Random*: another part of the loop for each particle | Together. With a loop and without a wire only |

Not offered at first: a speed (wire the pin), a start frame, no blending.

The settings are on the **Vertex Animation** node, beside the file, so that a renderer without such a model has none of them.

**What a test of each engine shows** (stage 4), with a loop of one second at the effect's time 2.5 s: a Direct Draw stands at 0.5; a particle that
was born at 0.25 s and lives for ever at 0.25 (its age is 2.25 s); with 0.75 wired, both at 0.75. Without a loop the first two stand at 1. The
numbers without a wire are checked in Core already, with the shader's own functions.

**How it is built.** The compiler puts the nodes for the place without a wire into the Render Graph (`VertexAnimationPins.Prepare`), so an engine only
ever gets one number and needs no clock. The draw says where its output row has it (`animationOffset`). The number travels in the instance data on
LIBERA's own channel 22, the third lane of the block at channel 20, which no project may take: per-instance custom data in Unreal, the parameter rows in Unity
and Godot. It uses the way of the material parameters and none of the ten a renderer may pass.

The package holds the frames in its library block (kind 3, the bytes of the LFBK file), once for any number of cards and scopes. The effects that
play in a process share the frames that Core has read, and the engine shares one texture and one mesh for each axis system.

The pin is a hidden parameter of the Render Output that the editor sets when it opens the graph; a wired pin stays when the model is changed for a
moment. Without a Vertex Animation the compiler drops the pin and its wire.

**Unity (stage 4).** The Render Graph places the particles on the CPU, and the compute step of `LiberaFxCpuModelExpansion`, which writes the copies of
engine models already, reads the movement in the kernel `MovingVertices` (`LiberaFxCpuModelRenderer.Movement.cs`). So:

- All particles of a renderer are **one draw**, in the sorted order; the draw per particle of a Procedural Model (#332) does not exist here.
- The material knows nothing of the movement. The shader has no variant for it, and the depth and normal passes see the same vertices.
- The kernel reads the texels one by one, so they are in a buffer and not in a texture: no device lacks the format.
- The Procedural shader takes a copy's colour and particle values from the parameter rows, by the row that every copy carries (UV6).
- The box is exact: the box of section 7 at each particle, joined.
- It costs memory for each copy: 64 bytes a vertex and 4 an index, as for an engine model on this route. Without compute shaders the effect does not start and says why;
  a Procedural Material needs them there too.
- An Engine Material would see a finished mesh as well. It is still refused, in all engines alike, until Unreal and Godot can do it.

**Unreal (stage 4).** Eight masters of their own, `M_Procedural_Moving_{Alpha,Additive,Opaque,Masked}_{Double,Single}`: the instanced masters of the
Procedural Material with a World Position Offset (`LiberaVertexAnimationMaterial.ush`), so no sprite pays for the movement.

- The place comes from the instance's custom data (channel 22), the column from the second UV, the resting place from Pre-Skinned Position. The offset is
  worked out in the instance's own space and turned into the world by the instance's matrix, so a turned or stretched particle moves right.
- The mesh is the resting one with the box of section 7 as its extended bounds. Every instance is hidden by that box; nothing else had to change.
- Texture and mesh are shared by all effects of the process that play the same frames in the same axes and units (`FLiberaVertexAnimationModel`).
- A second node works out the normal of the frames in the world, for the materials that read it (Fresnel, Surface Normal). The masters are unlit, so
  nothing else does.
- The Render Graph of a CPU particle's renderer is worked out on the CPU, also where another model's would run on the GPU.

**GPU particles (stage 5).** The place is one number of the renderer's output row, as for CPU particles (`animationOffset` of its binding). The pass
that writes the material parameters of the instances (`gpu-instance-parameters`) puts it into lane 2 of the block at channel 20: `0x80000000` in the
block's offset says so. The rest is what the CPU particles have: the masters in Unreal, the shader in Godot. In Unity the vertex shader of
the GPU models reads the frames itself (`LiberaModelMovement.hlsl`, the keyword `LIBERA_MOVING`), because these copies are never written out.

`LIBERA_MOVING` is a keyword of the vertex stage. Variants of `LiberaProceduralGpuModel.shader` in a built Windows player (Unity 6000.3, URP, all four
passes, after stripping; every player has them, also without a Vertex Animation):

| | Without the keyword | In both stages | In the vertex stage (built) |
|---|---|---|---|
| D3D, vertex programs | 8 | 16 | 16 |
| D3D, pixel programs | 8 | 16 | 8 |
| Vulkan, both stages in one | 8 | 16 | 16 |
| GL, both stages in one | 8 | 16 | 16 |

An engine behind the C interface gets the frames from the host by their key (`libera_spawnable_host_vertex_animation`) and the texels in its own axes
(`libera_vertex_animation_texture`).

## 7. The box of the moving shape

The file holds the box around **every vertex in every frame**, the resting shape and all pivots. The mesh made from it has that box, not the
box of its resting vertices. Everything else follows without new code, because all of it starts from the mesh's box: hiding an instance
(Unreal), the measured reach of the Auto box (GPU chain), Godot's box, sorting.

The straight blend between two frames stays in the box, because a box has no dents. A turning piece can leave it by a little between two
frames; the writer adds that much: for a piece with radius r that turns by the angle a in one frame, at most r (1 - cos(a / 2)).

The box is as large for a particle at its first frame as at its last. A debris animation that flies 20 m is thus drawn while its box is in view,
even when the pieces are not. A box per frame would need the frame on the CPU; not now.

## 8. What it costs

Counted, not measured. The first engine stage measures it.

| | Vertices | Pieces | A skeleton with as many moving parts |
| --- | --- | --- | --- |
| Reads per vertex | 2 | 5 | up to 4 bones, 3 vectors each: 12 |
| Work per vertex | small | two rotations | four matrices |
| Per copy on the CPU, each frame | nothing | nothing | the pose: every bone |
| Data per copy, each frame | one number | one number | 48 bytes per bone: 9.6 KB for 200 pieces |
| Copies in one draw | yes | yes | in general one draw each |
| Can react to the game | no | no | yes |
| Memory | grows with vertices x frames | grows with pieces x frames | small |

So: many copies of a movement known beforehand. For one figure that reacts, a skeleton stays right.

**Draws that are joined stay joined.** The texture belongs to the template, not to the effect: one material and one texture for all, and the
frame is in the instance data (rule of #300). Models are not batched across effects yet ([draw-batching.md](draw-batching.md)); when they are,
the frame is per particle and never splits a batch. One weak place exists already: on Unity a Procedural Model of CPU particles is drawn once per
particle (#332). A vertex animation there would do the same. Unity's compute step that writes the copies could apply the movement in
the same pass; then any material works there, and it is one draw. That is the recommended way for that stage.

**Materials.** Unreal needs the movement in the instanced masters of the Procedural Material (`M_Procedural_Sprite_*`, 8 of the 24). Adding it to
them would cost every sprite; 8 masters of their own cost compile time only where such an effect exists. Recommended: their own.
Unity and Godot get a variant that is made only when used.

## 9. What is saved

This is also step 3 of the issue: **our own model can be added without a change of the format.**

| Where | What | Changes something that exists? |
| --- | --- | --- |
| LFBK | kind 5, number format 2 (16 bit fractions) | no. An older reader refuses the kind |
| Project | a node **Vertex Animation** with its file inside, as a baked Field keeps it | no: a new node |
| Package | a resource of a new kind in the table of the Procedural resources; the Model Renderer names it where it names a Procedural Model | no |
| Package, Render Graph | the output `animation`, only when used | no: outputs have names |

**Finished textures (stage 7) need no change either** (looked at in the code, 2026-12-25). The editor reads the mesh and its textures into the same frames, and
Core writes the same file: *Vertices* or *Pieces*, in 16 bit fractions of the box. The game never sees the layout of the other tool. What the file cannot
hold (a mesh that changes, a second UV or tangents of the resting mesh) becomes a new number of the movement or a new kind of LFBK: the file has an exact length and a
reader refuses a number it does not know, so nothing that exists is read in another way. GPU particles (stage 5) add an entry to their draw, not a format.

Every format version stays 1. Two effects in one package that use the same file share it (the key is its SHA-256).

Not touched in the first stage: the draw descriptions, because #302 R1 (`feat/302-r1`) and #394 change them.

## 10. What each renderer can do

For the table of #391 ([target-renderers.md](target-renderers.md)): a feature **`vertexAnimation`**, used by the node of that name. Reading a texture
in the vertex stage is the new demand. It has to be possible on the *device*, not only in the renderer.

| | Unreal Deferred | Unreal Forward | Unreal Mobile | Unity URP | Unity Built-in | Godot Forward+ | Godot Mobile | Godot Compatibility |
| --- | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: |
| `vertexAnimation`, expected | ✓ | ✓ | ? (1) | ✓ | ✓ | ✓ | ✓ | ✓ (2) |

Until a test has run, every cell in the definitions is `unknown`.

1. World Position Offset exists there, and our instances need the GPU Scene. The draw itself is unknown today.
2. For CPU particles: OpenGL ES 3 reads textures in the vertex stage, and no compute is needed. GPU particles do not run there at all.
   The table needs no case of its own for that: the GPU Particle node is grey already.

A 16 bit fraction texture is not available on every phone (OpenGL ES 3 has it as an extension only). There the engine's glue takes 32 bit floats
with the same numbers: twice the memory, the same shader. Core writes either.

## 11. Stages

Each lands alone.

| | What | Tests |
| --- | --- | --- |
| **1** | The file (LFBK kind 5) with reader, writer, limits and box; the texture in an engine's axes; the shader library for the three engines; the script that makes the flag and the box | Core: the shader's own text runs as C++ and puts every vertex where the formula of the script says, in the axes of the three engines; damaged files are refused. The compilers of the three engines take the library |
| **2a** | Editor: `.glb` to frames, the C interface of Core that packs them and shows one, limits and messages | .NET (`--vertex-animation`): every vertex of every frame against the model itself |
| **2b** | The node with its settings and its picture, converter, package. It lands together with the first engine, because a node that no engine draws would mislead | .NET |
| **3**, done | Unity: the particle's transform for engine materials (section 2, #403), and the guide for engine materials with a test in each engine, EN and JA | pictures of a turned and scaled particle, own time each. After #375 and #302 R1 have landed |
| **4** | Godot, then Unity, then Unreal: CPU particles and Direct Draw, with a Procedural Material | the same places and pictures in the three engines, box, two views |
| **4b** | `.glb` files with bones (skins), as soon as Godot draws the card: the reader's joint matrices, frames as *Vertices* | .NET: every vertex against the skinned model |
| **5**, done | GPU particles in the three engines | the CPU against the GPU |
| **6** | Two bundled samples: a model that moves by itself (CpuButterflies) and a box that breaks at a Signal. The site's page and the cells of the engine table came with stage 4 | |
| **7**, done | Finished textures (`.exr`) as a source: [VAT model](vat-model.md), section 4 | .NET (`--finished-textures`): 70 layouts are found again; pictures of an engine's writer; damaged files |

**CpuButterflies.** The file holds three rounds of flight (beats that lift, beats that carry on, a glide). Update counts the seconds and the rounds
of each butterfly in custom attributes, picks one of the three rounds and a length for its glide at random, and writes the place in the animation to an
attribute that the pin Animation of the renderer reads. A longer glide only holds the wings longer. The curves of the way read the same place, so way and
wings stay together. The seed of the effect is chosen: with it the group stays wide for the first 40 seconds (`--vertex-animation-card` measures it).

**CpuSnowGlobe.** A whole little world in one model with one material. Its vertices are white; the UV of each vertex is a list entry instead: u picks
one of 54 colors (a Color Ramp with steps), v says how much light was baked there (a second Color Ramp, warm where it is bright and cool in the shade).
So color and light can be changed in the material, and no texture is needed. The 55,000 triangles move in rigid parts (the dinosaur, the lid, the child,
Santa, his boot and his pompom), so the card keeps one set of vertices and a few matrices for each of the 30 frames. A part that gets larger or smaller must
do so evenly in all directions: one uneven scale and the card keeps every vertex of every frame, and the project file is four times as large. The project
file is the source of the sample; the model file is not in the repository.

Stage 1 changes no drawing and no file that `feat/302-r1`, `feat/367-375-380-land` or the branches of #394 touch, except lists: the
shader manifests and `Tools/test-features.json`.

**Warnings.** Our own form has no import settings, so nothing to warn about. For stage 7, the editor reads the `.exr` itself; it refuses
lossy compression, and says why.

## 12. Questions for the user

**Answered 2026-12-23:** 1 yes, inside the package; 2 yes, `.glb` first; 3 no: one value from 0 to 1 for everybody, not tied to the life (section 6).
Files with bones: yes, as the next stage after the first engine draws the card (stage 4b).

1. **Is the model kept inside the package, or picked in each engine?** Recommended: inside. It is the only way in which the effect looks alike in
   another engine without work, no import setting can break it, and Procedural Materials work at once. The price is a larger package (0.2 to a few MB each).
2. **Which file do we read first: an animated `.glb`, or a mesh with finished textures?** Recommended: `.glb` first. There is no layout to
   describe, so it works at the first try. Finished textures come after it (stage 7) and play until then through an engine material.
3. **Is "over the particle's life, once" the first value?** Recommended: yes for particles, because a breaking box then ends when its particle ends,
   whatever the lifetime. Direct Draw plays in real time.
