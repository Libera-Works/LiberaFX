# The source of a fluid: one meaning in 2D and 3D (#565)

**Status:** design, 2026-12-31. Nothing is built. The issue asks for a decision before the RC, because the meaning of saved numbers changes.
Marked: **read** (in the shaders `Fluid2D.lsl` and `Fluid3D.lsl` of today), **recommended** (this page), **estimated**.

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

Numbers cannot be converted: a push and a speed differ in time (comment of 2026-12-26). **But the behaviour can be kept**, as the rule of #564 wants it: the step changes the file, not the number.

> A Fluid 2D with an acceleration gets **Sets the speed: off** and a node **Push at the source** with the old X and Y.

The force is the same term in the same pass, so the picture stays but for rounding. That holds for all four models. Cases:

| Case | What happens |
| --- | --- |
| Acceleration 0 | only the switch, off |
| 3D | the switch, on; nothing else |
| Eight force nodes already (the limit) | cannot be kept: the push is left out, and the report names the card |
| The value was left at the preset and so is not in the file | the step has the presets of today as a frozen table |

Until the RC this is a practice step (`file-conversion.md`), so our own samples go through it as well. **No sample has to be adjusted by eye for this.** Only the presets of new cards get new numbers, by eye:

| Preset | Today | First try |
| --- | --- | --- |
| Smoke 2D | 2 (≈ 0.5 m/s, estimated) | on, 0.5 m/s up |
| Fire 2D | 0.5 (≈ 0.3 m/s, estimated) | on, 0.3 m/s up |
| Water from the side | 0, source off | on, 0; to be set by who turns the source on |
| Water from above | 0 | off |

Of the samples, FluidSmoke, FluidFire, FlameInWind and GpuFluidVelocity use the acceleration. FluidSmoke and FluidFire should then be rebuilt with a speed, as they teach the feature; the other two may stay.

## 5. The other settings

| | Recommended |
| --- | --- |
| Temperature | 2D takes the rule of 3D: at least this hot. Today a flame gets colder when its fuel is turned down, which nobody expects from a setting called temperature. This **does** change old fires; it cannot be kept by a node. Two samples (FluidFire, FlameInWind) are looked at again. In the release notes |
| Falloff | stay. The gain is small, and every old 2D picture would change |
| Amount of water | stay, as 3D fills and 2D pours; both labels say it already |
| Source stops after | add to 2D. Small, and a box of water in 2D fills up without it (`fluid-water.md`, choice D) |

## 6. Order

| | Piece | Size |
| --- | --- | --- |
| 1 | The switch and the speed in both shaders; Core's reference; constants from the three plugins and the converter | S–M |
| 2 | Push at the source in both lists of forces | S |
| 3 | Cards, texts EN and JA, warning about the water limit, AI tools | S |
| 4 | The step for old files, with pairs; samples converted | S |
| 5 | Presets, FluidSmoke and FluidFire by eye; guide | S, needs the user's eye |
| 6 | Temperature; Source stops after in 2D | S each, commits of their own |

1 to 4 go together. The package changes: format 1 stays until the RC, and effects are exported again.

Files: `Core/Shared/Shaders/Fluid2D/Fluid2D.lsl`, `Fluid3D/Fluid3D.lsl` (the Unity, Unreal and Godot shaders are generated), `Editor/Assets/Package/Blocks.json`, `Core/Source/Gpu/LbFluid2DReference.h`, `LbFluid3DReference.h`, `Converter/Gpu/Fluid2D/*`, `Converter/Gpu/Fluid3D/*`, the settings of the fluids in each plugin,
`Editor/Assets/Translations/Fluid*.json`, `Conversion/Steps/FluidSource`, `docs/site/fluid.md`.
P7 and P8 of foundation 2 move these shaders later. The change is a few lines in each, so it need not wait; whoever comes second merges them.

**Tests**

- Core's reference: a source with a speed in an empty box, 2D and 3D: the middle has this speed after one step, whatever the step length and the radius.
- Off and no push: the flow is bit for bit the one of a source with amount only.
- An old file before and after the step: the same velocity field after 60 steps within rounding, for all four models.
- Water from above: a wave passes a source that only pours.
- One engine question: the speed in the middle of the source, read from the Field output, 2D and 3D.

## 7. Decisions

| | Question | Recommended |
| --- | --- | --- |
| 1 | Speed or acceleration? | speed in both, as the issue proposes |
| 2 | A switch "Sets the speed"? | yes, in both; section 3 |
| 3 | Old files | switch off and Push at the source: they look the same |
| 4 | Temperature as in 3D? | yes, before the RC or never |
| 5 | Source stops after in 2D? | yes |

**Only the user can say:** 4, because old fires change, and the look of the new presets and of FluidSmoke and FluidFire.

## 8. Not in it

Sources with other shapes, several sources in one fluid, a drain, and the fuller falloff in 2D.
