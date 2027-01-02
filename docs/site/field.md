---
title: Field
---

[Home](index.md) · [World Fields](fields.md) · [Local Field](local-field.md) · [Fluid](fluid.md)

# Field

> **For:** effect artists. What each kind of Field does, when to use it, and what you see when you change its settings.

A **Field** is something that fills a space, like wind in a street, the current of a river or the heat around a fire. You do not see the wind itself; you see the leaves that it moves. In the same way a Field pushes, turns or lights up what comes into it: particles, smoke, ropes.

![Three moments of one effect: white smoke turns around a dark hole, the hole opens, and a ring pushes the smoke outward](images/field-smoke-swirl.png)

This smoke has no motion of its own. Four simple Fields move it: one pulls it in, one turns it, one frays it, and one blows it away at the end ([how it is made](fields.md#smoke-swirl)).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Which one do I need? {#which}

| I want… | Use |
| --- | --- |
| a gust, a whirl, a pull or a shock wave at one place | [Primitive Field](#primitive) |
| dust that drifts and swirls everywhere | [Procedural Field](#procedural), Noise |
| turbulence only inside a ball, or several forces at once | [Composite Field](#composite) |
| particles that avoid a wall, or cling to a shape | [SDF Field](#sdf) |
| sparks drawn to a ribbon, or a wind along a path | [Derived Field](#derived) |
| dust carried along by a fast ribbon | [Line Velocity Field](#line-velocity) |
| a swarm that drags dust with it, or a crowd that keeps apart | [Particle Field](#particle) |
| a puff of air that rolls up and dies away | [Simulation Field](#simulation) |
| a flow painted in a picture, such as a river | [Flow Map Field](#flow-map) |
| particles that hit the floor and walls of the level | [Scene Depth](#scene-depth) |
| sparks that glow near another effect | [Collect Libera Particles](#collect-particles) |
| an explosion that shakes the smoke of other effects | [Collect Libera Fields](#collect-fields) |
| leaves blown by a passing car, or a hand that pushes sparks | [Collect External Shapes](#external-shapes) |
| smoke that curls, ink, fire or water on a flat plane | [Fluid 2D](#fluid-2d) |
| smoke or fire with volume, to look at from all sides | [Fluid 3D](#fluid-3d) |

## Make one and use it {#use}

1. **Open a Field graph.** On the first screen of your file, open the **World Field** card, or the **Field** tile of the **Local Graph** card. [Which of the two?](#where)
2. **Add a Field.** Right-click empty space, choose **Add Node**, and give the new card a **Field name**, for example `Wind`.
3. **Let particles read it.** In the particles' **Update**, add a **World Field** node and choose `Wind`. The node reads Local Fields too.
4. **Say what the Field does to them.** Add **Force** × **Step Delta** to the particle's velocity, and the wind blows it. (Step Delta is the time of one step. With it the motion is the same at every frame rate.)

**Tip:** put **Drag** after the push. Without it the particles get faster and faster and leave the picture.

## Numbers that change while it plays {#numbers}

A Field does not have to keep the numbers that you write into its boxes. A whirl can grow, a wind can get stronger with the speed of the character, and a blast can wait for a time that the game gives.

- **With a formula:** write it into the box, for example `time * 2` as the **Radius**.
- **With a wire:** right-click empty space and add the node that gives the number, for example **Effect Age**, **Multiply** or **Input Property**. Then drag from its bottom dot to the card of the Field. When several numbers fit, a list asks which one you mean. The card shows a pin with the name of each number that has a wire or a formula.
- **With a value of the graph around:** give the value a name there with a **Named Reroute Declaration**. In the Field graph, take the name from **Add Node ▸ Value from the graph around**.

What you can expect:

- A Field uses the numbers of the step before. A value that the game changes reaches the Field one step later than it reaches a node.
- **Delay** counts until the Field begins. Changing it after that does not stop the Field.
- A **Burst** pushes once, also when its numbers change later.
- **Growth** adds to the size that the Field already has, so the size never jumps.
- A number that is not allowed, such as a Delay below 0, does not stop the effect. The nearest allowed number is used, and the **Problems** list says so.

Some numbers stay fixed, such as the size of a grid: they decide how much memory the Field takes. The help text of such a box says why it has no pin.

The sample **FieldNoiseSphere** has the **Input Property** **Churn** wired to the **Strength** of its noise: change it during play, and the dust calms down or gets wild.

### One time for the Field, the particles and the model {#one-time}

A blast pushes, its sparks begin and its ring opens at the same moment. Write that moment once:

1. In the Effect Graph, add a **Scalar** with the seconds, and wire it into a **Named Reroute Declaration** with the name `When`.
2. **Field:** add `When` from **Add Node ▸ Value from the graph around** and drag it on the card of the Field. Choose **Delay**.
3. **Burst:** wire **On Start** into a **Delay** with `When` as its **Seconds**, and the Delay into the Signal pin of the Particle card. That pin comes from a **Group Input (Signal)** in the Emission graph, wired into a **Burst**: see [Continuous, one-shot or on a Signal](cpu-particles.md#continuous-or-burst).
4. **Update:** add a **Particle Input Scalar**, and wire `When` into its pin on the Particle card. Compare it with the **Effect Time** of an **Emitter Input**.
5. **Model or material:** wire `When` into the formula that moves it, for example **Instance Age** − `When`.

Now one number moves all of them. An **Input Property** in place of the Scalar gives the moment to the game.

## World or Local? {#where}

Most kinds of Field are in both graphs. The question is who may feel them.

| | World Field | Local Field |
| --- | --- | --- |
| Who feels it | This effect, and other effects that look for its **tag** (a label that you choose) | Only this effect |
| Take it for | Wind for the whole level, a blast that moves other smoke, anything that comes from the game | A whirl inside one spell, a flow map, a fluid |
| Only here | **Scene Depth**, **Simulation Field**, and collecting from other effects and the game | **Fluid 2D**, **Fluid 3D**, **Flow Map Field** |

**Tip:** start with a Local Field when only one effect needs it. It cannot disturb anything else.

More: [World Fields](fields.md) · [Local Field](local-field.md)

## Forces that you place {#forces}

### Primitive Field {#primitive}

A sphere, a box or a capsule that pushes what is near. **Push** chooses how: **Pull in** draws to the middle, **Wind** blows in one direction, **Swirl** turns around an axis.

**Use it for:** gusts, whirls, black holes, explosions.

| Setting | Small | Large |
| --- | --- | --- |
| **Radius** | Only particles close to it move | It is felt from far away |
| **Strength** | A light breeze | A hard push. Below 0 it goes the other way: **Pull in** becomes an explosion |
| **Shell** | A thin, sharp wave (0: no wave, everything inside the radius is pushed) | A broad, soft wave |
| **Growth** | The Field spreads slowly (0: it keeps its size) | It spreads quickly, like a blast |

**Tip:** for a shock wave, take **Pull in** with a negative Strength, set **Time** to **Fade**, and give it Growth and a thin Shell. The sample `FieldExplosion` does this. In the World Field graph, **Linger** also leaves the wind in the air for some seconds.

More: [Publish a Field](fields.md#publish-a-field)

### Procedural Field {#procedural}

A force that follows a pattern. **Noise** swirls everywhere, like air that is never quite still. **Gradient** grows from one point to another. **Radial** pushes outward from a middle.

**Use it for:** drifting dust, embers, fog, magic that never flies straight.

| Setting (Noise) | Small | Large |
| --- | --- | --- |
| **Strength** | A slight drift | Particles are torn about |
| **Frequency** | Wide, calm bends | Many small, nervous curls |
| **Octaves** | Smooth paths | Fine shivers on top of the large bends |
| **Flow speed** | The pattern hardly changes, so particles follow the same paths | The pattern changes all the time |

**Tip:** set Frequency first and Strength second. When the swirls have the wrong size, more force does not help.

More: [Field kinds](fields.md#field-kinds-combine-formulas-lines-moving-air-and-particles)

### Composite Field {#composite}

Joins Fields into one: wire one into **A** and one into **B**. Drop a third and a fourth on the same card.

**Use it for:** several forces at once, or a force that works only in one area.

| Operation | What you see |
| --- | --- |
| **Add** | Both forces work together: a pull and a whirl become a spiral |
| **Multiply (mask)** | A works only where B is: turbulence inside a ball, calm air outside |
| **Blend** | A mixture. With **Blend** at 0 you see only A, at 1 only B |
| **Max**, **Min** | At each place only the stronger one, or only the weaker one |

[![Four Fields at the top are added one after the other; the smoke reads only the last card](images/editor/field-smoke-swirl-en.png)](images/editor/field-smoke-swirl-en.png)

**Tip:** let the particles read only the last card. Then you can add, remove or retime a force without opening the particles.

More: [How the swirling smoke is made](fields.md#smoke-swirl)

## Fields from shapes, lines, particles and pictures {#from-things}

### SDF Field {#sdf}

A Field around a surface. It knows at every place how far away the surface is and which way leads out of it. Build the surface from **SDF Shape** cards (sphere, box, capsule, torus, plane, or a Point Set of your own, such as a Procedural Model), or make it from a model file with **Bake**.

**Use it for:** particles that avoid a wall, cling to a statue or stream over a shield.

**Force mode** chooses what happens: **Repel** pushes away from the surface, **Attract** pulls onto it, **Flow** leads along it.

| Setting | Small | Large |
| --- | --- | --- |
| **Radius** | Particles notice the surface at the last moment | They react early, in a wide bend |
| **Strength** | They are only nudged, and fast ones still get through | They turn away hard, or stick firmly |
| **Hover** (Attract) | They lie on the surface | They float above it, like a glowing shell |
| **Smooth** (on SDF Shape, with a Smooth operation) | Shapes meet in a sharp crease | Shapes melt into each other |

**Tip:** for a plain floor or box that particles bounce off, you need no Field. [The Collide nodes](cpu-particles.md#collide-with-planes-spheres-and-boxes) are simpler.

More: [SDF Field](fields.md#surfaces-sdf-field)

### Derived Field {#derived}

A Field around lines that your effect already has: a ribbon, the lines of a Topology or a curve. It pulls toward the nearest line and tells particles how near they are.

**Use it for:** dust that lights up near a ribbon, sparks that gather on a web, a wind tunnel along a path.

| Setting | Small | Large |
| --- | --- | --- |
| **Radius** | Only particles beside the line react | A thick tube around the line reacts |
| **Strength** | They come slowly (0: no pull) | They rush to the line |
| **Flow** (curves only) | A gentle stream along the curve | They race along the curve |
| **Swirl** (curves only) | They hardly turn around the curve | They spiral around it |

![Glowing ribbons fly through blue dust, and the dust near them glows gold](images/ribbon-dust.png)

**Tip:** you do not have to use the pull. In this picture (sample `GpuRibbonDust`) the nearness of a ribbon makes the dust glow.

More: [A Field along a curve](point-sets.md#a-field-along-a-curve)

### Line Velocity Field {#line-velocity}

Tells particles how fast the lines of a Topology move beside them. A Derived Field says where a line is; this one says how it moves.

**Use it for:** dust in the wake of a ribbon, leaves behind a sword stroke.

| Setting | Small | Large |
| --- | --- | --- |
| **Radius** | Only what the line touches is taken along | A broad wake |
| **Strength** | Particles follow a little | They fly off with the line |

**Tip:** alone it ends abruptly at the Radius. Multiply it by a Derived Field of the same lines in a Composite Field, and it fades out softly.

More: [Dust carried along by a ribbon](fields.md#carried-by-a-ribbon)

### Particle Field {#particle}

Turns a group of particles into a Field, so that other particles feel them. **Gather** chooses what is felt: **Velocity**, their motion; **Density**, how crowded they are; or a value of your own.

**Use it for:** a swarm that drags dust along, sparks of a blast that sweep the ground, a crowd that keeps apart.

| Setting | Small | Large |
| --- | --- | --- |
| **Cell size** | Particles move only what is right beside them; heavier | One broad, common motion |
| **Half size** | A small box; nothing happens outside it | It covers a large area |
| **Strength** | Others are hardly touched | They are swept along, or pushed far apart |

**Tip:** make the box only as large as the group flies. Sample: `FieldParticleVortex`.

More: [Field kinds](fields.md#field-kinds-combine-formulas-lines-moving-air-and-particles)

### Simulation Field {#simulation}

A box of air that keeps moving by itself after a push. Wire another Field into **Source**; that one does the pushing. With **Solver** set to **Fluid** the air rolls up into whirls and smoke rings.

**Use it for:** a puff of air, the wake of something that passes, smoke rings.

| Setting | Small | Large |
| --- | --- | --- |
| **Decay** | The air is calm again at once (but at exactly 0 it never calms down) | The air keeps moving for a long time |
| **Diffusion** | Narrow, clear jets | The motion spreads and gets soft |
| **Cell size** | Small, fine whirls; heavier | Coarse, lazy motion |

**Tip:** push only for a moment, with a Primitive Field whose **Time** is **Burst**. The beautiful part comes after the push. Sample: `FieldVortexPuff`.

More: [Field kinds](fields.md#field-kinds-combine-formulas-lines-moving-air-and-particles)

### Flow Map Field {#flow-map}

A flow painted in a picture: the colour at each place says where the flow goes and how fast. It never changes, so it is light.

**Use it for:** a river around rocks, lava, sand on the ground.

| Setting | Small | Large |
| --- | --- | --- |
| **Scale** | A lazy river | A torrent |
| Distance from **World minimum** to **World maximum** | The whole picture lies on a small spot | It covers a large area, and its bends get wide |

**Tip:** you do not have to paint it. **Bake Texture** makes the picture from a Field that you have built.

More: [Flow Map Field](local-field.md#flow-map-field)

## Fields from the level and other effects {#from-world}

These cards are in the World Field graph. The ones named **Collect** find things by **tag**: give the same tag to the thing and to the card.

**Tip for the Collect cards:** if you test an effect alone and nothing happens, turn off **Exclude this effect**. While it is on, the card does not see your own effect.

### Scene Depth {#scene-depth}

Lets GPU particles bounce off what the camera sees, with no shapes to build. Use it with the **Collide** node in the particles' Update.

**Use it for:** debris, rain and sparks that land on the real floor.

| Setting | Small | Large |
| --- | --- | --- |
| **Thickness** | A surface that moves towards the particles can pass them | Hits are surer, but particles that pass close behind a thin object are caught too |

**Tip:** only what is on the screen can be hit. For CPU particles take the **Collide Scene Depth** node; it needs no Field.

More: [Collide with the scene](fields.md#collide-with-the-scene-scene-depth)

### Collect Libera Particles {#collect-particles}

Makes a Field of the particles that carry a tag, also of particles in other effects. Turn on **Write to World Field** on the particles that should be found.

**Use it for:** crystals that light up when energy flies past, sparks that glow near a stream.

| Setting | Small | Large |
| --- | --- | --- |
| **Radius** | A particle is felt only when it nearly touches | It is felt from far away |
| **Forget after** (with **Remember what comes in**) | A visitor is forgotten as soon as it leaves | It still counts for a while |

**Tip:** set **Shape** to **Ribbon** and the particles count as one line, so there are no gaps between them.

More: [Collect and publish](fields.md#collect-and-publish)

### Collect Libera Fields {#collect-fields}

Gathers the Primitive Fields that carry a tag, also from other effects. One blast can then move the smoke, leaves and sparks of every effect that listens.

**Use it for:** one wind for the whole level, explosions that others feel.

| Combine | What you see |
| --- | --- |
| **Add** | Two winds together are stronger |
| **Strongest** | Only the strongest one counts, so many blasts at once do not add up |
| **Weakest** | Only the weakest one counts |

**Tip:** agree on a few tags in your team, for example `Libera.Wind`, before you make the first effect.

More: [Collect and publish](fields.md#collect-and-publish)

### Collect External Shapes {#external-shapes}

Lets characters, hands and vehicles of the game push your effect. The game puts a **Libera Field Source** with a tag on them; you collect that tag. **Push** chooses the way: **Out** pushes away from the shape, **Around** lets particles circle it.

**Use it for:** leaves blown by a passing car, plasma that gives way to a hand, a swarm that circles the player.

| Setting | Small | Large |
| --- | --- | --- |
| **Reach outside the surface** | Only a near touch counts | Particles react before it arrives |
| **Push strength** | They give way gently | They fly off. Below 0 they are drawn in |

**Tip:** read **Velocity** as well as Force. Then the leaves do not only make way, they fly along with the car.

More: [Fields from the game](fields.md#fields-from-the-game)

## Fluids {#fluids}

A fluid is a Field that lives. Smoke curls, fire licks and water sloshes by itself. You see the fluid, and its flow can carry particles too. Both cards are in the Local Field graph.

Choose what it should be with **Simulation model / preset**, then change a few settings. To see it move, play the effect in a connected engine.

### Fluid 2D {#fluid-2d}

A flat fluid, like a moving picture on a sheet of glass: smoke and ink (named **Fluid2D** in the list), water from the side, water from above, or fire.

**Use it for:** smoke and flames seen from one side, ink, a puddle, or a moving picture on a ribbon or sprite.

| Setting (smoke) | Small | Large |
| --- | --- | --- |
| **Grid width**, **Grid height** | Soft and blurred; light | Fine edges and curls; heavy |
| **Density dissipation** | The smoke stays long, spreads and gets high | It is gone at once; only a small puff is left near the source |
| **Density buoyancy** | It stays low and drifts sideways | It rises fast and high |
| **Vorticity confinement** | Smooth edges, a calm stream | Frayed edges and small curls |

**Tip:** find the motion with a small grid and make it finer at the end. The motion changes a little with the grid, so look at it once more.

More: [Fluid 2D](fluid.md#fluid-2d)

### Fluid 3D {#fluid-3d}

A box full of smoke, fire or water. You can look at it from all sides, and the light of the scene can fall on smoke and fire.

**Use it for:** thick smoke, a fire, an explosion near the camera.

| Setting (smoke) | Small | Large |
| --- | --- | --- |
| **Cells X**, **Y**, **Z** | Soft, simple shapes; light | More detail, but much heavier: twice as many on each side is eight times as many cells |
| **Density dissipation** | Smoke that hangs for a long time | A puff that is soon gone |
| **Vorticity confinement** | Smooth columns | Torn, rolling billows |
| **Shadow strength** (when **Light on the smoke** is on) | Evenly bright all over; you hardly see its depth | The side away from the light gets dark, and you see its depth |

**Tip:** for an explosion, set **Source stops after** to a short time. No more fuel comes in, and the smoke thins out by itself.

More: [Fluid 3D](fluid.md#fluid-3d) · [Light and shadow](fluid.md#light)

### Fluids and other things {#fluid-meets}

- **Wind bends the smoke.** Your other Fields can push a fluid. Sample: `FluidSmoke`. [How to](fluid.md#push-the-fluid-with-world-fields-wind)
- **Smoke carries sparks.** GPU particles of the same effect can ride on the flow. Sample: `GpuFluidVelocity`. [How to](fluid.md#drive-another-gpu-particle-system)
- **Smoke carries other effects, and CPU particles.** Turn on **Write to World Field** on the fluid and find it with **Collect Libera Fluids** in the World Field graph. Its **Strength** says how hard the flow pushes them. Sample: `FieldFluidCarry`. [How to](fields.md#fluids-as-fields)

## What particles can read {#read}

The **World Field** node has many outputs. These are the ones you need most:

| Output | What it tells | What to do with it |
| --- | --- | --- |
| **Force** | Which way the Field pushes, and how hard | Add it × Step Delta to the velocity: the particle is blown away |
| **Velocity** | How fast the air, the line or the car itself moves | Bring the particle's velocity closer to it: the particle rides along |
| **Influence** | How strongly the Field is felt here, from 0 to 1 | Multiply colour or size by it: the particle glows when it comes near |
| **Distance**, **Inside** | How far away it is, and whether the particle is in it | Let the particle change colour or die when it enters |
| **Direction** | Which way the Field points here, such as the way out of a surface | Turn the particle that way |

A Field does nothing until something reads it. And one Field can do different things: it pushes the dust, and only lights up the crystals.

**Tip:** if nothing happens, connect **Influence** to the colour first. Then you see where the Field is.

More: [Read a field in particles](fields.md#read-a-field-in-particles)

## Together with the other domains {#together}

| Domain | Example |
| --- | --- |
| [Particle](particle.md) | A Noise makes embers dance. The other way round, a swarm becomes a Particle Field and drags dust with it. |
| [Attribute](attribute.md) | A curve becomes a wind tunnel: Derived Field with **From** set to **Curve**. |
| [Topology](topology.md) | The lines of a web attract dust: Derived Field with **From** set to **Topology**. |
| [Constraint](constraint.md) | A wind sways ropes and chains: choose it as the **Field** of [Constrain Points](constraints.md#point-sets-constrain-points). |
| [Procedural](procedural.md) | A material made of nodes gives the smoke its look, and four Fields give it its motion: sample `FieldSmokeSwirl`. |
| [Renderer](draw.md) | A ribbon wears the moving picture of a [Fluid 2D](fluid.md#draw-the-fluid-with-another-renderer). |

## Next steps

- Open the sample `FieldSmokeSwirl`, change the **Delay** of Push to 1, and play it. Then read [how it is made](fields.md#smoke-swirl).
- [World Fields](fields.md), for tags, every setting and all samples.
- [Local Field](local-field.md), for Fields inside one effect and its groups.
- [Fluid](fluid.md), for smoke, fire and water step by step.
