---
title: 3D fluids: smoke, fire and water
---

# 3D fluids: smoke, fire and water

Create volumetric smoke, fire and water on a 3D simulation grid, and connect them to Fields: GPU particles ride the fluid, World Fields push it, and the fluid can itself become a World Field source.

Fluid 3D plays in Unreal, Unity and Godot. The five samples give the same result in all three engines.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Make a smoke, fire or water volume

1. Add a **Fluid 3D** node (GPU group) and open its workspace.
2. Pick a model: **Smoke / ink volume**, **Fuel / temperature fire** or **Grid water**. Changing model loads its preset at the current grid; force nodes and World forces are kept, and Undo restores the previous settings.
3. Set the grid (8 to 256 cells per side, 4,194,304 cells at most; 64³ by default) and the domain box in metres. Start small: 64³ owns about 36 MiB of GPU memory, 128³ about 288 MiB, and a scope's GPU budget is 256 MiB.
4. Adjust the source (normalized position in the box, radius in metres, amount and velocity) and the model values.
5. Connect a **Draw Matrix** to place, rotate and scale the box. Without one, the box sits at the world origin, spanning `[0, size]` on each axis (Y up). Wire **Owner Matrix → Draw Matrix** to move it with the object that plays the effect.
6. Export the whole effect as `.lfxp` and play it in Unreal, Unity or Godot.

| Model | Simulation | Volume renderer |
| --- | --- | --- |
| Smoke / ink | Velocity projection with buoyancy and transported density | Absorbing smoke, lit from above |
| Fuel / temperature fire | Fuel injection, ignition-gated burning, heat release, cooling and smoke | Temperature emission over grey smoke |
| Grid water | Water fraction on the grid with gravity; air cells hold zero pressure | Surface at fraction 0.5 with Fresnel, highlight and foam |

Water is a grid simulation. Splashes are transported water fractions: no detached droplets or particle liquid. For top-down shallow water, [Fluid 2D](fluid-2d.md) is cheaper. The domain has closed walls and no authored obstacles yet.

The volume is drawn by ray marching the box after tonemapping. It does not read scene depth yet, so it draws in front of opaque geometry. **Ray march steps** trades quality for cost.

## Forces

- **Force nodes** (up to eight) are evaluated per cell, as in Fluid 2D, in 3D: Acceleration (X, Y, Z), Noise, Curl noise, Cell position, Time, Density, Temperature, Add, Multiply, Sine and Smoothstep. Value nodes nobody reads add to the acceleration.
- **World Field forces** (up to four) let Fields from this effect's World Field graph push the fluid. **Force** reads the Field's force; **Pull** reads direction × influence. Export the whole effect, not the fluid alone, when it uses World forces.

## Connect to Fields

### GPU particles read the fluid

A GPU Particle node can sample a Fluid 3D through Fields with the provider outputs **Volume velocity** (Vector3, m/s), **Volume density** and **Volume temperature**:

```
@Velocity = sampleField("velocity", @Position);
@Position += @Velocity * dt;
```

Velocity is in effect axes, so particles use it directly. Out-of-bounds policy and Nearest/Linear sampling work as for Fluid 2D fields. A particle program can read the fields of one Fluid 3D.

### The fluid publishes itself to World Fields

Give the Fluid 3D node tags. A **Collect Libera Particles** Field that takes those tags then sees one point per dense coarse cell. The coarse cell size is the node's **Field readback cell**, and the density cut-off is **World Field publish threshold**. Points arrive a few frames late, without slowing the game down. With no tags, or while no Field collects them, this costs nothing.

## Samples

These samples are not files in `Assets/Samples`: ask an [MCP client](mcp-guide.md) to create one (`libera_create_particle_sample`) in the open document.

| Sample | Shows |
| --- | --- |
| Fluid3DSmoke | Rising smoke |
| Fluid3DFire | Burning fuel with temperature emission |
| Fluid3DWater | Grid water filling the box |
| Fluid3DParticles | GPU particles carried by the volume velocity, glowing by density |
| Fluid3DWorldField | A Field pulls the smoke in; the smoke is published as `Libera.Smoke` and seeker particles follow it |

## Limits

- The volume is drawn over the scene after opaque objects and is not hidden behind them. In Unreal it is drawn after tone mapping; in Unity it is a transparent draw for each camera; in Godot it is a compositor effect after the transparent pass.
- Up to 16 GPU programs per scope, Fluid 3D included, within the 256 MiB budget.
- A fluid never goes idle. When the Fluid 3D is in the root graph, turn **End automatically when idle** off and end the effect yourself, with Natural End or Stop. The samples already do this.
- No scene-depth occlusion, obstacles or droplets yet.
