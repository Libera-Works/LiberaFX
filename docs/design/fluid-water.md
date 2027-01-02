# Water that keeps its volume and its surface (#484, #498)

Status: approved and built, 2026-12-26 (every recommendation of section 5). Section 3 has the numbers of the trial before it, section 7 what the work added. It covers the water of Fluid 3D and the side view of Fluid 2D. Shallow water, smoke and fire stay as they are. Related: `fluid-3d.md`, `fluid-spray.md`, `shader-sdk.md`.

## 1. The faults

| | Fluid 3D (#484) | Fluid 2D, side view (#498) |
| --- | --- | --- |
| Transport today | Each cell looks back along its velocity and reads what was there. Nothing makes sure that this water leaves another cell | Flows through the sides of the cells. It keeps the amount |
| Sharpening today | Each cell changes its own fraction. This adds and removes water | None |
| What one sees | The water gets less when it moves | The water turns into haze when it moves |

**The cause of the haze is proven.** We rocked a 2D tank of 64 x 64 cells for 10 s. The *edge* is the number of cells per column that are neither full nor empty (0.05 to 0.95); a sharp surface has 1 to 2.

| 2D run | Edge | Water in cells that are less than half full |
| --- | --- | --- |
| as it is | 52.8 | 47 % |
| as it is, and only a sharpening is added | 3.9 | 1.7 % |
| everything of section 2, but without the sharpening | 32.6 | 2.2 % |
| everything of section 2 | 1.3 | 1.0 % |

So the missing sharpening is the main cause. A second one helps it: the pressure treats a cell with 1 % of water like a full one, so haze carries itself and cannot fall together.

## 2. The design

One method for 2D and 3D. Every change of the water is an amount that passes through the side between two cells. What one cell gives, the other gets.

1. **Move.** The amount through a side is the fraction of the cell that the flow leaves, times the speed through the side. No cell gives more than it has, and none takes more than fits under twice its volume. 2D does this today, without the second limit. In 3D the speeds through the sides come from the forces and the pressure, not from the finished velocity of the cells: only these speeds are free of divergence.
2. **Sharpen.** Water passes from the emptier to the fuller neighbour, along the direction in which the water gets more. A small spread against it keeps the surface about one to two cells thick, so slopes do not turn into stairs. The strength follows the speed of the water, because only moving water blurs. Still water is left alone.
3. **Air rises.** Water also sinks into a cell that is not full and has water below it. This closes the bubbles of one cell that a jet leaves behind. It replaces the rule of #474 that filled them with new water.
4. **Too full.** A cell over 1 gives the rest to its neighbours, and the pressure of the next step pushes water out of it.
5. **The pressure knows where the surface is inside a cell.** Today a cell is water or air. Then a bump that is lower than a cell never flows away; the sharpening made such bumps stay for ever in the trial. Now the way to the surface follows from the two fractions beside it. Only the number by which the pressure is divided changes, so the pressure steps read nothing more. In 2D the pressure starts at a fraction of 0.5, like in 3D.
6. **Air beside the surface (3D)** gets the gravity and the full pressure of its wet side. Without this, still water kept a pattern of up and down in its velocities.
7. **Whole parts.** Amounts are rounded down to multiples of 2^-23. A float holds these exactly up to 2, so sums have no rounding error. Without this, a still 2D pool lost 0.01 % in 5 s in the trial.

### The fixed numbers

| Number | Value of the trial | Why |
| --- | --- | --- |
| Strength of the sharpening | 2 x the way of the water in the step, at most 0.3 | At 1, air stays longer in the pool. At 3 and more, single small drops hang in the air |
| Spread | 0.3 | 0.5 makes a still surface one cell thicker |
| Rising air | A quarter of the strength of the sharpening at the greatest speed of the water | Enough to empty the pool of air after a jet |
| Nearest surface | 0.1 of a cell | Keeps the pressure from growing without limit |

### Passes

| | Today | New |
| --- | --- | --- |
| 2D | ... Project, `AdvectDye`, Publish | ... Project, `MoveWater`, `WaterNormal`, `SharpenWater`, Publish |
| 3D | ... Project, `AdvectState`, Publish | ... Project, `WaterSides`, `MoveWater`, `WaterNormal`, `SharpenWater`, Publish |

- `ApplyForces` puts the fraction into the free `w` of the velocity. `Divergence` writes the number to divide by into its free `y`. `ProjectVelocity` reads the fraction from `w` and writes 0 there again.
- `WaterSides` writes into Divergence, which nobody needs any more in this step.
- `MoveWater` writes the scratch of the state. `WaterNormal` goes from the scratch to the state, with the direction in the free `xyz`. `SharpenWater` goes back to the scratch. Publish stays as it is.

**No new buffer.** 144 bytes per cell stay, and so do the limits of the grid, the pool and the budgets. (#484 expected one more buffer; the free lanes make it unnecessary.)

### Limits and engines

- **Bindings:** the new kernels use the resources that every kernel of the module declares already: at most two read and one written. 3D stays at 4 read and 3 written buffers. 2D stays at 3 read buffers, 1 texture to read, 2 written buffers and 1 written texture. The smallest limit is 8 written ones (Unity on Direct3D 11).
- **Constants:** none is new. The numbers of the sharpening are fixed in the shader. The layouts of the constants stay, and so do the names of today's entries, so the shader ABI number does not change.
- **Plan:** at most 139 passes in 2D and 138 in 3D, of 144 places.
- **The same in all engines:** the kernels are in `Fluid2D.lsl` and `Fluid3D.lsl` and the plan in `LbFluid2D.h` and `LbFluid3D.h`, with their twins in C#. Unreal, Unity and Godot only add the kernels to their lists. New kernels go to the end of the lists, because the numbers of `Collect` and `FieldGrid` are fixed.
- **CPU:** `LbFluid3DReference.h` runs the text of the shader and gets the new passes. 2D has no such reference; the trial made one in the same way, and it comes with the repair.
- **On a graphics card** the two cells of a side compute the amount each for itself, so a compiler could round them differently. Section 7 has the measurement: it does not matter.

### Sources, walls and the rest

| | What happens |
| --- | --- |
| Source, 3D | Fills its cells up to the amount, as today. This is the only place where water is added |
| Source, 2D | Adds what fits under 1, as today |
| **Source stops after** (3D) | No change. After that time the amount stays the same |
| Full box | A source that never stops now fills the box, because nothing is lost any more. See the choices in section 5 |
| Walls | All sides are closed. The speed through a wall is 0 |
| Obstacles, sinks, open edges | A fluid has none today. In this method an obstacle is a side with speed 0, an open edge is a side at the border where water may leave, and a sink is a cell that gives water to nobody |
| Long steps (#477) | Stay. A cell gives at most what it has, also in the longest step |
| Published fraction | Limited to 1 when it is written, so particles, Fields, spray and the draw never see more |

**Smoke and fire** keep their passes, kernels and plan. The kernels that they share with water change only inside the branch for water. The repair needs a test that runs both before and after and compares every bit on the CPU, and the pictures of the engines.

## 3. Results of the trial

CPU, the shader's own text plus the new kernels, 60 frames a second. *Before* in 2D gives the same numbers as Godot in #498 (middle of the water at 36, 51 and 58 cells; fullest cell 1.00, 0.78 and 0.59), so the CPU stands for the engine. All numbers are measured.

| Scene | Cells | Time | Water, before | Water, new | Edge, before | Edge, new |
| --- | --- | --- | --- | --- | --- | --- |
| 3D, still pool | 32³ | 12 s | 104.1 % | 100.0 % | 0.0 | 1.0 |
| 3D, jet for 2.5 s | 32³ | 12 s | 93.7 % | 112.4 % | 0.1 | 1.1 |
| 3D, rocking tank, 2.5 m/s² | 32³ | 12 s | **41.2 %** | 100.0 % | 1.4 | 2.1 |
| 3D, jet for 2.5 s | 64³ | 5 s | 93.1 % | 110.9 % | 0.7 | 1.2 |
| 3D, rocking tank, 2.5 m/s² | 64³ | 4 s | **56.7 %** | 100.0 % | 3.5 | 2.7 |
| 2D, still pool | 128² | 5 s | 100.0 % | 100.0 % | 1.0 | 1.0 |
| 2D, jet for 2.5 s | 128² | 8 s | 147.4 % | 147.8 % | **128** | 1.1 |
| 2D, rocking tank, 0.8 m/s² | 128² | 30 s | 100.0 % | 100.0 % | **78** | 1.1 |
| 2D, rocking tank, 1.5 m/s² | 128² | 30 s | 100.0 % | 100.0 % | **107** | 1.2 |
| 2D, rocking tank, 2.5 m/s² | 128² | 30 s | 100.0 % | 100.0 % | **128** | 1.2 |

- "Water" is against the start. A jet pours for 2.5 s, so its number has to be above 100 %. Without a source the new amount does not change any more, to the last bit, in all these runs.
- In 2D the fullest cell is 1.00 after 30 s for all three strengths, and the middle of the water stays near its place at the start (22, 23 and 25 instead of 36, 51 and 58 cells).
- The amount and the edge also hold with 15 frames a second (long steps), with cells that are not cubes, and with 128 pressure steps.
- A jet that never stops fills the box: 3D at 16³ stops at 92 % of the box and 2D at 32² at 87 %, after 60 s; no cell gets overfull.

**The same runs with the built shaders** (2027-01-02, CPU, the shader's text). The amount of water is the same in every row from the end of the source on, to the last digit that was written.

| Scene | Cells | Time | Water | Edge, the highest and the last | Fullest cell |
| --- | --- | --- | --- | --- | --- |
| 3D, jet for 2.5 s | 32³ | 12 s | 11,082.66 cells from 2.5 s to 12 s | 1.3, 1.1 | |
| 3D, rocking tank, 2.5 m/s² | 32³ | 12 s | 9,830.40 cells | 2.4, 2.3 | |
| 2D, rocking tank, 0.8 m/s² | 128² | 30 s | 5,734.40 cells | 1.5, 1.2 | 1.00 |
| 2D, rocking tank, 1.5 m/s² | 128² | 30 s | 5,734.40 cells | 1.5, 1.4 | 1.00 |
| 2D, rocking tank, 2.5 m/s² | 128² | 30 s | 5,734.40 cells | 1.7, 1.5 | 1.00 |
| The same, without the sharpening step | 128² | 30 s | 5,734.40 cells | **72, 72** | **0.78** |

**Cost (a count, not a time).** Reads of a cell in one step of 3D: about 285 today with 30 pressure steps, about 75 more with the new passes. That is about a quarter more, and about 14 % more with the 60 pressure steps of the water preset. In 2D, with 128 pressure steps, about 4 % more. The time on a graphics card has to be measured with the repair.

## 4. The look

**Better:** 3D water no longer gets less in a tank that moves. Waves and splashes stay high. Jets and drops do not fade on their way. In 2D there is a clear surface, with waves, and the jet falls as drops and not as smoke.

**Different, to be looked at in the engines:**

- A thin jet in 2D breaks into drops. Thin veils in the grid are gone in 2D and 3D; for spray there is *Spray*.
- A 3D pool rises while a source pours, and waves run longer, because no water disappears.
- Foam and spray read differences in speed. Their thresholds were set with today's water (#474, #399) and may need a new look.
- Drops smaller than about two cells look like blocks.
- A drop in free fall got flat and wide in the trial, because the air beside it stood still. The work repaired this for 3D (section 7).

## 5. The choices (all decided as recommended)

| Choice | Recommendation |
| --- | --- |
| A. Sharpen once or twice in each step | **Once.** The edge is at 1 to 2 cells already. Twice costs two more passes |
| B. A setting for the sharpness on the card | **No.** One fixed look in all engines. It can come later without a new format |
| C. A source that never stops fills the box | **Accept it, and tell the author.** It is what the settings say. Fluid3DWater pours for ever, so give that sample *Source stops after*, and write it into `docs/site/fluid.md`. A drain or an open edge would be a new feature |
| D. *Source stops after* for Fluid 2D | **Not now.** 2D has only *Source* on or off. It has the same need as C, but it is a new setting. A separate issue |
| E. Pressure in 2D from a fraction of 0.5 | **Yes.** Haze falls together, and 2D and 3D follow one rule |
| F. The surface inside the cells for the pressure (2.5) | **Yes.** Without it, 3D pools stay bumpy for ever after a jet |
| G. Saved solver steps of old 2D water projects | An effect can hold a copy of the built-in plan (*Solver steps*). The new plan differs from it, and playback would refuse it. **Take a copy that equals the old built-in plan as the built-in plan** when the project is read |
| H. Order of work | **2D and 3D in one change**, first Core with the tests, then Godot, Unity and Unreal |

## 6. Tests

- 3D: a closed tank that rocks for 12 s, and a jet that stops: the amount of water stays the same. Fails today (41 % left after rocking).
- 2D: a tank that rocks for 30 s: edge below 3 cells and fullest cell above 0.95. Fails today (128 and 0.59).
- Both: still water keeps its level and has no speed; the surface is level again some seconds after a jet; no air stays in the pool.
- Smoke and fire on the CPU: every bit as before.
- Each engine: the amount after some seconds against the CPU.

## 7. What the work added to the design

- **The speed limit of 2D water is one for each axis.** The two speeds of a cell lie on two different sides of it. One limit for the length of both made a jet that falls straight lean to one side: the slanted streaks of the trial. All sums are ordered so that a mirrored scene gives mirrored numbers. A straight jet is now the same on both sides until rounding grows in the splash.
- **A 2D source pours into the middle of its circle.** Its amount is the same as the soft circle had, but the cells are full, so a jet starts as a stream and not as drops. The push on the velocity keeps the soft circle.
- **The strength of the sharpening is local.** It follows the speed in the middle of each cell, not the greatest speed of the whole grid. So a splash on one side does not change calm water on the other.
- **Thin water on a surface takes the push of the water under it (2D).** Else it fell through the surface a little in every step, and still water crept.
- **Air beside the surface takes the speed of the water (3D).** Before, it stood still and braked the tip of a jet: the tip opened like a bell and threw spray in the air. Now a jet falls as a straight stream, and spray starts only where it meets the pool.
- **The drawn edge of 2D water is the line where a cell is half full.** The picture blends the fraction from cell to cell. That blend is one cell wide where the surface fills a cell, and two where it does not, so a nearly level surface showed a step at every such place. Now the shading draws the edge at the half, about a third of a cell soft. Water that fills no cell to the half is not drawn, as in 3D. The picture in the graph and the amounts do not change.
- **Only water that stands up has a dark rim (3D).** The rim of a thin stream or drop shows its darker surroundings. The crest of a wave is thin and seen from the side too, and got the same dark line. Behind and below a crest is its own pool, so the rim now fades out as the surface turns upward.
- **Packages need nothing.** The program part of a package holds the settings of a fluid, never its passes. Each engine plans them itself. The copy of the card beside it can hold a saved plan, but no engine reads that. So a package from before, with or without a saved plan, plays with the new water and is not refused.
- **A saved copy of the old built-in plan** (choice G) counts as the built-in plan. The editor shows today's plan for it. A plan that the user has changed is refused as before.

### Measured in the engines

A closed tank that rocks for 60 s: the change of the amount of water, against the start (AMD card, 2026-12-26).

| | Unreal (D3D12) | Unity (D3D11) | Godot (Vulkan) |
| --- | --- | --- | --- |
| 2D, 128 x 64 | below 5 parts of a billion | 0 | below 5 parts of a billion |
| 3D, 32³ | 0 at the end | 0 at the end | 0 at the end |

In 3D the sum can be up to 2 parts of a million smaller for a moment. A few cells are a little too full then, and the published fraction is limited to 1. It does not add up. The edge stays at 1.4 to 2.2 cells for a column in all three.

Smoke and fire: the CPU gives every bit as before, Unreal gives the same totals, and Godot the same pictures (one of eight differs in one pixel, by 1 of 255).

Foam and spray keep their thresholds: we looked at the samples before and after, and the amount of foam and drops is alike. No drop comes from the free tip of a jet, only from where it meets the pool. A jet reaches its pool earlier, because its tip no longer hangs in the air, so the first spray comes earlier too.
