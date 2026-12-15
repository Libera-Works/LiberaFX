# CPU particle VM speed (#151)

Status: stage 0 (baseline) measured 2026-12-15. Next: why a stage runs on the interpreter, interpreter blocks of 32
particles, one system on several threads, a wider batch path. Every stage reports against the baseline below.

## Stage 0: baseline against Niagara's Fountain template

### Conditions

- One machine (16 physical / 32 logical cores, AMD Radeon RX 6700 XT), Unreal Engine 5.9 editor process
  (`UnrealEditor-Cmd`, Development, `-RenderOffscreen`), one heavy job at a time (engine lock). The UE 5.9 VectorVM
  and Niagara are the engine's shipped binaries.
- **Niagara:** the engine's `Fountain` emitter template as shipped, with only Spawn Rate changed from 90 to
  **10000/s** and its renderer disabled (`/Game/LiberaComparison/NS_LiberaFountain_Template`, built by
  `LiberaComparison.Niagara.CreateAssets`). Simulation target CPU. Lifetime stays the template's random
  **1.4–1.75 s**, so about **15,750** particles are alive in the steady state.
- **LIBERA FX:** `engine-fountain-template.lfxp` (`Tests/EngineComparisonTemplateFixture.cs`), the bundled CpuFountain
  sample rebuilt to the template's values (read from its inventory, `LiberaComparison.Niagara.Inventory`):

  | Template module | Value | LIBERA FX graph |
  | --- | --- | --- |
  | Spawn Rate | 10000/s (comparison) | container rate 10000, capacity 20000 |
  | Initialize Particle: Lifetime | random 1.4–1.75 s | Random Float → Life |
  | Initialize Particle: Uniform Sprite Size | random 6–12 cm | Random Float → Size (square) |
  | Initialize Particle: Sprite Rotation | random 0–360° | Random Float 0–2π → Rotation |
  | Initialize Particle: Mass | random 0.75–1.25 | none (LIBERA FX mass is for the Constraint Solver only) |
  | Shape Location: Sphere | radius 8 cm, volume | Emitter Sphere 0.08 m added to the emitter position |
  | Add Velocity: In Cone | 32°, speed random 500–850 cm/s, speed falloff 0.5 | cos θ uniform in the cone, φ uniform; speed random 5–8.5 m/s, × (1 − 0.5 · edge fraction) |
  | Gravity Force | −980 cm/s² | Integrate Motion, −9.8 m/s² |
  | Drag | 0.25 | v ÷ (1 + 0.25 · dt) after the gravity step |
  | Scale Color (alpha curve) | 2-key cubic curve | the sample's 2-key fade curve |

  Not mirrored: the cone's "Distribution Along Cone Axis" bias, the mass, the material random, Niagara's
  interpolated spawn. The two graphs do comparable work per particle; they are not bit-equal effects.
- **Steady state:** 600 warm-up frames (10 s) at 1/60 s, then 600 measured frames; 3 repeats.
- **What is timed** (`LiberaComparison.Fountain.TemplateTiming`):
  - Niagara: its own per-system counters (`FParticlePerfStats`: game thread tick, concurrent tick on task threads,
    finalize, end of frame) per frame, and the isolated world's tick wall time above an empty world as a cross-check.
  - LIBERA FX: `SpawnableHost::advance` wall time on the calling thread, no drawing.
- **Threads:** Niagara with `fx.Niagara.SystemSimulation.AllowASync 0` (game thread) and `1` (the default: task
  threads). In UE 5.9 the VectorVM runs one emitter's chunks one after another (`VectorVMRuntime.cpp`, the chunk
  loop in `ExecVectorVMState`), so one emitter is one thread either way. LIBERA FX has no worker split for one system
  yet (part 3), so its rows are the calling thread; "default threading" is the same path.

### Results (ms per frame, mean of 3 repeats)

| Engine | Path / threading | Live particles | Simulation ms | Range over repeats |
| --- | --- | --- | --- | --- |
| Niagara | game thread (AllowASync 0) | 15,720–15,760 | **0.018** | 0.018–0.019 |
| Niagara | default (AllowASync 1): 0.003 GT + 0.021 task | 15,730–15,750 | **0.024** | 0.023–0.025 |
| LIBERA FX | automatic (batch path), calling thread | 15,835 | **1.43** | 1.40–1.47 (p95 1.47–1.68) |
| LIBERA FX | interpreter only, calling thread | 15,835 | **19.4** | 19.3–19.6 (p95 20.0–20.3) |

The world wall time above an empty world agrees with Niagara's counters (0.021–0.025 ms on the game thread). Niagara
scales as a small fixed cost plus a linear part: 0.0063 ms at ~525 live particles, 0.010 ms at ~5,250
(`LiberaComparison.Fountain.Timing`, same run).

- **Per particle:** Niagara about 1.2 ns, LIBERA FX batch about 90 ns, interpreter about 1.2 µs. The batch path is
  about **75–80× slower** than Niagara here; the interpreter about 1,000×.
- **Path:** the automatic run is 13.5× faster than the interpreter-only run, so the Update stage runs on the batch
  path. Which stages fall back, and why, is not reported by the runtime yet; part 1 adds that, and this table gains
  the reason column then.
- **Build note:** inside Unreal the old 10k fountain (`engine-fountain-sim-10k`) takes 0.62 ms automatic, against
  0.18 ms for CpuFountain-10000 in `Tools/Measure-VmBaseline.ps1` (CMake Release). Part 2 checks the Unreal build's
  compiler flags and the host-level overhead before comparing kernels.

### Harness fixes made for stage 0

- The comparison ran its frames inside one engine frame, and the tick manager runs a tick function at most once per
  `GFrameCounter`: Niagara's world manager ticked once, so every earlier Niagara timing in this harness measured a
  system that never advanced. `TickWorld` now advances `GFrameCounter` (Timing, TemplateTiming, Lifecycle).
- Niagara refuses to activate without a renderer (`FApp::CanEverRender`), so these tests need a real RHI
  (`-RenderOffscreen`), not `-NullRHI`.
- `LiberaComparison.Niagara.CreateAssets` read `-LiberaComparisonSpawnRates=a,b` only up to the comma.
- The inventory now also lists each script's rapid iteration parameters: the literal module inputs (Spawn Rate,
  Lifetime Min/Max, cone, speed range, drag) live there, not on graph pins.
- Known mismatch, not fixed here: the 1k/10k Niagara systems use rates from the LIBERA sample's 3 s lifetime, so
  Niagara holds ~525 / ~5,250 particles against LIBERA's 1,000 / 10,000 in `LiberaComparison.Fountain.Timing`. The
  template comparison above uses the same rate on both sides.

### Rerun

```powershell
# fixtures
dotnet run --project Tests/CommentImageSmokeTests.csproj -c Release -- --engine-comparison-fixtures <new dir>
# an isolated UE 5.9 project with LiberaRuntimeForUnreal (Install-LiberaRuntimeForUnreal.ps1 -Link) and
# Tools/Benchmarks/Unreal/LiberaEngineComparison junctioned into Plugins; build MyProjectEditor, then, under the
# unreal engine lock, one group per launch:
UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests LiberaComparison.Niagara.CreateAssets; Quit" -unattended -RenderOffscreen -LiberaComparisonSpawnRates="<1k>,<10k>"
UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests LiberaComparison.Fountain.TemplateTiming; Quit" -unattended -RenderOffscreen -LiberaComparisonFixtures=<dir> -LiberaComparisonOutput=<dir>
```

Output: `<output>/unreal-fountain-template-timing.csv`.
