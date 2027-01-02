# The source of a fluid: one meaning in 2D and 3D (#565)

**Status:** built 2027-01-02 (#565): the switch, the speed and the push, in 2D and 3D. Not built: section 5, and the conversion of section 4, which the prerelease
does not need (section 4 says what happens instead). Section 1 tells how it was before.
Marked: **read** (in the shaders `Fluid2D.lsl` and `Fluid3D.lsl` as they were on 2026-12-31), **recommended** (this page), **estimated**.

## 1. What is different today (all read)

| Setting | Fluid 2D | Fluid 3D | The same? |
| --- | --- | --- | --- |
| Velocity | an **acceleration**, added in every step: `v += dt · a · w` | a **speed** the flow is pulled to: `v = lerp(v, speed, w)` | **no** |
| Its name | Source acceleration X, Y | Source velocity X, Y, Z (m/s) | no; saved as `SourceVelocity…` in both |
| Speed 0 | does nothing | **holds the flow still** inside the source | **no**, section 3 |
| Radius | distance to where the source ends | the same | yes |
| Falloff `w` from the middle (t = 1) to the edge | `t²` | `t²(3 − 2t)`: fuller. Across a circle 1.8 times as much | nearly |
| Amount of smoke or fuel | per second | per second | yes, apart from the falloff |
| Amount of water | share of a cell per second (side view), depth per second (from above) | share that a cell is filled to, at once | no, and the labels say so |
| Temperature (fire) | mixed in with the fuel: little fuel, little heat | at least this hot, whatever the amount | **no** |
| Source stops after | missing | seconds | missing in 2D |

**Why 300 was needed.** With an acceleration the speed depends on how long the flow stays in the source. For air that crosses the whole circle it is about √(4/3 · a · r) (estimated, without pressure and drag). The preset (a = 2, r = 0.08) gives 0.5 m/s; 300 gives 5.7 m/s. Nobody can guess that from the card.

## 2. What the user sees (recommended)

Both cards have the same rows:

| Row | Meaning |
| --- | --- |
| **Sets the speed** (on / off) | On: what is inside the source moves at the speed below. Off: it is only poured in, and moves with the flow around it |
| **Source velocity X, Y (, Z)** (m/s) | shown when it is on |

And one more card in the list of forces, 2D and 3D: **Push at the source**. It has a direction and a strength (m/s²) and acts inside the circle of the source, as the setting of 2D does today. It is the answer of the issue, "who wants a push uses a force node": none of the present nodes knows where the source is.

**Example.** Water from the side, 3 m/s: X = 3, Y = 0. Today that takes a search between 50 and 300, and another one after each change of the radius. For a flame that is pushed and not led: Sets the speed off, Push at the source with 0.5 upwards.

## 3. The trap: speed 0

If 2D simply took the line of 3D, a source with speed 0 would hold the flow. Water from above has 0 as its preset: a drop would become a post that waves break on. Smoke that only rises by its heat would be held where it starts. So the switch is needed, and it is useful in 3D too, where such a source cannot be made today.

The switch needs no new constant: the number that says "source on" (`Force.w` in 2D, `Motion.w` in 3D) is 0 or 1 today and becomes 0, 1 (sets the speed) or 2 (only pours).

Details of 2D:

- **Side view water** takes the speed in the cells that are filled, as 3D does; today's push reaches the soft edge. The limit of the water speed (4 m/s in the presets) still counts; the card warns when the speed is above it.
- **Water from above** is stored as depth times speed: the pull works on the speed, `q.yz = lerp(q.yz, q.x · speed, w)`.
- **Flow Map** keeps its numbers. It is a Fluid 2D inside and uses the same two values as "what full red and green mean"; its card is another one.

## 4. Saved files

Before the first release nothing is converted (coordinator, 2027-01-02): the old meaning is gone at once. In an old file the numbers of a 2D source are read
as m/s. Who wants the old behaviour turns **Sets the speed** off and adds **Push at the source** with the old X and Y: it is the same term.

Our own samples were set by eye, against pictures from before: FluidSmoke and GpuFluidVelocity have a speed, which gives them a calmer foot; FluidFire and FlameInWind have the push, which looks as before.

| Preset | Before | Now |
| --- | --- | --- |
| Smoke 2D | acceleration 2 | on, 0.5 m/s up |
| Fire 2D | acceleration 0.5 | on, 0.3 m/s up |
| Water from the side | 0, source off | on, 1 m/s down as in 3D; the source stays off until someone turns it on |
| Water from above | 0 | off: a drop does not become a post |

Details as built: the speed comes after all forces of a step, as in 3D, so neither a wind nor the lift changes it in the middle of the source. Side-view water
keeps its two speeds on two sides of a cell; each side asks for its own share, or a jet would lean to one side. Push at the source acts only while the source is
on, and ends with **Source stops after**.

## 5. The other settings

| | Recommended |
| --- | --- |
| Temperature | 2D takes the rule of 3D: at least this hot. Today a flame gets colder when its fuel is turned down, which nobody expects from a setting called temperature. This **does** change old fires; it cannot be kept by a node. Two samples (FluidFire, FlameInWind) are looked at again. In the release notes |
| Falloff | stay. The gain is small, and every old 2D picture would change |
| Amount of water | stay, as 3D fills and 2D pours; both labels say it already |
| Source stops after | add to 2D. Small, and a box of water in 2D fills up without it (`fluid-water.md`, choice D) |

## 6. Tests

- Core's reference: a source with a speed in an empty box, 2D and 3D: the middle has this speed after a second, whatever the step length and the radius.
- Off and no push: the flow is bit for bit the one of a source with amount only.
- Water from above: a wave passes a source that only pours.
- Push at the source: after one step only the circle moves.

These are `Core/tests/Gpu/Fluid2DSourceTests.cpp` and `Fluid3DSourceTests.cpp`. In the engines `Tests/Engines/fluid_2d_drawn.py` looks at the pictures.

## 7. Decisions

| | Question | Recommended |
| --- | --- | --- |
| 1 | Speed or acceleration? | speed in both, as the issue proposes |
| 2 | A switch "Sets the speed"? | yes, in both; section 3 |
| 3 | Old files | no conversion before the release; section 4 |
| 4 | Temperature as in 3D? | yes, before the RC or never |
| 5 | Source stops after in 2D? | yes |

**Only the user can say:** 4, because old fires change, and the look of the new presets and of FluidSmoke and FluidFire.

## 8. Not in it

Several sources in one fluid, the fuller falloff in 2D, and the ring and the drain of section 9 in a Fluid 3D.

## 9. A ring and a drain in 2D (#346)

Ground smoke around a middle needs a source that is a ring, or the whole area, and something that draws it in.

- **Ring**: one number, `sourceRing` in metres. The distance from the centre becomes the distance from the line: `|distance - ring|`. 0 is the circle, bit for
  bit. The amount, the temperature, the speed and Push at the source all use this one weight. Side-view water pours in the middle of the line, as much as the
  soft edge would give.
- **Whole area**: no setting. `sourceRadius` goes up to 10000 m, and a radius much larger than the domain is the same everywhere.
- **Drain**: `drainX`, `drainY`, `drainRadius`, `drainStrength` (1/s), with the falloff of the source. A force towards the middle cannot do this: it has no
  curl, so the projection takes it out again. In smoke and fire the drain is a part of the divergence that the pressure solves: the flow runs together there
  by `strength * weight`. The density is carried to the drain and ends there; nothing else has to take it away. The box is closed, so the rest of the box gives
  way evenly by the same amount. In both waters the drain takes `1 - exp(-strength * weight * step)` of a cell, and gravity brings the rest.
- Strength 0 is no drain, bit for bit.

Tests: `Core/tests/Gpu/Fluid2DSourceTests.cpp` (the amount of a ring; the speed towards a drain against the exact one; water gets less) and
`Tests/Engines/fluid_ring.py`.
