---
title: 2D fluids: smoke, fire and water
---

# 2D fluids: smoke, fire and water

> **Audience:** Effect Artists & Designers — simulate 2D grid smoke, ink, fire, and water.

Create smoke, ink, water and fire on a 2D simulation grid. Start with a preset, adjust the source and forces, then preview it through a connected engine.

Fluid2D shares the GPU Particle workspace but simulates grid cells rather than individual particles. Start with a small grid so you can tune the motion before increasing detail.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Make a water or fire effect

1. Open the scope's [Local Field graph](local-field.md#local-field-graph-force-fields) (a fluid belongs to the scope that plays it: the effect root or a Spawnable Group), right-click empty space and choose **Add Node ▸ Fluid 2D**. To move the fluid with the object that plays the effect, add an **Owner Matrix** there too and wire it into the fluid's **Draw Matrix**. Double-click the fluid to open it. Its **Fluid Flow** screen shows five cards from top to bottom: **Grid and domain**, **Source**, **Forces**, **Outputs (Local Field)** and **Display**. Click a card (or **Show settings**) to jump to its settings in the Inspector; the Inspector shows the fluid's settings for as long as its graph is open, wherever you click. The solver's compute passes and resources are under **Solver steps (advanced)**. A Fluid 2D node always simulates a fluid; GPU particles are a separate **GPU Particle** node.
2. Select **Simulation model / preset**. Changing model loads that preset's settings and clears its previous force nodes.
3. Adjust the grid, domain, source and model settings. Start with a small grid. Source coordinates are normalized; radius and depth use simulation-domain distance units.
4. Leave **Output plane: Auto / On / Off** at Auto to use the dedicated renderer. For a continuous root effect, disable **End automatically when idle**. A Spawnable template needs a Spawn Signal and an appropriate **Life Time**.
5. Export the effect as `.lfxp` and play it in the engine. Compiling alone does not run the simulation.

[![Fluid Flow with Grid and domain, Source, Forces, Outputs and Display cards](images/editor/fluid-2d-flow-en.png)](images/editor/fluid-2d-flow-en.png)

[![Inspector with the output and renderer settings](images/editor/fluid-2d-output-en.png)](images/editor/fluid-2d-output-en.png)

| Model | What it simulates | How it is drawn |
| --- | --- | --- |
| Smoke / ink | Smoke or dye carried by a swirling flow | A density plane |
| Side-view water | Water with a free surface in a closed box, seen from the side | Water tint, reflections, foam on the surface edge |
| Top-down shallow water | Water depth and flow on a flat bed, seen from above | A displaced water surface with reflections and foam |
| Fire (fuel / temperature) | Fuel that ignites, heats, cools and leaves smoke | Glow by temperature, plus smoke |

Free-surface water is a grid simulation: splashes are transported water fractions. It does not create detached droplet geometry or a particle liquid solver. Shallow water represents one depth per horizontal cell; it cannot represent overturning waves. There are no authored solid obstacles or terrain bathymetry yet. Fire emission is visualization, distinct from fuel consumption and temperature evolution.

## In the engine

These small test grids (24 × 40 cells) show each model playing in Unity. They are not production scenes.

![Unity side-view water with an active source](images/editor/fluid-2d-unity-free-surface.png)
![Unity top-down shallow water with an active source](images/editor/fluid-2d-unity-shallow-water.png)
![Unity fuel and temperature combustion](images/editor/fluid-2d-unity-combustion.png)
![Unity smoke before simulation](images/editor/fluid-2d-unity-initial.png)
![Unity smoke after simulation](images/editor/fluid-2d-unity-risen.png)

## Outputs, memory and limits

A Fluid 2D node publishes three outputs that other nodes can use:

| Output | Contains |
| --- | --- |
| `ColorOutput` | Display color and opacity, for ordinary Sprite and Ribbon textures. |
| `DyeOutput` | The same color with premultiplied alpha. |
| `FieldOutput` | Raw data: velocity, density (or water depth) and temperature. |

It also provides the **fields** Velocity, Density and Temperature, which GPU particles read by name; see [Drive another GPU particle system](#drive-another-gpu-particle-system).

Higher grid resolutions use more GPU memory per playing instance (about 144 bytes per cell, 9 MiB at 256 × 256). To avoid a hitch the first time a large fluid plays, the game can create the grids while loading and reuse them; see [Preallocate fluid grids](engine-integration.md#preallocate-fluid-grids). The platform profile's `fluidMemoryMiB` caps fluid grid memory; a fluid that does not fit does not start.

**Maximum step** and **substeps** limit the work per frame. If a frame takes too long, the extra time is dropped (and reported) instead of piling up. **Pressure iterations** affect smoke, side-view water and fire. **Vorticity** adds swirl; 0 turns it off.

## Solver steps (advanced)

**Solver steps (advanced)** at the bottom of the Flow is for advanced tuning; the model, source, force and grid settings cover normal smoke, fire and water effects. If you modify it, choose **Use built-in plan** to restore the default simulation.

## Connect outputs to drawing

In the fluid's **Display** settings, choose a draw in the same scope, its texture input and an output, then bind it. Ordinary **Ribbon renderer** textures use `ColorOutput`. A material can also take `DyeOutput` or `FieldOutput` if it is made to read that data.

When a draw uses the fluid's color, the fluid's own plane is hidden automatically (set **Output plane** to On to keep it). Hiding the plane does not stop the simulation.

## Drive another GPU particle system

Try the ready-to-edit [Fluid2D velocity and GPU particle sample](gpu-particles.md#gpu-fluid-velocity).

A **field** is spatial data with a meaning and a unit, such as fluid velocity or density. A Fluid 2D node provides three fields; a GPU Particle node reads them directly. No Flow Map or texture binding is involved.

1. Put the Fluid 2D in a scope's Local Field graph and the GPU Particle in that scope or a scope below it. No graph wire is needed.
2. Open the GPU Particle workspace. In the inspector's **Fields** section, select the Fluid 2D node as **Provider**, select **Velocity (m/s, along the fluid plane)**, **Density / water depth** or **Temperature**, enter a name and click **Add field**.
3. Choose **Outside the area**: **Use the nearest edge value**, **Zero** or **Default value**. This decides what particles outside the fluid domain read.
4. In a kernel, add **Sample Field** and select the field, or write `sampleField("name", @Position)`. **Field Inside** returns whether the position lies inside the provider's area.

```text
@Velocity = sampleField("velocity", @Position);
@Alive = greaterthan(sampleField("density", @Position), .01);
```

Velocity is a Vector3 along the fluid plane; density and temperature are single values. Renaming a field renames its Sample Field nodes, and a field that a kernel still reads cannot be removed.

For a fixed flow texture, use a [Flow Map Field](local-field.md).

To spawn particles only where there is smoke, compare the density at random positions in Spawn. The fluid runs before the particles in the same frame. The fluid and the particles must be in the same scope, and neither may have a flattened (non-invertible) transform.

## Build cell forces

The cell-force editor supports up to eight ordered nodes. Add **Cell position**, **Simulation time**, **Noise** or **Curl Noise**, a **Density / water depth** or **Temperature** field, and math/mask nodes. Select **Input A** and **Input B** from earlier nodes. For noise they mean position and time; disconnected noise inputs use the cell position and simulation time.

Example: Cell position + Simulation time → Curl Noise; Curl Noise × Density → force. Add, Multiply, Sine and Smoothstep work on each cell. Noise has frequency, seed, octaves, roughness and animation speed; Smoothstep uses X and Y as its lower and upper thresholds. The results of the last nodes are added together as the force.

## Push the fluid with World Fields (wind)

Under **World Field forces** in the Inspector, add up to four Fields from this effect's World Field graph by name. Each one pushes every cell: **Force** reads the Field's force, **Pull** reads direction × influence, and **Strength** scales it. A **Collect Libera Fields** Field includes the wind that other effects leave in the air (**Linger** on a Primitive Field), so an explosion nearby keeps blowing the smoke after it ends. The fluid samples the Fields at each cell's centre, in effect space, every step.

Export the whole effect, not the fluid alone, when it uses World forces. The `FluidWind` sample shows a breeze bending rising smoke.

## Let the fluid carry other effects

Turn on the Fluid 2D node's **Write to World Field** and give it tags with **Tags**. A **Collect Libera Fluids** Field that takes those tags reads the fluid's velocity and density, so particles of any effect that add its **Force** to their Velocity ride the flow. The fluid is read back 2 to 3 frames late while a Field collects it. See [Fluids as Fields](fields.md#fluids-as-fields).


## Engine notes

* Lighting and refraction for production water are not available yet.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
