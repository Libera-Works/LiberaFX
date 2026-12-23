# Spray and foam on fluid water (#399)

Status: step 1 of section 7 (spray by hand: Core, editor, Godot) works (2026-12-24). Unity and Unreal, *Add spray* and foam are not built. Section 8 was decided by recommendation and in part shown to the user on 2026-12-23, no objection. It follows the lit smoke (#349).

The water of a Fluid 3D lives in a grid, so nothing smaller than a cell leaves the surface. Spray and foam are ordinary GPU
particles that are born where the surface moves strongly. The water itself does not change.

## 1. What the user does

1. Right-click the water's card and choose **Add spray** (or **Add foam**).
2. That makes two things, wired: an **Event Points** card that reads the water, and a **GPU Particle** that is born on its points.
3. Change **Amount** and **From speed** on the card, and the look on the particle's sprite as always.

By hand it is the same two things. No new node is needed.

## 2. What the nodes of today can do

A GPU particle can read the water at its own place, so it can be born at a random place in the box and die at once if there is no
moving surface (`fluid.md`, "To spawn particles only where there is smoke"). For smoke that fills a box this is good. For a
surface it is not:

- A level surface in a 64³ box is 4,096 of 262,144 cells: 1.6 %. Only a part of it moves strongly.
- 100 drops in a frame would need more than 6,000 tries in a frame, and every try takes a place in the particle buffer.
- Searching up and down a column finds the surface more often, but each try reads the grid many times, it misses waves that
  turn over, and the graph is one that nobody wants to read.

So one thing is missing: a list of the places. What comes after it exists.

## 3. The idea: the water makes Event Points

**Event Points** (`event-points.md`) are the points where something happened in the last frame. GPU systems already make them on the
GPU, and GPU particles already make K children for each, without the CPU (`gpu-event-spawn.md`). The water becomes one more source:

- *Events* offers **Spray of water** (later also **Foam**). With it the *Particle system* list shows the scope's Fluid 3D cards
  with water, as *Broken links* shows Point Sets with a Constraint, and **Amount** and **From speed** can be set.
- Only GPU particles read it. A CPU reader, a World Field tag and a topology are refused with a sentence that says so.
- Everything behind it stays: Point Set Count x K in Emission, Point Set Sample in Spawn, Field and Topology readers.

Why the card has the settings and not the fluid: two cards can read one water, one for spray and one for foam; and a water that
nobody reads has nothing to switch off.

### A point

| Value | Content |
|---|---|
| Position | On the surface, at a random place within the cell |
| Normal | Up, and a little away from the water |
| UV1 | (difference of the speeds in m/s, how far above the threshold, 0 to 1: 1 is reached at twice *From speed*) |
| Color | The water's colour |

The start velocity is Normal x UV1.x. Nothing new for a reader: it is the same record a particle leaves.

## 4. On the GPU

One new kernel in a shader module of its own (`Fluid3DSurfaceEvents`), so that the programs of the fluid stay as they are:

1. After the fluid's last step of the frame, one thread takes a block of 4 x 4 x 4 cells and reads `Published` (velocity and water
   fraction).
2. A cell is **surface** when its fraction is 0.5 or more and one of its six neighbours is below 0.5. The normal is the falling
   direction of the fraction.
3. Its strength:
   - **Spray**: how much the velocity differs from the water beside the cell, along the six directions of the grid, within 1/16 of the
     box's shortest side and through water only. What is above *From speed* counts, squared, times up to 2 where the cell has air on
     more than one side (a crest, a thin sheet).
     The first version took the speed out of the water instead. It threw drops from the source and from the free tip of a falling jet,
     which move fast but as one, and almost none from the impact. The loss of speed on the way (the second try) found the impact, but
     nothing at the ring where a steady jet goes on through the surface: there the water differs across the way, not along it. The
     reach is a length: with a fixed number of cells a finer grid found almost nothing.
     The direction is up, against the box's gravity, plus a quarter of the surface's direction.
   - **Foam**: how much the water turns and how much the velocity differs from cell to cell just below the surface: there air is
     pulled in.
4. The block writes at most **one** point: with the chance Amount x the sum of (strength x surface) of its cells x the time of the
   frame's steps. Which of its cells it is, is drawn by strength: taking the strongest one would pile the points up in one place. So
   the number does not depend on the frame rate as long as the chance is below 1. The random numbers come from the block, the
   frame of the fluid, the Point Set and the instance's seed (`shared-random.md`): the same run gives the same points.
5. The blocks are written as particle records, and the publisher of today (`GpuPointSetParticles`: Count, Scan, Write) makes the
   Point Set from the live ones, as from the particles of a system. Its order is fixed, without atomics. It needed no change.

**An engine that makes no spray says so.** The table row of the Point Set (kind 9, flag 4) carries the Fluid 3D's name. Core puts "The
water of '...' throws no spray here" into the messages about empty Point Sets (`SpawnableHost::nextPointSetMessage`), which every
engine logs once for each effect asset. Godot calls `SpawnableHost::makesFluidSpray` and gets no such message.

The fluid steps before the particles of the same frame, so drops are born in the frame in which the water throws them, one
frame earlier than the children of other Event Points. A frame without a step of the fluid clears the records.

### Limits

- Points in a frame: one for each block: 4,096 at 64³, 32,768 at 128³. This stays below the cap of a GPU Point Set (65,536) for every
  grid that fits into the memory limit (1,864,135 cells, about 29,000 blocks).
- More drops: K particles for each point, or a larger Amount until every block fires in every frame.
- Particles: the particle's own capacity. What does not fit is counted by the event spawn already (`gpu-event-spawn.md`, word 5) but
  only tests read it. The rule "never drop in silence" needs it in the statistics: part of step 2.

### Cost (from the number of reads, not measured)

| 64³ water | Reads of the grid | Memory |
|---|---|---|
| One frame of the fluid (pressure alone, 30 rounds) | about 60 million | 36 MiB |
| Spray or foam, one card | 0.3 million, and up to 31 more for each surface cell (up to 55 on a grid of 128³) | 0.6 MiB for the records and the points, 0.3 MiB more for each reader |

That is below 1 % of the fluid's reads. Without a card that reads the water nothing is created and nothing runs, and the
package is the same as today.

## 5. After birth

Both are texts for the GPU kernels, as the standard modules are (`gpu-standard-modules.md`): no new operation.

- **Spray** starts with the water's velocity and a small spread, falls, and dies when it is back in the water: it reads the
  fluid's *Volume density* (for water this is the fraction) and ends above 0.5. It is not tested in its first two steps, because
  it starts on the surface.
- **Foam** takes the water's velocity, and a small correction holds it on the surface: up while the fraction is above 0.5, down while it
  is below, by at most one cell in a step. It fades with its age. The points near the surface are half in the water; flat
  sprites that look at the camera hide that.

**Drops in the hollow of a jet.** The volume of the water writes no depth, so particles behind its surface are drawn over it. In the steady
state most points are born in the hollow that the jet keeps open, below the pool's surface. If those drops are not made at all, a
steady jet throws nothing. So the drops used to judge the look (`ParticleSamples.FluidSprayLook`) are drawn only above the height of the
pool, and end when they fall below it. That needs the height of the pool in the effect. *End in water* (step 2) needs a way without it.

A particle outside the box reads density 0: spray that flies out keeps falling and lives until its Life ends. Foam that leaves
the box dies.

One limit of today stays: a GPU particle reads the fields of one Fluid 3D.

## 6. Not in this issue

- **Fluid 2D.** Its side-view water has a surface too and can become a source in the same way later.
- **CPU particles.** They would need the points read back, 2 to 3 frames late.
- **Drops that give water back** to the grid. The amount of water in the grid does not change.
- **Mist** is spray with a large, soft sprite.

## 7. Steps

1. **Spray in Core and Godot.** The kernel, a CPU reference beside it, the source in the package (`pointSetPublishes` of a fluid), the card.
   Check: still water gives no point; a falling column gives points only on its surface; the same run gives the same points.
2. **Unity and Unreal**, the dropped children in the statistics, *Add spray*, the module *End in water*, the sample.
3. **Foam**: the second strength, the module *Stay on water*, *Add foam*, the sample with both.
4. The times on the GPU, the limits page, docs EN and JA.

What the design only supposed, and what step 1 does:

- The first frame: the water stands still, so there is no burst (tested on the simulation's own water).
- Several steps in a frame: only the last one is looked at, with the time of all of them.
- The points are in effect space, with the water's Draw Matrix in them, like the particles of a system. A Draw Matrix of the
  drops moves them away from the water, as it does for every reader of Event Points.
- A fluid inside a Spawnable Group gives no spray yet: the Point Sets belong to the effect, and the water has to stand in the same scope.
  The compiler refuses it.

## 8. Questions and decisions

Decided on 2026-12-23 by the recommendation, by the coordinator. The last column says which of them were **shown to the user on
2026-12-23, no objection**. The others the user has not seen; they stay decided by recommendation. All can still change. The numbers go on from `fluid-images.md`.

| # | Question | Decision for now (= the recommendation) | State |
|---|---|---|---|
| 4 | Is a right click on the water, **Add spray**, that makes the card and the particle in one go, the right way in? | Yes. The two cards stay visible and can be changed | Shown to the user on 2026-12-23, no objection |
| 5 | Spray first and foam as the next step, or both at once? | Spray first. Foam uses the same path, but how it looks has to be tried | Shown to the user on 2026-12-23, no objection |
| 6 | GPU particles only, and Fluid 3D only, at first? | Yes. There are many drops, and the CPU would see them late | By recommendation |
