---
title: Light
---

[Home](index.md) · [Editor reference](editor-reference.md)

# Light

> **Audience:** Effect Artists & Designers — let sparks, flames and flashes light the ground and walls around them.

A **Light renderer** makes each particle a light. It is a renderer card, like Sprite and Decal, in three places:

* **CPU Light Renderer** in a CPU particle: each live particle lights what is near it. Put it beside the card that draws the particle itself. See [CPU particles](cpu-particles.md).
* **GPU Light Renderer** in a GPU particle: the same for many more particles. See [GPU particles](#gpu-particles) below.
* **Direct Light Renderer** in a [Direct Draw](direct-draw.md): one light, for example the flash of an explosion.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Light the ground

1. In a CPU particle, add a **CPU Light Renderer** (+ Add Renderer) beside its sprite.
2. Open the card's Render Graph and set **Radius**: how far the light reaches, in metres.
3. Set **Brightness**. 1 lights a white matte surface that faces the light from one metre away to white.
4. Fade the light with the **Color**: it is the particle's color unless you change it, so a particle that fades out takes its light with it.

The sample **CpuTrailLights** lights the floor with the heads of its trails.

## The light

The Render Graph ([Light contract](render-graph.md#light-contract)) gives each particle's light:

| Output | Type | Default | Meaning |
| --- | --- | --- | --- |
| Position | Position | the particle's position | Where the light is. |
| Color | Color | the particle's color | The color of the light. Its alpha multiplies the strength. Colors above 1 are stronger. |
| Brightness | Scalar | 1 | Strength. Twice the distance gets a quarter of the light. |
| Radius | Scalar | 3 | Metres. The light falls smoothly to nothing here. |

A light takes no material and has no picture of its own: use a sprite for what the eye sees of the spark.

## GPU particles

The **GPU Light Renderer** has the same outputs and settings. Two things are different:

* **Bounds.** The CPU does not know where GPU particles are, so a camera draws their fake lights only while it sees the particle's box. Make the [Bounds](draw-order.md#bounds) large enough for what the lights reach, not only for the particles: a light that shines out of the box goes out when the box leaves the picture.
* **Engine lights follow late.** The engine needs the lights on the CPU, so their places come back from the graphics card 2 to 3 frames later. With fast sparks the light trails a little behind. Fake lights are exact: they never leave the graphics card.

An engine light belongs to a particle's place in memory, so a particle that is born where another has just died may go on with its light.

## What a light does not do

* **No shadows, and it goes through walls.** Nothing stops the light. Near a thin wall or floor, choose a Radius that ends before the other side.
* It lights the scene, not the effect's own unlit sprites.
* A fake light lights only what the camera sees: reflections and mirrors do not show it, and translucent objects are not lit.
* A fake light does not know the color of a surface. It takes the hue from the picture and guesses the brightness, so a black floor glows a little more than it should.

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| Light type | Fake light | **Fake light** is meant for many lights: it is drawn over the picture. **Engine light** is a real light of the engine. |
| Engine lights at once | 8 | How many particles of the card are engine lights at the same time, 1 to 4096. Fake lights need no such number: every live particle is one (up to 4096 of a CPU card). |

When more particles want to be engine lights than are allowed, the strongest win: bright ones with a large radius first. A light stays on until another is clearly stronger (1.25 times), and such a change fades over a tenth of a second.

## The size of the fake lights

All fake lights that a camera sees are added up in a picture of their own, which then goes onto the camera's picture once. That picture may be smaller, because light is soft. This saves time with many or large lights.

The game sets its size, for example in its graphics options, and can change it at any time:

| Value | Size of the lights' picture |
| --- | --- |
| 0 (automatic, the default) | About 540 lines high: half the width and height in Full HD, a quarter in 4K |
| 1, 0.5, 0.33, 0.25 | That part of the width and height. Other values take the nearest of these |

Too small a value shows first at thin objects in front of a lit wall and at very small lights.

In Godot, call `LiberaFxQuality.set_fake_light_resolution(0.5)`. The value at the start is the project setting **Libera Fx › Quality › Fake Light Resolution**. `LiberaFxQuality.get_used_fake_light_resolution(camera)` tells what a camera uses now.

In Unity, set `LiberaFxQuality.FakeLightResolution = 0.5`. `LiberaFxQuality.UsedFakeLightResolution(camera)` tells what a camera uses now. Fake lights need no setting there: a camera that sees one gets the pass and its depth texture by itself. In the Built-in pipeline that camera also draws into a texture meanwhile (`forceIntoRenderTexture`).

In Unreal Engine, call **Set Fake Light Resolution** of the Libera quality library (Blueprint or C++, `ULiberaQualityLibrary`). **Get Used Fake Light Resolution** tells what a player's view uses now. Fake lights need no project setting.

## Limits of the engine

With Compatibility as the engine's renderer, Godot cannot draw fake lights, and Mobile cannot while MSAA is on. There a fake light becomes an engine light, the log says so once, and **Engine lights at once** counts.

In Unity, a graphics card that cannot read a buffer in the vertex shader (some with OpenGL ES) cannot draw fake lights either. The same happens there.

In Unreal Engine's Forward renderer, and in Mobile without Mobile Deferred, the same happens while MSAA is on. In Forward, a view of an orthographic camera then shows no light at all (see below).

In Unreal Engine's Mobile renderer without Mobile Deferred, fake lights are drawn after the translucent objects. There a smoke or a glass in front of a lit wall is lit with it. The other renderers of Unreal Engine draw them before.

Engine lights share the engine's own limits with the lights of your scene. In Godot, Mobile and Compatibility as the engine's renderer light one mesh with at most 8 of these lights, and Compatibility shows 32 in a frame unless the project setting is raised; Forward+ takes 512 in view. Split a large floor into pieces if lights are missing on it.

In Unity's URP, set **Additional Lights** in the URP asset to Per Pixel. With the Forward rendering path one object takes at most 8 lights, and the asset's **Per Object Limit** can be lower; Forward+ has no limit for one object. In the Built-in pipeline, **Pixel Light Count** in the Quality settings says how many lights an object gets at full quality; the others are rougher. Built-in lights also get weaker with the distance in their own way: at half the radius they look as in the other engines, closer to the light a little darker, and farther out a little brighter.

Unreal Engine's Mobile renderer without Mobile Deferred ignores engine lights until the project sets `r.Mobile.Forward.EnableParticleLights=1`; the log says so once. Deferred and Forward need no setting.

Unreal Engine's Forward renderer draws no engine lights in the view of an orthographic camera (5.9). The engine's own point lights are missing there too. Use fake lights for such a view, without MSAA.

Engine lights have no shadows and are not part of baked light or fog.

## Several cameras

Every camera sees the same lights. A camera that a LOD row leaves out does not see a fake light; an engine light is one object in the scene and is on while any camera needs it. If its Render Graph reads the camera, it follows one camera, [as a decal does](decal-renderer.md#one-camera), and the card shows a note.

A light draws into the scene only, not into a [Render Texture target](render-targets.md).
