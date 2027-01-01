---
title: Quality and Platform Limits
---

[Home](index.md) · [Connect & Deliver](production-workflow.md) · [SDK & Runtime Reference](engine-integration.md)

# Quality and platform limits

One effect package runs on every platform. Two things decide how much it does:

- **The quality tier** (five slots, Low, Medium, High, Ultra, Cinematic unless the project renames them) is passed by the game while it runs. LIBERA FX has its own tier: it never reads the engine's quality settings. Effect authors choose what changes per tier with the **Scalability** node.
- **A platform profile** (`.lfxprofile`), written by the game team, sets hard limits per platform: how many effects, how much memory, how many particles.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## For effect artists: the Scalability node

![Quality tiers (Low to Cinematic) with live Scalability switching and .lfxprofile platform caps](images/diagrams/scalability-tiers.png)

Add **Scalability** (group Logic) where a number may drop on weaker hardware: a spawn rate, a burst count, a size, a noise detail. Set one value per tier in the Inspector. The output follows the tier live: when the player changes the quality option, the effect uses the new value from the next step, with no restart and no hitch.

- Before the game provides a tier, **High** is used.
- **Quality Tier** (also in Logic) outputs the tier as a number: 0 Low, 1 Medium, 2 High, 3 Ultra, 4 Cinematic. Use it with comparisons when one number is not enough.
- Buffers keep their largest size. Lowering the tier uses less of them; it never reallocates.
- For a decision about a Signal, wire **Quality Tier** to a **Compare** and its **Condition** to a [**Branch**](signals-and-lifecycle.md). A **Quality Branch** of an older effect keeps working.

### In GPU particles {#in-gpu-particles}

The Spawn and Update graphs of a [Particle](gpu-particles.md) card on the GPU have the same two tools:

- **Scalability** has no inputs. Set the five values in the Inspector; the output is a Scalar that follows the tier live, like on the CPU.
- **Read Uniform → Quality Tier** gives the tier as a Scalar: 0 Low … 4 Cinematic.
- Before the game provides a tier, **High** is used, as on the CPU.
- The capacity stays the authored maximum. Use Scalability on what a step does (for example a size, a lifetime or a noise detail), not on the capacity.

### In Render Graphs

A renderer's [Render Graph](render-graph.md) can use **Scalability** and **Quality Tier** too, on CPU and GPU renderers. They follow the same tier as the simulation, so a size, a colour or a fade can step down with the quality option. Before the game provides a tier, **High** is used.

A Custom Topology rule graph does not take them: on GPU particles it is rejected when the effect is compiled, and on CPU particles it gives the High value.

### Try a tier in the editor

The timeline bar has a **Quality** selector. **Game** uses the tier the game passes to LIBERA FX; choosing a tier makes every connected engine run that tier, so you can watch the effect at Low next to High without touching the game's options. The list shows the tiers the project uses, by the names in the project settings. The previewed effect runs the tier from its first particles, and the engine returns to the game's tier when the editor disconnects.

### Tier names in the project

The project settings file (**Project settings**, `project.lfxsettings`) names the five tier slots, marks which ones the project uses and sets the default tier, for example Low, Medium, High, **Epic**, and Cinematic unused. The names are for people: packages and the game only use the slot number (0 to 4).

## For programmers: platform profiles

A profile is a small text file. Core parses it, so the same file works in Unreal, Unity and Godot.

```ini
; LIBERA FX platform profile
[profile]
name = Handheld
defaultTier = Medium           ; used until the game provides a tier

[limits]
maxEffects = 256
maxActivePerTemplate = 16
memoryPerTemplateKiB = 2048
preparedHostPool = 128
preparedPoolMemoryMiB = 64
preparedPoolIdleTrimSeconds = 30
maxCpuParticles = 20000
maxGpuParticles = 200000
fluidMemoryMiB = 64
fieldMemoryMiB = 32
constraintIterations = 8
signalValuesPerFrame = 256

[tier.Low]                     ; caps that apply only at this tier
maxCpuParticles = 8000
```

- Lines starting with `;` or `#` are comments, and so is text after ` ;` or ` #`.
- A `maxEffects` or `preparedHostPool` above 65536, or a `maxActivePerTemplate` above 4096, counts as that number, with a warning.
- A key the profile leaves out keeps the engine's or component's own value.
- Unknown sections and keys are warnings, so newer profiles still load in older runtimes. A malformed value is an error that names its line.
- In this release a profile replaces **max effects** (shared effect world), the **prepared host pool** maximum (`preparedHostPool`: the most playbacks one pool grows to, default 1024), the **prepared pool memory** (`preparedPoolMemoryMiB`: all prepared pools of a world together; see [Prepare playback](engine-integration.md#prepared-playback)), the **automatic shrinking** of grown pools (`preparedPoolIdleTrimSeconds`: seconds with no more than the starting capacity in use; unset = off), **max active per template**, the **memory budget per template**, the **signal firings with a value per frame** (`signalValuesPerFrame`, 1 to 65536, default 256: the firings one effect accepts between two advances; firings are not queued, so a larger number costs no memory, only the work of the firings; a custom engine reads it as `LIBERA_PROFILE_SIGNAL_VALUES_PER_FRAME` and passes it to `libera_spawnable_host_set_signal_values_per_frame` (`libera_spawnable_host_signal_values_per_frame` reads the limit in use back); see [Emit without new effects](emit-without-new-effects.md)) and the **fluid grid memory** (`fluidMemoryMiB`, see [Preallocate fluid grids](engine-integration.md#preallocate-fluid-grids)); other keys are validated.

### Load a profile

| Engine | How |
|---|---|
| Unreal | Put `LiberaFx.lfxprofile` in the project's `Config` folder, or call `SetLiberaRuntimeProfileText` at startup (for example per platform). |
| Unity | Put the `.lfxprofile` file into the `Assets` folder (Unity imports it as a TextAsset) and assign it to **Runtime Profile** on `LiberaFxEffect` (it then counts for every effect of the game), or call `LiberaFxRuntimeProfile.SetText` at startup. |
| Godot | Set **runtime_profile** on an effect player to the file path, for example `res://LiberaFx.lfxprofile` (it then counts for every effect of the game). An exported game contains every `.lfxprofile` file of the project, except those in folders with a `.gdignore`. |

A game plays with one profile. If several effects bring one, give them all the same file: the first one counts as long as its effect exists, and another one is not used, which the log says. In Unity, `LiberaFxRuntimeProfile.SetText` goes before the profiles of effects.

### Limits of a Spawnable Group {#group-limits}

Each effect component also has the two safety limits of a Spawnable Group. 0, the default, uses the runtime's own limit, and a value in the platform profile goes first. For the number of instances the runtime's limit is the highest one, so a value can only make it lower. A new value applies to the next play.

| Limit | Unreal and Unity | Godot | Profile |
|---|---|---|---|
| Live instances of one group | **Max Active Per Template** | `max_active_per_template` | `maxActivePerTemplate` |
| Memory of a group's instances | **Memory Budget Bytes Per Template** (bytes) | `memory_budget_bytes_per_template` (bytes) | `memoryPerTemplateKiB` (KiB) |

When a group is at a limit, only the new instance is left out: the effect and the instances that live go on, and new instances appear again when there is room. The engine then logs one warning per effect and kind of limit, with the group's name, the limit and the setting behind it. In the live preview, LIBERA FX shows the same warning with the number of instances left out. The effect's statistics (in Unreal `GetStatistics`, in Unity `Statistics`, in Godot `get_statistics`) list these groups as **Group Limits** (`GroupLimits`, `group_limits`), and count them in `groupInstanceRejects` and `groupMemoryRejects`.

When a group reaches a limit, first check that the group has a **Life Time**, that it is short enough for how often the group is spawned, and that groups inside groups do not multiply (10 × 10 × 10 is 1000 instances).

### Provide the quality tier {#provide-the-quality-tier}

The game passes the tier: 0 to 4 (the slot number), -1 = not provided. LIBERA FX does not read the engine's own quality settings; a game that wants to follow them (for example Unreal's `sg.EffectsQuality` or Unity's quality level) maps them in its own code and passes the result.

| Engine | How the game passes the tier |
|---|---|
| Unreal | `Set Libera Quality Tier` (Blueprint, `ULiberaQualityLibrary`) or the console variable `libera.QualityTier`. |
| Unity | `LiberaFxQuality.Tier = 2;` |
| Godot | `LiberaFxQuality.set_tier(2)`. An effect player's own **quality_tier_override** (0 to 4) overrides it for that player. |

When the game passes nothing, the profile's `defaultTier` is used, then the project's default tier (**Settings ▸ Project ▸ Quality and LOD**, saved into each effect when it compiles), else **High**. Quality Branch, Scalability and the LOD bands all use this tier.

Which renderers draw at each tier and camera distance is set per effect on the [Quality and LOD](quality-lod.md) page.

### Budget (optional) {#budget}

Without budget keys there is no budget (the default): every effect runs. To have the shared effect world keep effects within limits, set any of these; each value is a whole number or `unlimited`, and a key left out is unlimited:

```ini
[limits]
budgetEffects = 200            ; effect instances that may run at once
maxCpuParticles = 20000        ; live CPU particles of all running effects
maxGpuParticles = unlimited    ; GPU particle slots

[budget.Ambient]               ; a budget group (named in the project settings)
effects = 40
cpuParticles = 4000            ; gpuParticles too; a group without numbers is unlimited

[tier.Low.budget.Ambient]      ; per tier
effects = 10

[tier.Cinematic]
budgetEffects = unlimited
```

While a limit is exceeded the least significant effects are hidden or stopped, as each effect's **When over budget** says ([Quality and LOD](quality-lod.md#budget)). The engines pass their game cameras for the distance, also cameras that draw into a texture. The game can override an instance's priority (`libera_spawnable_host_set_budget_priority`) and read its state and the world's use (`libera_spawnable_host_budget`, `libera_effect_world_budget_usage`, and per group `libera_effect_world_budget_groups` / `libera_effect_world_budget_group_usage`). Removing the budget (profile 0) brings every reduced instance back at once. The editor's Statistics card shows what a profile's budget makes of one effect ([Quality and LOD](quality-lod.md#budget)).

### When something does not fit

Particle spawns beyond a system's capacity, and particle events or signals beyond their queues, are **dropped and counted**. The effect keeps running. Each engine logs one warning per effect and kind the first time it happens; see [SDK and runtime reference](engine-integration.md) for the drop-counter APIs. A fluid whose grids would exceed `fluidMemoryMiB` does not start; it is counted the same way.

## Draws nobody sees {#unseen-draws}

Libera leaves culling to the engine, which knows every camera, split-screen view and occluder. In return, each engine
tells Libera whether a renderer card was drawn, and Libera stops preparing what nobody sees:

- A card that was not drawn for **2 frames in a row** is **skipped**: its Render Graph is not evaluated for drawing
  and no instances are written or uploaded. One unseen frame (a camera cut) never skips.
- The **simulation keeps running**: particles spawn, move, die and send events as usual, so the effect is in the right
  state when it is seen again. Slowing the simulation is up to the quality tier and Scalability, not visibility.
- When the card is seen again it is built in that same frame. In Unreal the first frame back can show the card as it was
  last built (up to 8 frames old); from the next frame it is current.
- While skipped, the card is still built **once every 8 frames**, so its bounds follow the particles and the engine can
  tell when they move into view.
- Skipped: CPU and GPU particle Sprite, Model and Metaball cards, CPU ribbons and Direct Draw Sprite and Model cards. A ribbon's
  Trail and its lines go on; only what is drawn of them is not built. Always built: GPU ribbons, Render Texture slot draws, Fluid surfaces and debug draws. A GPU card is only skipped when it has a **Fixed**
  bounds box; without one it covers the world and is always in view.

Each engine has a switch to turn this off while debugging, and lists every card's state (`drawn`, `unseen`,
`skipped (not visible)`, `off (quality/LOD)`); see [SDK and runtime reference](engine-integration.md#unseen-draws).
