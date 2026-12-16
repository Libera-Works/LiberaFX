---
title: Measured Against Niagara
---

[Home](index.md) · [Connect & Deliver](production-workflow.md) · [SDK & Runtime Reference](engine-integration.md)

# Measured against Niagara (Unreal 5.9)

These numbers were measured on one development machine (Windows 11, 30 task graph worker threads) in a running
Unreal 5.9 game (`-game`, 1280 × 720, VSync off). They are measurements on that machine only, not a guarantee. Each
value is the mean, in ms per frame, of 300 frames in steady state, after 4 s of warm-up. The numbers are the engine's
own frame times, as `stat unit` shows them: game thread, render thread and GPU. An empty scene costs game 1.5–1.6,
render 6.3–6.5 and GPU 5.1 ms per frame; the rows below include that.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

- [What was compared](#what)
- [About 1 particle per fountain](#one)
- [About 1,000 particles per fountain](#thousand)
- [What the numbers say](#reading)
- [Run it yourself](#rerun)

</details>

## What was compared {#what}

N fountains (N = 10, 100, 500), each emitting about 1 or about 1,000 live sprite particles, simulated on the CPU.
They stand in a grid in front of a fixed camera, all in view.

- **Niagara:** N systems from the engine's Fountain template, with its sprite renderer and CPU simulation, and the
  Spawn Rate set for the live count. Only built-in engine features are used.
- **LIBERA FX, N effects:** N effects from the bundled CpuFountain sample, in the shared simulation.
- **LIBERA FX, 1 effect + points:** ONE effect that draws all N fountains. A Libera Point Source publishes the N
  fountain positions under one shared name, and the effect spawns at those points
  ([Shared Point Sets](point-sets.md)).

The LIBERA FX columns ran twice. **Before** turns off the two #256 changes (`libera.Threads.PrepareRender 0`,
`libera.Threads.AsyncAdvance 0`): every effect's render data is read on the game thread, one after another.
**After** is the default: the render data is read and packed on the game's threads, and the advance runs on a task.

## About 1 particle per fountain {#one}

| N | Column | Live particles | Game | Render | GPU |
| --- | --- | --- | --- | --- | --- |
| 10 | Niagara | 9 | 1.85 | 7.08 | 5.60 |
| 10 | LIBERA FX, N effects (before / after) | 10 | 1.91 / 1.91 | 6.62 / 6.68 | 5.28 / 5.26 |
| 10 | LIBERA FX, 1 effect + points (before / after) | 10 | 1.83 / 1.74 | 6.48 / 6.53 | 5.08 / 5.21 |
| 100 | Niagara | 98 | 2.94 | 6.97 | 5.39 |
| 100 | LIBERA FX, N effects (before / after) | 100 | 4.47 / 4.97 | 10.08 / 11.27 | 7.67 / 8.16 |
| 100 | LIBERA FX, 1 effect + points (before / after) | 100 | 1.79 / 1.92 | 6.52 / 6.86 | 5.21 / 5.30 |
| 500 | Niagara | 496 | 8.99 | 11.50 | 5.61 |
| 500 | LIBERA FX, N effects (before / after) | 500 | 15.98 / 14.68 | 40.32 / 38.65 | 22.21 / 22.72 |
| 500 | LIBERA FX, 1 effect + points (before / after) | 500 | 1.97 / 1.97 | 6.69 / 6.77 | 5.36 / 5.36 |

## About 1,000 particles per fountain {#thousand}

| N | Column | Live particles | Game | Render | GPU |
| --- | --- | --- | --- | --- | --- |
| 10 | Niagara | 10,007 | 1.92 | 7.15 | 5.63 |
| 10 | LIBERA FX, N effects (before / after) | 10,011 / 10,010 | 2.08 / 2.11 | 6.93 / 7.01 | 5.50 / 5.51 |
| 10 | LIBERA FX, 1 effect + points (before / after) | 10,013 / 10,009 | 2.13 / 2.83 | 6.81 / 7.14 | 5.46 / 5.53 |
| 100 | Niagara | 99,977 | 3.77 | 7.81 | 6.05 |
| 100 | LIBERA FX, N effects (before / after) | 100,192 / 100,265 | 8.48 / 7.28 | 14.49 / 17.21 | 8.56 / 9.60 |
| 100 | LIBERA FX, 1 effect + points (before / after) | 100,376 / 100,395 | 23.17 / 25.56 | 14.65 / 15.85 | 7.08 / 6.96 |
| 500 | Niagara | 499,975 | 12.87 | 16.80 | 10.12 |
| 500 | LIBERA FX, N effects (before / after) | 509,651 / 507,158 | 48.82 / 33.19 | 75.23 / 74.80 | 42.52 / 39.28 |
| 500 | LIBERA FX, 1 effect + points | – | – | – | – |

The 500 × 1,000 point-passing effect (one effect with a capacity of 1,000,000 particles) did not start, so it has no
numbers.

## What the numbers say {#reading}

- **Few particles per place, many places:** one effect plus points stays at the cost of an empty scene up to 500
  fountains (game 1.97, render 6.77, GPU 5.36 ms per frame at 500). Niagara with 500 systems costs game 8.99 and
  render 11.50. LIBERA FX with 500 separate effects costs much more than either, and most of that cost is on the
  render thread and the GPU (render 38.65, GPU 22.72): every effect is its own draw with its own GPU sprite work.
- **The #256 hand-off:** with 500 × 1,000 particles in separate effects, the game thread went from 48.82 to 33.19 ms per
  frame. With 100 × 1,000 it went from 8.48 to 7.28. With few particles there is nothing to gain: the hand-off was
  not the cost there.
- **One big effect:** one effect with 100,000 particles costs game 23–26 ms per frame. Its simulation and its
  render data are read on one thread. Splitting it across threads is future work.
- **Still behind Niagara:** with many effects, the render thread and the GPU are where LIBERA FX loses most. The
  per-effect draw is the next thing to make cheaper.

## Run it yourself {#rerun}

The runner is in `Tools/Benchmarks/Unreal/LiberaEngineComparison` (not shipped). Nothing made with Niagara is in the
repository: the Niagara systems are built in your scratch project from the engine's own template.

```powershell
# fixtures (engine-fountain-sim-*, engine-fountain-points-*)
$env:LIBERAFX_DATA_ROOT = '<empty folder>'
dotnet run --project Tests/CommentImageSmokeTests.csproj -c Release -- --engine-comparison-fixtures <new dir>
# Niagara systems into the scratch project (rates = live count / the template's mean lifetime, 1.575 s)
UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests Benchmark.LiberaComparison.Niagara.CreateAssets; Quit" -unattended -RenderOffscreen -LiberaComparisonSpawnRates="333.33,3333.33" -LiberaComparisonDrawRates="0.635,635"
# the measurement, in a running game; writes <dir>/unreal-scaling.csv
UnrealEditor <project> -game -windowed -ResX=1280 -ResY=720 -nosplash -unattended -ExecCmds="libera.Comparison.Scaling" -LiberaComparisonFixtures=<fixtures> -LiberaComparisonOutput=<dir>
```

Options: `-LiberaScalingCounts=10,100,500`, `-LiberaScalingLive=1,1000`, `-LiberaScalingColumns=niagara,effects,points`,
`-LiberaScalingWarmSeconds=4`, `-LiberaScalingFrames=300`.
