---
title: Vertex Animation
---

[Home](index.md) · [Render Graph](render-graph.md) · [CPU particles](cpu-particles.md) · [Direct Draw](direct-draw.md)

# Vertex Animation

> **Audience:** Effect Artists & Designers — use a model that moves by itself: a waving flag, a box that breaks.

A **Vertex Animation** is a model together with its movement. You make both in your 3D tool and save them as one animated
`.glb`. The editor reads the file once and stores every frame in the project. In the game a texture holds the frames and the
graphics card reads them: nothing is simulated, there are no bones, and a hundred copies can each be at another moment.

Open `Assets/Samples/CpuButterflies.lfxproj` and play it: ten butterflies, one model. The file moves the wings and the body, and
Update makes the way through the air. Every butterfly has a clock of its own, so they never move in step. **Speed**, in the block
Clock of Update, makes all of them slower or faster: 1 is the speed of a real butterfly.

## Which engines draw it

Unreal draws it with Deferred as the engine's renderer (Forward and Mobile are not tested yet), Unity in URP and in the Built-in pipeline, on
every device with compute shaders, and Godot with each of the engine's three renderers. The table is in
[Engine differences](engine-differences.md).

## Make one

1. Add a **Vertex Animation** node.
2. Select it, press **Choose File…** and pick an animated `.glb`. The card shows a picture of the movement.
3. Wire the node to the **Model** input of a **CPU** or **GPU Model Renderer**, or of a **Direct Draw** with a Model Renderer.
4. For the colours, wire a [Procedural Material](procedural-resources.md) to **Material**. It gets the UV, the normals and the
   vertex colours of the file, with the plain colours of its materials in them. Without one, the model is drawn in one colour.

What is read: every mesh of the file, nodes that move, turn and change their size, bones (a skin), and shape keys (morph
targets). Bones are only used to make the frames: the texture then holds the place of every vertex, so the game needs no
skeleton. Of a material, its plain colour is read and becomes the colour of its vertices; textures are not read. A `.glb` says its axes and its unit, so there is nothing
to set.

## Settings

| Setting | What it does |
| --- | --- |
| **Animation** | Which animation of the file is played, when it has several. |
| **Loop** | *As in the file*: it loops when it ends as it began. *On*, *Off*: as you say. A single swing of a sword may end as it began, too: set it to *Off* to play it once. |
| **Start** | With a loop. *Together*: all copies start at the first frame. *Random*: each particle starts at its own place. |
| **Frames a second** | How many frames are stored for each second, 30 at first. The game blends between two frames, so slow movements need fewer. A cut of a sword takes about 0.1 s, which is only three frames: use 60 for it. Twice the frames need twice the memory. |

**Read Again** takes the file once more after you saved it in the other tool. The state line shows the number of frames, the size in
metres and the memory of the texture. The file itself is not needed any more once it is read: neither in the game nor on another PC.

## When it plays

By itself it plays at the speed of the file. A particle uses its own age, a Direct Draw the time of the effect. A loop goes round;
without a loop the model stops at its last frame and stays there.

**To decide yourself**, open the **Render Graph** of the Model Renderer. While its Model is a Vertex Animation, the **Render Output**
has the input **Animation**. It takes a value from 0 (the first frame) to 1 (the last frame), and nothing else moves the model then.
Some ideas:

* The box breaks over the life of its particle: **Normalized Age** of Render Particle.
* A flower opens as the player comes near: an [Input Property](game-io.md) from 0 to 1.
* A slow start: the age through a curve.

With a loop, 1 is the first frame again.

## What it costs

* **Memory**: a model whose parts only move and turn (a breaking box) stores a few numbers for each part and frame. A model that
  bends (a flag, shape keys) stores one for each vertex and frame: 1,000 vertices and 60 frames are half a megabyte.
* **Drawing**: like a model that does not move, and a few texture reads for each vertex. For many copies take **GPU Particles**: then the graphics
  card also works out where each one is and how far its movement is.
* The largest sizes are in [Limits and costs](limits-and-costs.md).

## Textures that you have already {#engine-material}

Some 3D tools write such a movement as a model and a **vertex animation texture**, together with a material for one engine. That works too: the
engine's material moves the vertices, and LIBERA FX gives each particle its own time.

| | Take the **Vertex Animation** node | Take a texture and an **Engine Material** |
| --- | --- | --- |
| You have | an animated `.glb` | a model, a texture and a material that plays it |
| Another engine | nothing to do | import both again and make the material again |
| Colours | a [Procedural Material](procedural-resources.md) | your own material, with the engine's light |
| Liquids whose triangles change | no | when your material can do it |
| In the preview of the editor | it moves | it does not: look at it in the engine |

**In the effect**

1. Wire an **Engine Model** and an **Engine Material** into the **CPU** or **GPU Model Renderer**.
2. Open its **Render Graph**, select the **Render Output** and tick `libera.params/ParticleTime` under **Material parameters**
   ([Material Parameters](material-parameters.md#pass)). It holds the age in seconds, the age / lifetime, the lifetime, and a random number
   that each particle keeps.
3. In the material, make the place in the movement from it, 0 to 1:

| The particle plays it | Place |
| --- | --- |
| once in its life | `age / lifetime` |
| as a loop, each from its own start | `fraction of (age / lifetime + random number)` |
| at the speed of the file | `fraction of (age * frames a second / frames)` |
| as your graph says | a [parameter of the project](material-parameters.md#project-list) with a wire |

**The model and the texture**

* The examples below read a texture with a column for each vertex and a row for each frame. A texel holds how far the vertex moves from its rest,
  in the model's own axes and in the engine's unit. The model's second UV holds the middle of the vertex's column.
  Other tools use other layouts: keep the part of your material that reads the texture, and change only where its time comes from.
* Import the texture without compression, without sRGB, without mips and without a filter. With any of them the model tears.
* The box around the model is that of its rest. When it moves out of the box, it can vanish at the edge of the view: make the box larger, as below.

**Unreal.** Put this into a **Custom** node:

```hlsl
// Inputs: Movement (Texture Object), Column (TexCoord 1), Time (Libera Parameter). Output: float3
const float frames = 8;
float place = frac(Time.y + Time.w);
float frame = place * frames, first = floor(frame);
float3 a = Texture2DSampleLevel(Movement, MovementSampler, float2(Column.x, (first + 0.5) / frames), 0).xyz;
float3 b = Texture2DSampleLevel(Movement, MovementSampler, float2(Column.x, (fmod(first + 1, frames) + 0.5) / frames), 0).xyz;
return lerp(a, b, frame - first);
```

Wire it into **Transform Vector** from *Instance & Particle Space* to *World Space*, and that into **World Position Offset**. So the movement
turns and grows with its particle. Turn on **Used with Instanced Static Meshes** in the material. In the mesh, turn on
**Use Full Precision UVs**, and enlarge the box with **Positive** and **Negative Bounds Extension**.

**Unity.** For CPU Particles, with the Built-in pipeline:

```hlsl
#include "UnityCG.cginc"
#include "<LIBERA FX>/Runtime/LiberaParams/Parameters.hlsl"
#include "<LIBERA FX>/Runtime/LiberaParams/ModelSpace.hlsl"
sampler2D _Movement;
float _Frames;
struct appdata { float4 vertex : POSITION; float2 column : TEXCOORD1; float4 liberaRow : TEXCOORD6; };
struct v2f { float4 position : SV_POSITION; };
v2f vert(appdata v)
{
    v2f o;
    float4 time = LIBERA_PARAMETER(libera, ParticleTime, v.liberaRow);
    float place = frac(time.y + time.w);
    float frame = place * _Frames, first = floor(frame);
    float3 a = tex2Dlod(_Movement, float4(v.column.x, (first + 0.5) / _Frames, 0, 0)).xyz;
    float3 b = tex2Dlod(_Movement, float4(v.column.x, (fmod(first + 1, _Frames) + 0.5) / _Frames, 0, 0)).xyz;
    float3 position = LiberaModelPosition(v.vertex.xyz, v.liberaRow) + lerp(a, b, frame - first);
    o.position = UnityObjectToClipPos(float4(LiberaModelToObjectPosition(position, v.liberaRow), 1));
    return o;
}
```

For GPU Particles, include `LiberaGpuModel.hlsl` too, as in [Engine integration](engine-integration.md), and call `UNITY_SETUP_INSTANCE_ID(v)` first.
In Shader Graph the sub graphs of [The model's own space](material-parameters.md#model-space) do the same for CPU Particles. For the box, give *Auto* bounds some
padding, or use *Fixed* bounds.

**Godot.**

```glsl
shader_type spatial;
#include "res://addons/liberafx/shaders/params/parameters.gdshaderinc"
uniform sampler2D movement : filter_nearest;
uniform float frames = 8.0;
void vertex() {
	vec4 time = LIBERA_PARAMETER(libera_ParticleTime);
	float place = fract(time.y + time.w);
	float frame = place * frames;
	float first = floor(frame);
	vec3 a = textureLod(movement, vec2(UV2.x, (first + 0.5) / frames), 0.0).xyz;
	vec3 b = textureLod(movement, vec2(UV2.x, (mod(first + 1.0, frames) + 0.5) / frames), 0.0).xyz;
	VERTEX += mix(a, b, frame - first);
}
```

For the box, set **Custom AABB** of the mesh, or give *Auto* bounds some padding.

*A test plays a small cloth in the three engines this way, on turned and scaled CPU and GPU Particles, each at its own place: Unreal with Deferred, Unity
with the Built-in pipeline, Godot with its three renderers. The Compatibility renderer of Godot has no GPU Particles. Normals from a second texture, and
pieces that turn, were not tested.*

## Not possible yet

* An **Engine Material** cannot move this node's model, because the movement is in the shader that LIBERA FX makes. Use a Procedural Material, or
  [a texture of your own](#engine-material).

An AI assistant uses the tool `libera_vertex_animation` ([MCP guide](mcp-guide.md)).
