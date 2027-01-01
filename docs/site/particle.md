---
title: Particle
---

[Home](index.md) · [Particles](cpu-particles.md) · [Particles on the GPU](gpu-particles.md) · [Goal](particle-goals.md)

# Particle

> **For:** effect artists. What you can make with particles, when to use what, and what you see when you change the settings.

A **Particle** is a small thing that is born, moves and is gone. Think of the sparks of a campfire: each one is only a glowing dot, but new ones keep coming, rise, cool down and vanish, and so the fire looks alive. With their number, speed and life you make rain, snow or an explosion.

![Two fireworks: sparks in the shape of a star, and sparks that fall with long tails](images/firework-samples.png)

Both fireworks are particles. On the left they spread into a star (sample `CpuPointSetFireworks`); on the right they fall with long tails (`GpuFireworks`).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Which one do I need? {#which}

| I want… | Use |
| --- | --- |
| a fountain, smoke or rain that keeps coming | [A steady stream](#rate) |
| an explosion or the dust of a landing, all at once | [All at once](#burst) |
| particles from inside a ball, the rim of a ring or a character's skin | [Where they start](#where) |
| a narrow jet, or sparks to every side | [Direction and speed](#velocity) |
| particles that grow, change colour and fade | [Change over life](#over-life) |
| particles that fall, drift or whirl | [Forces](#forces) |
| particles that bounce on the floor, or stay where they land | [Collide](#collide) |
| particles that gather into letters, or return to their place | [Goal](#goals) |
| new particles where one died | [Event Points](#events) |

## Make one and use it {#use}

1. **Place the particles.** Put a **Particle** card into the Effect Graph (**New CPU Particle** sets **Runs on** to **CPU**, **New GPU Particle** sets it to **GPU**) and double-click it.
2. **Say how many.** On the **Emission** card, set how many come each second, or how many come at once.
3. **Say how they are born.** On the **Spawn** card, set place, speed, life, size and colour.
4. **Say how they live.** On the **Update** card, add gravity or wind, and change colour and size.
5. **Join them, if you like.** In **Connect**, join them into tails, ropes or cloth. [Topology](topology.md), [Constraint](constraint.md)
6. **Choose the look.** With a renderer card they become glowing dots, puffs of smoke, models or tails. [Renderer](draw.md)

**Tip:** to learn it with your hands, start with [Make a fountain](first-fountain.md).

## CPU and GPU {#cpu-or-gpu}

Every particle system uses the same **Particle** card with the same Flow (**Emission → Spawn → Update → Connect → Renderers**). Choose **CPU** (default) or **GPU** in the card's **Runs on** setting; you can switch back and forth without losing your graphs or renderers. When in doubt, start on **CPU**.

| | Runs on **CPU** | Runs on **GPU** |
| --- | --- | --- |
| Good at | Sparks, debris and rockets, where each one counts | Sandstorms, magic dust and heavy snow that fill the space |
| How you build it | Spawn, Update, Connect and Renderer graphs | The same graphs (CPU-only Signal and neighbour nodes stay grey with a reason if switched) |
| Only here | **Nearby Particles**, **Particle Output** and Signals inside stages | Huge counts on the GPU and same-frame flow from a [Fluid](fluid.md#drive-another-gpu-particle-system) |

**Tip:** one effect can have both: the sparks that you look at on the CPU, the fine dust around them on the GPU.

More: [Particles](cpu-particles.md) · [Particles on the GPU](gpu-particles.md)

## Give birth to particles {#birth}

### A steady stream: Emitter Rate {#rate}

Emits a number of particles each second.

**Use it for:** fountains, smoke, campfires, rain, snow.

| Setting | Small | Large |
| --- | --- | --- |
| The rate of **Emitter Rate** | You see single particles | They overlap and look like one body; heavier |

**Tip:** the number on the screen is about "rate × life". With a longer life the stream looks thicker, without a higher rate. Sample: `CpuFountain`

More: [Emission](cpu-particles.md#continuous-or-burst)

### All at once: Initial Burst {#burst}

Emits a number of particles at the moment of the start, or each time a signal comes.

**Use it for:** explosions, hit sparks, landing dust, fireworks.

| Setting | Small | Large |
| --- | --- | --- |
| **Count** | A few sparks that you can count | A full, dense blast |

**Tip:** let life and speed vary. If all are the same, they vanish in the same instant and look artificial. Sample: `CpuRadial`

More: [Emission](cpu-particles.md#continuous-or-burst)

### Where they start: Emit from Shape {#where}

Emits from a sphere, a box, a circle or a shape of your own.

**Use it for:** the ring of a magic circle, a burning sword, an aura that rises from a body.

| **Pick** | What you see |
| --- | --- |
| **Inside** | The shape is full of particles: smoke, fog |
| **Surface** | You see the outline of the shape: auras, shields |
| **Edge** | A circle becomes a ring: shock waves, magic circles |

**Tip:** use the **Normal** that comes with it as the speed, and the particles fly out of the shape.

More: [Emit from Shape](point-sets.md#emit-from-shape) · for shapes, see [Attribute](attribute.md)

### Direction and speed: Add Velocity {#velocity}

Lets particles fly off around one direction, with speeds that vary.

**Use it for:** fountains, sparks, muzzle flashes, flying debris.

| Setting | Small | Large |
| --- | --- | --- |
| **Cone Angle** | At 0 a single jet | It opens like an umbrella; at 180 they fly to every side |
| **Speed Min**, **Speed Max** | They stay close to where they start | They fly far |

**Tip:** with a large difference between Min and Max, some run ahead and some lag behind, and it looks natural.

More: [Standard modules](cpu-particles.md#standard-modules)

## While they live {#life}

### Change over life: Size over Life, Color over Life {#over-life}

Changes size and colour between birth and death.

**Use it for:** smoke that spreads and thins out, sparks that cool from white to red.

| Setting | Small | Large |
| --- | --- | --- |
| **Life Min**, **Life Max** | Gone in a moment, like sparks | They stay and get far |
| **End Scale** (Size over Life) | At 0 they shrink to nothing | Above 1 they swell on their way |
| **Color Keys** (Color over Life) | A key near 0 is a short flash at birth | A key near 1 colors only the end |
| **Fade Out** (Color over Life) | At 0 they vanish at once | They begin to fade early and slowly |

**Tip:** let smoke grow while it fades, and sparks shrink while they get darker.

For fire, go through several colors: click the strip of **Color Keys** to add a key, and give it white, yellow, orange and dark red on the way.

More: [Standard modules](cpu-particles.md#standard-modules)

### Forces: Gravity Force, Noise Force, Drag {#forces}

Push particles in flight, or slow them down.

**Use it for:** falling water, drifting embers, leaves in the air.

| Module | Weak | Strong |
| --- | --- | --- |
| **Gravity Force** | They rise high and float | They fall at once and look heavy |
| **Noise Force** | They fly nearly straight | They wander and wind |
| **Drag** | They keep their speed | The air stops them soon |

**Tip:** an explosion is a high speed with a strong Drag: it opens at once and then hangs in the air. For a wind that is different from place to place, use a [Field](field.md).

More: [Standard modules](cpu-particles.md#standard-modules)

### Collide (Plane, Sphere, Box) {#collide}

Lets particles bounce off a floor or a box.

**Use it for:** jumping sparks, debris, rain that hits the ground.

| Setting | Small | Large |
| --- | --- | --- |
| **Bounce** | At 0 they do not jump and run along the surface | Near 1 they jump back nearly as high as they fell |
| **Friction** | At 0 they slide as on ice | At 1 they do not move sideways any more |

**Tip:** with Bounce 0 and Friction 1 they stay where they land, like snow or mud. To hit the real floor of your level, use **Collide Scene Depth**. Sample: `CpuCollideSparks`

More: [Collide with planes, spheres and boxes](cpu-particles.md#collide-with-planes-spheres-and-boxes)

### Goal {#goals}

Gives each particle a place to go to. **Spring** pulls it there like a spring; **Arrive** lets it land at a set time.

**Use it for:** lights that gather into a word, a swarm that scatters and returns, one logo that turns into another.

| Setting (Spring) | Small | Large |
| --- | --- | --- |
| **Stiffness** | They are carried far away and return slowly | They are pulled back at once, and the shape hardly breaks |
| **Damping Ratio** | They overshoot again and again | They creep back without swinging |

![How a Spring swings, and how Arrive moves](images/diagrams/particle-goals-curves.png)

**Tip:** with a Damping Ratio of 1 they return without overshooting. For something that seems alive, start near 0.5. Samples: `CpuDriftHome`, `CpuLogoMorph`, `CpuDroneShowBreak`

More: [Goals](particle-goals.md)

### The next particles: Event Points {#events}

Emits new particles where others died or hit something.

**Use it for:** a rocket that opens, splashes of rain, sparks where a bullet hits.

| **Events** | What you see |
| --- | --- |
| **Deaths** | New particles come where a life ends |
| **Emit Event** | They come at a moment that you choose, such as a hit on the floor |

**Tip:** start with about 10 new particles for each event. When there are many sources, the number grows very fast. Sample: `CpuCollideRain`

More: [Event Points](point-sets.md#event-points)

## Together with the other domains {#together}

| Domain | Example |
| --- | --- |
| [Attribute](attribute.md) | Emit from the points of a word, and take their colours. |
| [Field](field.md) | Let a wind carry them, a blast throw them, a whirl lift them. |
| [Topology](topology.md) | Give each one a tail, or join them into a web. |
| [Constraint](constraint.md) | Turn joined particles into a rope or a cloth. |
| [Procedural](procedural.md) | Make the picture of smoke or fire with nodes, and put it on them. |
| [Renderer](draw.md) | Show the same particles as glowing dots and as light on the floor. |

## Next steps

- Open the sample `CpuFountain`, set **Emitter Rate** to 20 and to 2000, and compare.
- [Particles](cpu-particles.md), for each card and every setting.
- [Particles on the GPU](gpu-particles.md), for very many particles.
- [Goals](particle-goals.md), to turn one shape into another.
