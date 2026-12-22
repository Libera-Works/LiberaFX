# Fluid grid preallocation and pooling (#123)

Status: decided and implemented 2026-12-11 (Unreal, Godot, Unity). Related: `fluid-3d.md`, `scalability.md` (#109), render targets (#112).

## Problem

Fluid 2D and Fluid 3D allocate their grids (and, for Fluid 2D, the output textures) the first time an effect plays. A large grid then costs a frame or more: GPU memory allocation, clearing, and on some engines shader and pipeline creation. Render targets (#112) solved the same problem by letting the game register one texture per view at startup; fluids are different: each effect instance owns its grids, and the effect decides their size.

## Decisions

| Question | Decision |
| --- | --- |
| Unit of prewarm | **Per package.** Every Fluid 2D and Fluid 3D program of the package (root scope and every template) is one grid set; the game passes how many copies to keep ready (default 1). No new package keys: the sizes come from the settings the GPU manifest already carries (`fluidPrograms[].settings`, `fluid3DPrograms[].settings`). |
| Pool key | `(kind, width, height, depth)` (`FluidGridKey`, depth 1 for Fluid 2D). Any two fluids with the same key share sets, across packages. |
| Grid set | The per-instance resources whose size follows the grid: Fluid 2D seven float4 grids + the dye, field and colour outputs; Fluid 3D seven float4 grids + the two-float4 Published grid. Small per-instance buffers (nodes, constants, World Field words, readback rings, uniform sets) stay per instance. |
| Size | Nominal 144 bytes per cell for both kinds (`fluidGridBytes`), the same rule as the scope budgets. |
| Lifetime | Play takes a set (reuse first), Stop returns it (after the engine's deferred retirement), the set stays idle for the next play. Idle sets live until the game calls Trim, the idle limit, or the cap needs room. |
| Cap | The platform profile's `fluidMemoryMiB` (tier-aware like the other limits) bounds live + idle bytes. No key = unlimited (today's behaviour). |
| Idle limit | Idle bytes never exceed 256 MiB (default) or the cap; the oldest idle sets go first. Keeps editor sessions that try many sizes bounded. |
| Over the cap | 1) reuse an idle set of the same key; 2) destroy idle sets of other keys, oldest first; 3) if it still does not fit, the fluid does **not** run: the request is dropped and counted (one warning), the rest of the effect keeps running. Same rule as #109 "Over the limit". No waiting, no automatic smaller grid (a smaller grid changes the look; authors use the Scalability node for resolution instead). |
| Prewarm and the cap | Prewarm never evicts and stops at the cap or the idle limit; it returns how many sets of each key are ready. |
| Pipelines | Prewarm also warms the fluid shaders: Unreal creates the compute pipeline states of the fluid kernels (the volume / surface draw pipelines depend on each view's target format and are not prewarmed); Godot compiles one shared set of Fluid 2D / Fluid 3D shaders and pipelines that every fluid reuses (before, each fluid compiled its own); Unity loads and validates the compute shaders (kernels are compiled at import). |
| Where the logic lives | The grids are engine resources in all three engines, so the shared rules are the header-only `Core/include/liberafx/engine/Fields/LbFluidGridPool.h` (key, bytes, `FluidGridPool<Grid>` with engine allocate/destroy callbacks), used by Unreal and Godot; Unity mirrors it in C# (as it mirrors `LbFluid2D.h` / `LbFluid3D.h`). No C ABI is needed. |
| Pool scope | One pool per process (per GPU device) per engine. |

## Rules of `FluidGridPool`

- `acquire(key)`: Reused (newest idle set of the key), Allocated, Dropped (cap) or Failed (the engine could not allocate).
- `release(key, grid)`: the set becomes idle; then idle sets are destroyed oldest first while idle > idle limit or live + idle > cap.
- `prewarm(key, count)`: allocates idle sets until `count` of the key are idle, within the cap and the idle limit.
- `setCapacity`, `setIdleLimit`, `trim`, `forget` (a live set destroyed instead of returned).
- Counters (`FluidGridPoolStatistics`): allocations, reuses, drops, evictions, live / idle counts and bytes. The engine tests read them to check that prewarm then play allocates nothing.

A reused set is cleared before use, exactly like a new one, so a pooled fluid starts from the same state as a fresh one.

## Engine API

| Engine | Prewarm | Trim / statistics | Cap |
| --- | --- | --- | --- |
| Unreal | `ULiberaFluidPoolLibrary::PrewarmFluids(Package, Copies)` (Blueprint); engine-level `LiberaPrewarmFluidGrids` (`LiberaGpuFluidPool.h`) | `TrimFluidPool()`, `GetFluidPoolStatistics()`; `LiberaSetFluidPoolCapacity` | profile `fluidMemoryMiB` (a profile without the key keeps the game's capacity) |
| Godot | `LiberaFxFluidPool.prewarm(package_bytes, copies)` (the player takes bytes) | `LiberaFxFluidPool.trim()`, `LiberaFxFluidPool.statistics()`; `set_capacity_mib` | `runtime_profile` `fluidMemoryMiB`, applied by `play_package` |
| Unity | `LiberaFxFluidPool.Prewarm(LiberaFxSpawnableAsset, copies)` | `LiberaFxFluidPool.Trim()`, `LiberaFxFluidPool.Statistics` | Runtime Profile `fluidMemoryMiB` |

Unreal's `TrimFluidPool` frees only sets already returned (Stop returns on the render thread; flush rendering commands first if Trim must include them).

Call prewarm during loading (level load, game start) for the packages that contain fluids; call trim when a level unloads.

## Not covered

- Fluid Field coarse grids and World Field readback rings (small, per instance).
- Render-thread allocation of the per-instance small buffers listed above.
- A dropped fluid that another program reads (a generated texture or GPU particles sampling its Field) still fails that consumer as before; only fluids nobody reads are skipped cleanly. Authors keep such pairs within the cap.
- Unity reads the capacity at the profile's default tier (High when none).
- Godot: a pooled RID outlives its fluid; a GPU particle consumer must stop with its producer's scope (it does).
- Godot and Unity first-frame costs that are not grids or pipelines (for example Unity instantiates its compute shader per fluid).

## Tests

- Native: `liberafx_fluid_grid_pool_tests` (keys and bytes, prewarm then play, cap eviction and drops, idle limit, failures).
- Engines: prewarm a fluid package, then play it and check through the pool statistics that no grid was allocated (reuses grew), and that stop returns the set.
