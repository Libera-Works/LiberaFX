---
title: 3D fluids: smoke, fire and water
---

# 3D fluids: smoke, fire and water

> **Audience:** Effect Artists & Designers — simulate volumetric 3D smoke, fire, and water connected to Fields.

Create volumetric smoke, fire and water on a 3D simulation grid, and connect them to Fields: GPU particles ride the fluid, World Fields push it, and the fluid can itself become a World Field source.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Make a smoke, fire or water volume

1. Open the scope's [Local Field graph](local-field.md#local-field-graph-force-fields), right-click empty space, choose **Add Node ▸ Fluid 3D**, and double-click it to open its workspace. A fluid belongs to the scope that plays it (the effect root or a Spawnable Group); it cannot be placed in the Effect Graph.
2. Pick a model: **Smoke / ink volume**, **Fuel / temperature fire** or **Grid water (fraction, free surface)**. Changing model loads its preset at the current grid; force nodes and World forces are kept.
3. Set the grid (8 to 256 cells per side; 64³ by default) and the domain box in metres. Start with a small grid such as 64³; larger grids such as 128³ exceed the per-scope GPU memory limit.
4. Adjust the source (normalized position in the box, radius in metres, amount and velocity) and the model values.
5. Connect a **Draw Matrix** to place, rotate and scale the box: add an **Owner Matrix** or a **Transform** in the same Local Field graph and wire it in. Without one, the box sits at the world origin, spanning `[0, size]` on each axis (Y up). Wire **Owner Matrix → Draw Matrix** to move it with the object that plays the effect.
6. Export the whole effect as `.lfxp` and play it in your engine.

| Model | Simulation | Volume renderer |
| --- | --- | --- |
| Smoke / ink | Velocity projection with buoyancy and transported density | Absorbing smoke, lit from above |
| Fuel / temperature fire | Fuel injection, ignition-gated burning, heat release, cooling and smoke | Temperature emission over grey smoke |
| Grid water | Water fraction on the grid with gravity; air cells hold zero pressure | Surface at fraction 0.5 with Fresnel, highlight and foam |

Water is a grid simulation. Splashes are transported water fractions: no detached droplets or particle liquid. For top-down shallow water, [Fluid 2D](fluid-2d.md) is cheaper. The domain has closed walls and no authored obstacles yet.

The volume is drawn by ray marching the box. It does not read scene depth yet, so it draws in front of opaque geometry. **Ray march steps** (8 to 512) trades quality for cost. The simulation runs in buffers; at the end of each frame its result is copied into two half-precision 3D textures (velocity and density; temperature, smoke and water fraction), and the ray march reads them with hardware trilinear filtering. GPU Particles that read the fluid still read the simulation's buffer, so they match CPU particles.

## Forces

- **Force nodes** (up to eight) are evaluated per cell, as in Fluid 2D, in 3D: Acceleration (X, Y, Z), Noise, Curl noise, Cell position, Time, Density, Temperature, Add, Multiply, Sine and Smoothstep. Value nodes nobody reads add to the acceleration.
- **World Field forces** (up to four, added with **Add World force**) let Fields from this effect's World Field graph push the fluid. Pick the **Field name** and the **Output**: **Force** reads the Field's force; **Pull** reads direction × influence. Export the whole effect, not the fluid alone, when it uses World forces.

## Connect to Fields

![Fluid 3D architecture: 3D domain grid, forces, ray march volume, and Local/World Field outputs](images/diagrams/fluid-3d-architecture.png)

### GPU particles read the fluid

A GPU Particle node can sample a Fluid 3D through Fields with the provider outputs **Volume velocity** (Vector3, m/s), **Volume density** and **Volume temperature**:

```
@Velocity = sampleField("velocity", @Position);
@Position += @Velocity * dt;
```

Velocity is in effect axes, so particles use it directly. Out-of-bounds policy and Nearest/Linear sampling work as for Fluid 2D fields. A particle program can read the fields of one Fluid 3D.

### The fluid publishes itself to World Fields

Turn on the Fluid 3D node's **Write to World Field** and give it tags. A **Collect Libera Particles** Field that takes those tags then sees one point per dense coarse cell. The coarse cell size is the node's **Field readback cell** (0.5 m by default), and the density cut-off is **World Field publish threshold (density)**. To collect the fluid in the same effect, turn off the collector's **Exclude this effect** (on by default). Points arrive a few frames late, without slowing the game down. While Write to World Field is off, or no Field collects the fluid, this costs nothing.

### The fluid carries other effects (Collect Libera Fluids)

With the same tags, a **Collect Libera Fluids** Field reads the fluid's velocity and density instead of points: particles of any effect that add its **Force** to their Velocity ride the flow. The fluid is read back 2 to 3 frames late while a Field collects it. See [Fluids as Fields](fields.md#fluids-as-fields) and the sample `FieldFluidCarry`.

## Samples

These samples are not files in `Assets/Samples`: ask AI Chat or an [MCP client](mcp-guide.md) to add one to the open document.

| Sample | Shows |
| --- | --- |
| Fluid3DSmoke | Rising smoke |
| Fluid3DFire | Burning fuel with temperature emission |
| Fluid3DWater | Grid water filling the box |
| Fluid3DParticles | GPU particles carried by the volume velocity, glowing by density |
| Fluid3DWorldField | A Field pulls the smoke in; the smoke is published as `Libera.Smoke` and seeker particles follow it |

## Avoid a hitch on the first play

Each playing volume owns its grids (about 144 bytes per cell: 36 MiB at 64³). The game can create them while loading and reuse them between plays; see [Preallocate fluid grids](engine-integration.md#preallocate-fluid-grids). The platform profile's `fluidMemoryMiB` caps fluid grid memory; a volume that does not fit does not start, and the rest of the effect keeps playing.

## Limits

- The volume is drawn over the scene after opaque objects and is not hidden behind them.
- Up to 16 GPU programs per scope, Fluid 3D included.
- A fluid never goes idle. When the Fluid 3D is in the root graph, turn **End automatically when idle** off and end the effect yourself, with Natural End or Stop. The samples already do this.
- No scene-depth occlusion, obstacles or droplets yet.
