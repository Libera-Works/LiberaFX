---
title: Light
---

[Home](index.md) · [Editor reference](editor-reference.md)

# Light

> **Audience:** Effect Artists & Designers — let sparks, flames and flashes light the ground and walls around them.

A **Light renderer** makes each particle a light. It is a renderer card, like Sprite and Decal, in two places:

* **CPU Light Renderer** in a CPU particle: each live particle lights what is near it. Put it beside the card that draws the particle itself. See [CPU particles](cpu-particles.md).
* **Direct Light Renderer** in a [Direct Draw](direct-draw.md): one light, for example the flash of an explosion.

> **Today:** the lights work in Godot, as engine lights. Unreal Engine and Unity leave the card out: the rest of the effect plays, the log says so once, and the effect's statistics count it. Fake lights come next; until then a card set to Fake light makes engine lights.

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
| Brightness | Float | 1 | Strength. Twice the distance gets a quarter of the light. |
| Radius | Float | 3 | Metres. The light falls smoothly to nothing here. |

A light takes no material and has no picture of its own: use a sprite for what the eye sees of the spark.

## What a light does not do

* **No shadows, and it goes through walls.** Nothing stops the light. Near a thin wall or floor, choose a Radius that ends before the other side.
* It lights the scene, not the effect's own unlit sprites.

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| Light type | Fake light | **Fake light** is meant for many lights: it is drawn over the picture. **Engine light** is a real light of the engine. |
| Engine lights at once | 8 | How many particles of the card are engine lights at the same time, 1 to 4096. |

When more particles want to be lights than are allowed, the strongest win: bright ones with a large radius first. A light stays on until another is clearly stronger (1.25 times), and such a change fades over a tenth of a second.

## Limits of the engine

Engine lights share the engine's own limits with the lights of your scene. In Godot the Mobile and Compatibility renderers light one mesh with at most 8 of these lights, and Compatibility shows 32 in a frame unless the project setting is raised; Forward+ takes 512 in view. Split a large floor into pieces if lights are missing on it.

Engine lights have no shadows and are not part of baked light or fog.

## Several cameras

A light is one object in the scene, and every camera sees the same one. If its Render Graph reads the camera, it follows one camera, [as a decal does](decal-renderer.md#one-camera), and the card shows a note.

A light draws into the scene only, not into a [Render Texture target](render-targets.md).
