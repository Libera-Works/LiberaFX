# A limit for the fluid work of a picture (#622)

Status: 2027-01-02. Built in Core and the three plugins. Not yet measured: the value of the limit on graphics cards (section 4).

## 1. The fault

An operating system resets a graphics card that does not finish a piece of work in time, on Windows after about two seconds. The program loses its device then. A fluid had a limit for its own steps (**Maximum substeps**, up to 64), and nothing had a limit for all of them together. Three ways led past the two seconds:

- several large fluids in one picture;
- a game that moves an effect on by hand, many steps at once: 150 steps of a 64 × 64 × 64 water took about 4 s on a fast card (2026-12-30);
- a live preview that catches up. It looked at the time of the CPU only.

## 2. The rule

All fluids of a process share one limit for a picture: **2^29 cells times passes** (`kLbFluidBudget`, `LbFluidBudget.h`). Each fluid asks Core before its step (`paceFluid`, in C `libera_fluid2d_pace` and `libera_fluid3d_pace`):

1. **There is room**: the step is the one that was asked for, to the last bit. This is every frame of today's samples.
2. **There is no room**: the fluid waits. It takes no step and shows what it has, like a fluid of a paused effect. Its time is kept. A later picture makes up for it, as for any long frame: up to Maximum substeps, and what is longer is lost.
3. **One fluid alone needs more than the limit**: it makes as many substeps as fit, and at least one. The rest of its time is lost.

Who waits longest comes first. What those before it in the line need is not free for the others, so each fluid goes on, whatever the order in which the effects were made. A fluid that does not come back for the next picture (it ended) loses its place.

A preview that catches up makes one step for a picture while a fluid waits (`PreviewClock`). So it is slower then, and the fluid loses no time.

The effect says it once (`fluidHeldBack`), with the size of the fluid and what to change. The message goes where that of a fluid without memory goes. An engine tells it once for each effect package, not for each instance that plays (#192).

## 3. What an engine does

- It gives the number of the picture: Unreal `GFrameCounter` of the game thread, Unity `Time.frameCount` and the updates of its editor, Godot the process frames. 0 is *no pictures*, and nothing is limited. The pictures that an engine makes for the editor (#400) take their steps with 0: the limit is for playing in real time, and the same request must give the same pictures whatever else plays. The engine waits for the graphics card after each of these steps instead, so no piece of work gets long.
- It uses the delta that comes back. 0 is the path of a paused fluid, which all three had already.
- It tells Core when a fluid was held back.

A program that waits for the graphics card may call `libera_fluids_finished`: the picture has its full room again.

## 4. Why this number

Water of 64 × 64 × 64 cells with 16 substeps and spray took about 27 ms on a card of 2021 (Radeon RX 6700 XT). That is about 6 thousand million cells times passes in a second. The limit is then about 90 ms there, and less than a second on a card that is ten times slower.

| Sample | Of the limit, at most |
| --- | --- |
| Fluid3DWater | 54 % |
| Fluid3DSpray | 31 % |
| Fluid3DThickSmoke | 19 % |
| all others | below 15 % |

Those numbers are worked out, not measured: cells × passes × Maximum substeps. What the time of the card alone is has to be measured before the number is final.

## 5. Not in the limit

- **GPU particles.** A step of them cannot wait without moving births, and their work is far smaller: a million particles are one pass or a few over a million elements. A long Effect Warmup of many particles can still be much work.
- **Drawing.** It belongs to the engine.

## 6. Tests

`FluidBudgetTests.cpp`: below the limit nothing changes; 150 steps in one picture send no more than the limit and lose no time by waiting; seven fluids with room for two and a half all go on; a fluid that is too large alone; the preview. `StatisticsTests.cpp`: the message, once.
