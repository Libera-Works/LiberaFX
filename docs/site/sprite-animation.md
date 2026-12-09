---
title: Animate particle textures
---

# Animate particle textures

Use **Sprite Animation** to cut an image into cells, arrange frames and apply the animation to the Sprite renderer of a **CPU Particle**, a **GPU Particle** or a **Direct Draw**. Each particle plays the animation using its own age; you do not need to build the frame calculation from nodes.

Renderers never hold a texture themselves: the texture belongs to the renderer's **material**, and the material plays the animation from the frame values the renderer sends it.

Before you start, add a particle container and provide a texture that your target engine can resolve. For an initial effect, use [Make a fountain](first-fountain.md).

## 1. Select the particle and open Sprite Animation

1. Select **CPU Particle**, **GPU Particle** or a Direct Draw in the main graph.
2. Open **Window → Sprite Animation**.
3. To change an existing animation, choose **Load selected node settings** first.

**Check:** you are editing the intended document and particle container. Loading settings reads the animation; applying settings writes it back.

## 2. Load the source image

Use the engine-asset picker when the connected editor supplies a texture catalog. You can also open a local image to edit and preview cells.

A **local image is a preview source**. Applying the animation uses the selected engine texture. Import or bind the same atlas in the engine, with the same pixel dimensions; the local PNG is not automatically embedded in the effect package.

## 3. Cut cells and arrange the track

1. In **Cut cells**, draw a rectangle around each image, then refine its pixel position and size on the right.
2. For an evenly spaced atlas, enter the cell size in **Grid (px)**. Use **Snap to grid** if helpful, then **Fill track from grid**.
3. Select a frame on the bottom **Timeline**. Insert, reorder or remove frames to set the playback order.
4. Set FPS, the playback range and looping. A frame's duration is measured in frames: at 8 FPS, a duration of 2 holds it for 0.25 seconds.

[![Released Sprite Animation editor with four glow cells, a frame preview and a four-frame timeline](../images/sprite-animation-en.png)](../images/sprite-animation-en.png)

The large area edits cells, the right side previews a frame, and the bottom controls frame order. In this example a local image is loaded without an engine, so Apply is disabled.

## 4. Preview and apply

1. Play the track and check **Frame preview**. Select a frame to inspect its crop.
2. Check that the engine texture and source dimensions match, then choose **Apply to selected node**. The animation is stored on the particle's Sprite renderer, and the texture goes into its material:
   * nothing wired to the Material pin: a new built-in **Sprite material** node is created and wired, using the texture (Alpha or Additive, following the renderer's blend mode);
   * an Engine Material: the texture replaces its first texture parameter;
   * a Procedural Material: the material is kept as it is and only the animation is stored. The material uses its own textures; to play the animation, it reads them with the **Sprite Flipbook** operation ([Procedural resources](procedural-resources.md#play-a-sprites-flipbook-in-a-procedural-material)).
3. Preview the effect in the connected engine. Check both the first particle and later particles: each should begin its own animation when born.

**Check:** reopen the particle's settings with **Load selected node settings**. The cells, frame order, durations and playback range should be restored.

If applying is unavailable, select the intended compatible node again and check the texture binding. A running frame preview alone does not establish an engine resource binding.

## Layer several parts

Use **Arrange parts** when a frame needs multiple cells, such as a core and a halo. Add parts, arrange their transforms and keys, then preview the composition before applying it. This is different from a simple grid flipbook, which selects one regularly spaced atlas cell at a time.

Each part is drawn as its own quad, so more parts mean more drawing work but no extra particles.

## How the material plays it

Both CPU and GPU particles play Sprite editor animations and compositions through the Sprite renderer's material (use the SDK from the same release). For each quad the renderer sends the current cell, the next cell, the blend between them and time values (frame position, frame count, phase, age), together with the Render Graph color, as per-instance custom data.

* The built-in **Sprite material** plays the animation by itself.
* Your own material plays it when it samples its texture through the flipbook values: `LiberaFlipbookSample` in Unity (`LiberaSprite.hlsl`) and Godot (`libera_sprite.gdshaderinc`), the `MF_LiberaFlipbook` material function in Unreal, or the **Sprite Flipbook** operation in a Procedural Material ([Procedural resources](procedural-resources.md#play-a-sprites-flipbook-in-a-procedural-material)). A material that ignores them shows its whole texture.
* Turn on **Frame blending** on the Sprite renderer to crossfade between frames, which helps in slow motion.

See the engine adapter's `USAGE.txt` for the material setup, and [CPU particles](cpu-particles.md) or [GPU particles](gpu-particles.md) for the renderers.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
