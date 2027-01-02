# Births spread over the step, along the way of the emitter (#437, #624)

Status: decided 2026-12-24 (user): **on by default**, with a switch on the card. Built 2026-12-24, CPU and GPU particles.
Over time for an emitter that stands still: 2026-12-31 (#624), below.

## The problem

All particles born in one step started where the emitter was at the end of that step. At 30 frames a second a rate of 60
put two particles on one spot, and a fast blade or projectile left clumps with gaps between them.

## What moves

The **Emitter Matrix** of the particle system, whatever makes it: the owner, a socket, a curve, a Spawn input. The way of a
step goes from the matrix of the step before to the matrix of this step. A system whose Emitter Matrix is not connected,
or whose Spawn does not read it, has no way: there (local space) the drawing moves, not the birth place.

## What a particle gets

| | |
|---|---|
| When | Birth `j` of an Emitter Rate comes when its exact total passes `j`. The runtime keeps the total with its fraction, so births are even across steps too, not only inside one. `part` = where in the step that is, above 0 and up to 1. |
| Place, rotation, velocity | Spawn runs with the Emitter Matrix at `part` of the way, for each particle its own. So all that Spawn makes from the matrix is right by itself: the place, the direction of the velocity, an orientation. |
| Age | It has lived `(1 - part) x step` when the step ends. Its first Update runs with this time: age, movement and forces. |
| Emitter Delta | Its first Update reads what the emitter moved since the birth (`current x at(part)^-1`), so a particle that follows the emitter by the Delta Matrix is where the emitter is. |

**Between the two matrices**: the place goes on a straight line. The linear part `L = current x previous^-1` is cut into a
rotation and a stretch (polar decomposition); the rotation turns evenly about its axis, the stretch goes evenly. Any affine
matrix works, both ends are exact, and a shape that turns with a blade is spread over an arc. A turn of more than half a
circle in one step takes the shorter way. If a matrix cannot be inverted (scale 0) or is mirrored, its numbers go evenly.

## An emitter that stands still (#624)

A long frame gave all births of a standing emitter the same age: they appeared at once, and with one Lifetime they went at
once. Now they come at their own times there too. The place is the same; only the age differs, and the first Update runs with
the time since the birth, as above.

- **Only where two or more births of the rate fall in one step.** With fewer there is no clump, and an effect of up to one
  birth a step looks exactly as before. At 60 steps a second that is every rate up to 60; at 30, up to 30.
- Emitter Rate only. Bursts stay together, and every case of "When nothing is spread" holds, but for the second one.
- **No Emitter Matrix is needed**: a system without one stands still. So does one whose Spawn does not read it (CPU).
- **One switch for both**, `spreadBirths`, now called **Spread births**: for the author it is one question, whether births come one
  after the other or all at once. A second switch would have a combination that nobody wants (along the way, but all of one age).
  An effect that has it off stays as it is.
- Its first Update has no Emitter Delta: exactly none, not what is left after a division.
- Spawn runs once for all as before, because nothing in it depends on the time of the birth. Only the first Update of such births has a
  time for each particle. To measure: CPU particles of a standing emitter with a high rate (some hundred births a step).
- Of the 124 samples 30 change at 60 steps a second and 34 at 30 (counted 2026-12-31, the owner stands still for 4 s): an age by less than one step.
- An advance that a Delay cuts counts each part for itself on the CPU; the GPU has the whole frame as one step. So with a cut in the frame,
  the ages of its births can differ between the two by less than that frame.
- An exported effect has it from its next export on: which rates give birth is written into the package.

## Rates and bursts

- **Emitter Rate** is spread, also behind Add nodes and in modules (Spawn per Unit Distance), and the plain rate of a system.
- **A burst belongs to one moment** and stays together, at the end of the step as before. Everything the compiler does not
  know as a rate counts as a burst: totals from other nodes look as before.
- The rates' births of a step come first, then the bursts. So ids, and ribbons made of them, stay in the order of time.
- Several Emitter Rates in one Emission share one clock, the sum of their totals.
- **A ribbon made of births** has its points evenly on the way, and ends at the youngest one, up to 1 / rate seconds behind the
  emitter. The sample SwordTrail must reach its blade: it has one birth a frame and the switch off.
  Its trail is also rounder so: spread births lie on straight lines, and Interpolate goes through their corners (tried in #494).
  Its width stays square to its way. Laid on the blade with Width Direction (tried in #494), the upright cut is smooth, but the wide low cut
  becomes a thread where the blade points along the view. A share of the side the camera sees needs the other sign in each of the two cuts.

## When nothing is spread

- the first step of a scope, and the first after its system was stopped (quality tier, budget). With a fixed step rate the effect
  starts with a step of no time; that is its first one, so the first step that takes time spreads, on the CPU and on the GPU.
  After a stop there is no Emitter Delta either: no particle is left that it would have to move, and births that inherit the velocity
  would fly away with all that the emitter went meanwhile;
- a step in which the owner jumped: the game reported a discontinuity, a new parent, or the teleport distance
  (`FrameInputs`, handed on by `SpawnableHost::setBoneOwner`). It counts for every system of the effect. A jump in a frame
  without a fixed step counts for the next step;
- the emitter did not move and at most one birth of the rate falls in the step: one comparison of 16 numbers for each system and
  step, and then the same code as before;
- the switch **Spread births** (`spreadBirths`) is off;
- the GPU itself decides how many are born (children of GPU events): the host does not know which birth is which. They come from
  a parent particle and not from the emitter, so their place does not change.

A matrix that a graph moves at once (a curve that starts over) is a way like any other: the runtime cannot know that it is
a jump. Switch it off there.

## An advance of several parts

An advance is cut where a Delay or a life ends, and an advance of several fixed steps runs them one after the other. Every part
read the same owner, so the first part had the whole way and the others none. Now each part reads the owner at its own time of the
way since the last part (`OwnerWay` in `LbSpawnableHostInternal.h`), unless it jumped. Without a fixed step the last part ends with the frame and
reads the owner itself.

A fixed step ends up to one step before the frame: the rest of the time waits for the next one. So it reads the owner **at its own time, on the
straight line between the owners of two frames** (#632, 2027-01-02), and the owner itself only when it ends with the frame. Until then the last step
read the owner of the frame, and a step had the way of another time than its own: at 90 frames and 60 steps a second now that of 1/90 s, now that of
2/90 s, so the inherited speed went from 0.67 to 1.33 times the real one, and the births lay now thin, now dense. Now place, births and speed come from
one line, and its slope is the real speed. The newest birth lies behind the emitter by the time that waits, as everything that the steps simulate does.

While an effect stands still (frozen, a time scale of 0, held by its budget, paused, or given a frame of 0 seconds; #638) its owner may go elsewhere: the first step after it
spreads nothing. Its Spawn has no Emitter Delta either (2027-01-01): the delta covers the whole rest but the step has the time of one frame, so
births that inherit the velocity flew away with all of it. The particles that lived through the rest still get the whole delta in
their Update, because they follow the emitter by it. (GPU particles: in an engine that draws from the frames of foundation 2.)
The price of taking a frame of 0 seconds as a rest: a game that gives a moving emitter such a frame now and then gets the births of the
next frame at one place, without the speed of the emitter.

In the step of a jump that the game reports Spawn has no Emitter Delta either (#632): the emitter did not fly there. A graph that wants the jump
reads it from Owner Discontinuity. The next step begins at the new place, of which the frame gave the time, so its way is shorter than a step; its
Spawn gets the way of a whole step at that speed.

A fixed step drops time when a frame is longer than its most steps (#632): one second with 4 steps of 1/60 s drops 14/15 of it. The steps share
the whole way all the same, so the births lie along all of it and a trail has no gap, and the particles that follow the emitter go all of it. But
the way was not gone in the time of these steps alone, and births that inherit the velocity flew 15 times too fast. So the Emitter Delta of their
Spawn is only the last part of the way of their step, as long as the emitter goes in the time of one step (`birth_spread::lastPart`, also for the
turn). A rest is the same rule with no part at all.
One number tells it, `wayShare`, the time of the step by the time of its way: 1, less when time is dropped, more in the step after a jump, 0 in that of
a jump and after a rest. CPU particles get it from the host; for GPU particles the host
writes the rows of Spawn beside those of Update (`kLbGpuSpawnDeltaRow`).

A birth that is not spread is born where the emitter is at the end of the step. So the Emitter Delta of its first Update is
none, on the CPU and on the GPU, also for births of GPU events (#502). Its Spawn still reads the whole step's (Inherit Velocity). The
exceptions are the first step after a stop, after a rest and in a jump, above.

When the capacity is full, the first births of the step are kept and the ones at the end of the way are dropped (the rule of every
spawn), so a full trail ends behind the emitter.

## One implementation

- `Core/Source/Particles/LbBirthSpread.h/.cpp`: the way, the matrix at a part of it, the births' parts.
- **CPU**: `System::spreadStep`, `fillBirths`. The batched Spawn fills the columns of the matrix rows for each particle
  instead of one value for all; what is computed from them runs for each particle in those steps only.
- **GPU** (the Emitter Position stays as it is: Spawn writes in the emitter's space and the matrix comes after it): the host works out the way after every step (`LbSpawnableHostBirthSpread.cpp`) for the systems listed in the render
  configuration (`gpuBirthSpread`: rows of the matrix, if there is one, and Emitter Rates). The engines only copy its 8 rows into
  `FieldMappings` (rows 27-34), next to the Emitter Delta: `SpawnableHost::gpuBirthSpread`, C
  `libera_spawnable_host_gpu_birth_spread`. The kernel turns them into the matrix of each birth (`LiberaGpuBirth...`). Row 0 =
  (births to spread, fraction at the start, 1 / amount, angle), 1-3 the start, 4-6 the end turned back, 7 the axis
  and, in its last number, 1 for an emitter that stands still: then only row 0 counts.
  A particle's first Update on the GPU has the time it lived: none when nothing is spread, as on the CPU (#562; it was a whole step before).
- **Package**: the value 4 in the CPU system's emission byte, then the ids of the Emitter Rates.

## Not chosen

- *Moving finished particles* by the matrix at `part` x current^-1: wrong for a Spawn that uses the matrix only partly.
- *Several smaller steps when the emitter is fast*: costs all particles, and changes what the forces do.
- *A curved way through more than two places*: needs places of the socket inside the frame. An engine can add it later.
- *Spreading a single birth in a step of a standing emitter*: would change every effect, by less than one step of age.
- *A setting of its own for the standing emitter*: see above.
