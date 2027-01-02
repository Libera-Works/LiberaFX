---
title: Renderer
---

[Home](index.md) · [Direct Draw](direct-draw.md) · [Render Graph](render-graph.md) · [Material Parameters](material-parameters.md) · [Draw Order](draw-order.md)

# Renderer

> **For:** effect artists. Choose how a motion appears on the screen. How to use each renderer, with its settings, is on the pages that this one links to.

A **Renderer** is the costume of an effect. One dance looks like another role when the dancer changes clothes. In the same way, one motion of particles is a shower of sparks when you draw glowing dots, a flock of birds when you draw models with wings, and shooting stars when you draw bands. One particle can wear several costumes at once.

![The same particles three times: only glowing dots, with tails added, and with light on the floor added](images/renderer-dots-tails-light.png)

These are the same particles at the same moment: on the left only a Sprite, in the middle a Ribbon is added, and on the right a Light as well (sample `CpuTrailLights`).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

<a id="renderers"></a>

## Which one do I need? {#which}

| I want… | Use | More |
| --- | --- | --- |
| sparks, smoke, light, a flame from a flipbook | [Sprite](#sprite) | [Sprite Animation](sprite-animation.md) |
| debris, leaves, birds, a magic sword | [Model](#model) | [Vertex Animation](vertex-animation.md) |
| water or slime whose drops melt together | [Metaball](#metaball) | |
| a sword trail, a rope, a beam, lightning | [Ribbon](#ribbon) | [Ribbon](ribbon-renderer.md) |
| burn marks, footprints, a magic circle on the ground | [Decal](#decal) | [Decal](decal-renderer.md) |
| sparks that light the floor and walls | [Light](#light) | [Light](light-renderer.md) |
| a blast that smears the view around it | [Radial Blur](#radial-blur) | [Post process](engine-integration.md#post-process) |
| heat haze or a shock wave that bends the view | [Render Target](#where-it-draws-targets) | [Render Target](render-targets.md) |
| a single thing, without particles | [Direct Draw](#use) | [Direct Draw](direct-draw.md) |

## Make one and use it {#use}

1. **Choose the place.** To draw particles, open a **Particle** card ([Particles](cpu-particles.md#5-renderers-choose-how-particles-look), [Particles on the GPU](gpu-particles.md#gpu-renderers-and-materials)). For a single thing, such as a glowing ring or a shield, add a [Direct Draw](direct-draw.md).
2. **Add a card.** Click **+ Add Renderer** and choose one of those below.
3. **Connect the look.** The node outside gets a **Material** pin with the name of the card. Connect a material to it.

**Tip:** you can stack as many cards as you like. For a spark, a Sprite draws the glowing dot, a Ribbon its tail and a Light the glow on the floor.

## Choose a renderer {#choose}

### Sprite

A flat picture that faces the camera. It is light, and you will use it most.

**Use it for:** sparks, smoke, flames, snow, glitter.

| Setting | Small | Large |
| --- | --- | --- |
| **Draw scale** | You see each one by itself | They overlap and look like one cloud or one light |

**Tip:** with nothing connected it is a plain square. To make it glow, connect a [Procedural Material](procedural.md#blend) with **Additive** blending.

More: [Sprite Animation](sprite-animation.md) · [Soften it where it meets the ground](procedural-resources.md#soft-particles)

### Model

A solid model, with depth from every side.

**Use it for:** pieces of rock, leaves in the wind, a swarm of butterflies, a tornado, a shield.

| Which model | Good for |
| --- | --- |
| **Engine Model** | Rocks and weapons made with care |
| **Procedural Model** | Tornadoes and vines that change their shape while they play. [How to make one](procedural.md#models) |
| [Vertex Animation](vertex-animation.md) | Birds that beat their wings, a box that breaks |

**Tip:** for small things far away take a Sprite. It is lighter, and you hardly see a difference.

<a id="toon-smoke"></a>

#### The smoke of a drawn explosion

![CpuToonSmoke with Burning 0, 0.7 and 1, early and while it tears: light dust, burning smoke and heavy black smoke](images/toon-smoke.jpg)

Open `CpuToonSmoke.lfxproj`. One lumpy ball is drawn for each particle, and all of them go the same way, one behind the other. So the smoke stays one body.

* **How it burns:** the game sets the Input Property **Burning**. 0 is light dust, 0.7 is burning smoke, 1 is heavy black smoke.
* **As if drawn by hand:** **Drawings a second** is 12, so the smoke stands still between two drawings. Take 60 for a smooth movement.
* **How it goes:** after 2.5 seconds holes eat the lumps, the side towards the fire first. The shreds drift outward. The numbers are in the group **Numbers of the end** in Update.
* **The look:** the material **Tones of the smoke** paints four tones by the side a point faces ([Surface Normal](procedural.md#surface-normal)). They do not follow the lights of the scene.

### Metaball

Particles that come close melt into one smooth body.

**Use it for:** drops of water, slime, lava, mercury.

**Shape** makes the particles boxes, capsules or rings, which melt into each other in the same way ([Render Graph](render-graph.md#metaball-shapes)).

| Setting | Small | Large |
| --- | --- | --- |
| **Iso Level** | It is fat, and even distant particles melt together | It gets thin and falls apart into single balls |
| **Voxel Size** | A smooth surface; heavy | A surface with corners; light |

**Tip:** keep Voxel Size large while you work, and lower it at the end.

<a id="metaball-fill"></a>

#### Fill a space or a shape

For water in a vessel, or a figure of slime, the body must have no holes. Choose the way by the shape:

| To fill | Use | Balls |
| --- | --- | --- |
| a box, a capsule, a ring or a ball | **one** particle with that **Shape** and its **Size** ([Render Graph](render-graph.md#metaball-shapes)) | 1 |
| a space made of a few of them | one such particle for each part; they melt into each other | a few |
| a model | a **Point File** with [Points: Spread through the inside](point-sets.md#point-files-fill), and one ball on each point | 200 to 2,000 |

Drops that fall into the body are more particles of the **same** system: give them the shape **Sphere**.

**Balls in a model, step by step:**

1. In the Attribute Graph, add a **Point File** with a closed model. Set **Points** to **Spread through the inside** and **Count** to 500.
2. In the particle system, wire **Point Set Count** into **Initial Burst**, so that each point gets one particle.
3. In Spawn, wire **Particle ID** into **Point Set Sample → Index**, with **Pick** on **Vertex**. Wire its Location into **Read Point Attributes**, and the Position through **Transform Point** with the emitter's matrix.
4. In the Render Graph of the Metaball card, set **Radius** to 1.6 × the spacing of the points. The spacing is the cube root of (volume ÷ Count): 500 points in 10 litres (0.01 m³) are 0.027 m apart, so Radius is 0.043 m.
5. Set **Voxel Size** to about half the spacing.

* With an **Iso Level** of 0.5 and a weight of 1 this Radius leaves no hole. The surface lies up to half a spacing outside the model. More points follow the model more closely; fewer are rounder and cheaper.
* **Few balls:** the points are in such an order that the first ones fill the model alone. Burst fewer particles and take the spacing of their number.
* **A shape that moves:** do step 3 in **Update** too. The particles then stay in the shape when the effect moves or turns. To let the body wobble, add a noise to the Position there.
* **A level that rises:** give a ball the Radius 0 while its height is above the level.
* A model of the **engine** has no inside here, and a shape made in the editor only the places by chance of **Emit from Shape**. Use a file of it.

<a id="water-magic"></a>

#### A spell of water

![Four moments of CpuWaterMagic: two bands draw a ring, they melt into one ball, the ball bursts into arms, the arms tear into drops](images/water-magic.jpg)

Open `CpuWaterMagic.lfxproj`. No force moves this water: in **Update** every ball finds its place by its number and the time.

* **Place and size:** the water is where the effect is, and as large as the effect. Move and scale the effect to hit something. **Middle of the spell** lifts the ball 1.55 m; set it to 0 to have the ball on the effect itself.
* **The moment of the hit:** the ball bursts 3.95 seconds after the start. The game then hears the signal **WaterBurst**.
* **Another look each time:** one angle comes from the [seed](quaternion-random.md) of the play. The same seed gives the same water.
* **Loose drops** are small models, not metaballs. Many loose metaballs far apart need a large grid, and that is heavy.
* **The look** is in two materials. **Bends the picture** shifts what is behind the water. **Water** paints its colour, the sky on its rim and the highlights. The highlights are painted, so they do not follow the lights of the scene.

<a id="ribbon-and-decal"></a>

### Ribbon

One band through a row of points. The [Topology](topology.md) decides which points it joins.

**Use it for:** sword trails, ropes, beams, lightning, the tails of shooting stars.

| Setting | Small | Large |
| --- | --- | --- |
| **Width multiplier** | A thin thread of light | A broad band. In tight bends its inner side gets narrower |

**Tip:** for a glowing line, take the material **Glowing Line for ribbons** from the node list. It has a white core and a soft edge at once.

More: [Ribbon](ribbon-renderer.md)

### Decal

A picture that sticks to the ground and walls, also where they are uneven.

**Use it for:** burn marks, footprints, a magic circle on the ground, splashes of paint.

| Setting | Small | Large |
| --- | --- | --- |
| **Max angle** | Only on surfaces that look up, not on walls | On every surface in its box |

**Tip:** a decal needs a material that was made for the decals of your engine.

More: [Decal](decal-renderer.md)

### Light

Lights the floor and walls around each particle. You do not see the light itself, so combine it with a Sprite.

**Use it for:** sparks, the flash of an explosion, a fireball in flight.

| Setting | Small | Large |
| --- | --- | --- |
| **Brightness** | A faint tint | The floor and walls turn white |
| **Radius** | Only the ground beside it is lit | The light fills the room |

**Tip:** it casts no shadows and goes through walls. Near a thin wall, take a small Radius.

More: [Light](light-renderer.md)

### Radial Blur

Smears the view outward from each particle, as far as its Reach. Big and small blasts can stand side by side, as many as you like, and each keeps its own look.
You do not see the particle itself, so combine it with a Sprite.

**Use it for:** explosions, heavy hits, a swirl of magic (**Spin**).

| Setting | Small | Large |
| --- | --- | --- |
| **Strength** | A faint tremble | Full streaks |
| **Reach** | Only what stands beside the blast | The whole street |
| **Length** | Short streaks | Long streaks |
| **Falloff** | The blur fades evenly | It stays close to the middle |

These values are in the card's Render Graph. Let Strength fall with **Normalized Age**, so the blur ends with the particle.

**Tip:** the scene needs a **LIBERA Post Process Controller**. What stands in front of the blast stays sharp; behind the camera nothing blurs. The sample is **BlastField**.
Above a few hundred places at once, use fewer particles with a longer Reach.

More: [Post process](engine-integration.md#post-process) · [Render Graph](render-graph.md#radial-blur-contract)

## Refine the drawing {#refine}

<a id="place-each-item-render-graph"></a>

### Turn or tint each one: Render Graph

Changes the direction, size and colour of what is drawn. The motion of the particles stays the same.

**Use it for:** sparks that get longer when they are fast, arrows that point where they fly, smoke that always faces the camera.

**Tip:** for the usual directions, one node is enough: choose a mode of **Facing**, or place the group **Flat on Ground** or **Stretch by Speed** ([Which way it faces](render-graph.md#which-way-it-faces)).

More: [Render Graph](render-graph.md)

<a id="where-it-draws-targets"></a>

### Bend the view: Render Target

The particles do not appear on the screen; they shift the picture behind them.

**Use it for:** heat haze, shock waves, an invisible enemy.

**Tip:** play the sample `DistortionShockwave` above a floor with a pattern, and you see the bending well.

More: [Render Target](render-targets.md)

<a id="which-draws-first-draw-order"></a>

### Which one is in front: Draw Order

Decides if sparks are in front of the smoke or hidden by it.

**Use it for:** sparks that you cannot see because of the smoke, layers that flicker.

More: [Draw Order](draw-order.md)

### Less in the distance and on small devices: Quality and LOD {#quality}

Chooses which cards are left out when the effect is far away or the device is weak.

**Use it for:** a fire that loses its fine dust in the distance but keeps its flames.

More: [Quality and LOD](quality-lod.md)

<a id="materials-and-textures"></a>

## What you can connect to the pins

| Connected | What you see |
| --- | --- |
| Nothing | A stand-in: a coloured square, the model as it came, a white ribbon |
| **Procedural Material** | A look made with nodes, which can use the colour and age of the particle. [How to make one](procedural.md#pictures) |
| **Engine Material** | The look of a material that you made in your game engine. [Material Parameters](material-parameters.md) hand it values for each particle |

Textures go into a material, never straight into a card.

To use values of the particles in a **Procedural Material**, choose them in the card's Inspector under **Particle values → Material**. Their number is limited. A Model card takes 12 numbers (a value made of three numbers, such as a direction, counts as three). A Ribbon card on the GPU takes 16 numbers, together with those its Render Graph reads. A Model card on the GPU takes no whole numbers. A Metaball card does not have this setting.

## Together with the other domains {#together}

| Domain | Example |
| --- | --- |
| [Particle](particle.md) | Draw one particle three times: as a glowing dot, as a tail and as light on the floor. |
| [Attribute](attribute.md) | Draw the points of a circle as a glowing ring, without particles. |
| [Field](field.md) | Put the moving smoke of a Fluid 2D on a Ribbon. |
| [Topology](topology.md) | Show the lines between particles as Ribbons. |
| [Constraint](constraint.md) | Put the texture of a rope on a rope that swings. |
| [Procedural](procedural.md) | Use models and materials made with nodes. |

## Next steps

- Put the sample `CpuTrailLights` near a floor, and take away its dots, tails and light one after the other.
- [Direct Draw](direct-draw.md), to draw one thing without particles.
- [Node reference](node-reference.md), for every renderer and its pins.
