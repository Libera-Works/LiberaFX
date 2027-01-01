---
title: Sprite Animation
---

# Sprite Animation

Use **Sprite Animation** to cut an image into cells, arrange frames and apply the animation to the **Sprite Renderer** of a **Particle** card (CPU or GPU) or a **Direct Draw**. Each particle plays the animation using its own age; you do not need to build the frame calculation from nodes.

Renderers never hold a texture themselves: the texture belongs to the renderer's **material**, and the material plays the animation from the frame values the renderer sends it.

Before you start, add a particle container and provide a texture that your target engine can resolve. For an initial effect, use [Make a fountain](first-fountain.md).

## 1. Select the particle and open Sprite Animation

1. Select a **Particle** card (CPU or GPU) or a **Direct Draw** in the main graph.
2. Open **Window → Sprite Animation**.
3. To change an existing animation, choose **Load selected node settings** first.

**Check:** you are editing the intended document and particle container. Loading settings reads the animation; applying settings writes it back.

## 2. Load the source image

Use the engine-asset picker when the connected editor supplies a texture catalog. You can also open a local image to edit and preview cells.

A **local image is a preview source**. Applying the animation uses the selected engine texture. Import or bind the same atlas in the engine, with the same pixel dimensions; the local PNG is not automatically embedded in the effect package.

Sheets that LIBERA FX wrote itself, from a [texture](procedural-resources.md#write-pictures) or a [fluid](fluid.md#pictures), open with their cells and frames already in place.

## 3. Cut cells and arrange the track

1. In **Cut cells**, draw a rectangle around each image, then refine its pixel position and size on the right.
2. For an evenly spaced atlas, enter the cell size in **Grid (px)**. Use **Snap to grid** if helpful, then **Fill track from grid**.
3. Select a frame on the bottom **Timeline**. Insert, reorder or remove frames to set the playback order.
4. **Dark frame** adds a frame that shows nothing after the selected one. It uses an empty place of the sheet that is as large as the grid.
5. Set FPS, the playback range and looping. A frame's duration is measured in frames: at 8 FPS, a duration of 2 holds it for 0.25 seconds.

[![Released Sprite Animation editor with four glow cells, a frame preview and a four-frame timeline](images/sprite-animation-en.png)](images/sprite-animation-en.png)

The large area edits cells, the right side previews a frame, and the bottom controls frame order. In this example a local image is loaded without an engine, so Apply is disabled.

## 4. Preview and apply

1. Play the track and check **Frame preview**. Select a frame to inspect its crop.
2. Check that the engine texture and source dimensions match, then choose **Apply to selected node**. The animation is stored on the particle's Sprite renderer, and the texture goes into its material:
   * nothing wired to the Material pin: two new nodes are created and wired, an **Engine Texture** with the texture and a Procedural Material named **Sprite material** that plays the animation with it, blended as alpha;
   * an Engine Material: the texture replaces its first texture parameter;
   * a Procedural Material: an **Engine Texture** on it takes the texture. A material without one keeps its own textures, and only the animation is stored. To play the animation, the material reads its texture with the **Sprite Flipbook** operation ([Procedural resources](procedural-resources.md#play-a-sprites-flipbook-in-a-procedural-material)).
3. Preview the effect in the connected engine. Check both the first particle and later particles: each should begin its own animation when born.

**Check:** reopen the particle's settings with **Load selected node settings**. The cells, frame order, durations and playback range should be restored.

If applying is unavailable, select the intended compatible node again and check the texture binding. A running frame preview alone does not establish an engine resource binding.

<a id="share-an-animation"></a>
## Share an animation between effects

A flame flap or a hit ring is often used by many effects. Save it once as a **library animation** and let every effect use it: when you change the library animation, every effect that uses it changes too.

The bar above **Load selected node settings** shows whether the selected renderer has a **Local animation** (only this renderer) or uses a library animation (**Library: name (revision n)**):

* **Save as library** saves the renderer's animation as a new library animation (named after the text box, or the node) and makes the renderer use it.
* **Use library animation** makes the renderer use the animation chosen in the list. The renderer keeps a copy of it.
* **Make local** stops using the library animation; the renderer keeps its copy as a local animation.
* **Apply to selected node** on a renderer that uses a library animation saves the change as the next revision of the library animation, and every open effect that uses it follows at once. A locked library animation cannot be changed.

Library animations are files in the **Group library directory** (**Settings → Project → Projects and Folders**), next to the Graph Group library, so everybody who uses the same directory shares them. An effect keeps working without the directory: it builds with its copy. When the directory is there, builds always use the newest revision. The package stores each animation once, however many renderers or Effect nodes use it.

## Layer several parts

Use **Arrange parts** when a frame needs multiple cells, such as a core and a halo. Add parts, arrange their transforms and keys, then preview the composition before applying it. This is different from a simple grid flipbook, which selects one regularly spaced atlas cell at a time.

Each part is drawn as its own quad, so more parts mean more drawing work but no extra particles.

## How the material plays it

Both CPU and GPU particles play Sprite editor animations and compositions through the Sprite renderer's material:

* The **Sprite material** that Apply makes plays the animation by itself. It is an ordinary Procedural Material: double-click it to add steps, such as a soft edge, or to choose another blend.
* Your own **Procedural Material** plays it when you use the **Sprite Flipbook** operation ([Procedural resources](procedural-resources.md#play-a-sprites-flipbook-in-a-procedural-material)).
* A custom **Engine Material** plays it when the engine shader reads the flipbook values (see [Engine materials](engine-integration.md#engine-materials) for the shader contract). A material that ignores them shows its whole texture.
* Turn on **Frame blending** on the Sprite renderer to crossfade between frames, which helps in slow motion.

See [Particles](cpu-particles.md) or [Particles on the GPU](gpu-particles.md) for the renderers.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
