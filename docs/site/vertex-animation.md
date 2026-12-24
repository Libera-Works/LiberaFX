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
3. Wire the node to the **Model** input of a **CPU Model Renderer** or of a **Direct Draw** with a Model Renderer.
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
* **Drawing**: like a model that does not move, and a few texture reads for each vertex.
* The largest sizes are in [Limits and costs](limits-and-costs.md).

## Not possible yet

* **GPU Particles** do not draw one. Use a CPU Particle or a Direct Draw.
* An **Engine Material** cannot move it, because the movement is in the shader that LIBERA FX makes. Use a Procedural Material.

An AI assistant uses the tool `libera_vertex_animation` ([MCP guide](mcp-guide.md)).
