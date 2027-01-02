# Smoke with the shape of a Field (#528)

**Status:** written 2027-01-02, not yet played in the engines. The user sees it in `docs/site/fluid.md`, section "The shape of a Field".

## What is wanted

A cloud, a mist in a valley, or smoke that starts as a letter: the shape is known, and only a part of these must move. So there are two things: a Field gives the density, and a smoke can stand still.

## The form

- **Filled by** is a pin of Fluid 3D with a name behind it, exactly as **Pushed by**. It takes one Field of any kind but a fluid. Several shapes are one SDF Field or a Composite.
- The density of a cell is **Density inside the shape** times the density of the Field at the centre of the cell. For every Field but a fluid that is its influence, 0 to 1. So the **Radius** of an SDF Field is the soft edge, and the fluid has no second setting for it.
- **Noise at the edge** takes density away where the Field is between 0 and 1. Where it is 1 nothing is missing, and where it is 0 nothing comes, so the shape never grows.
- A smoke that moves reads the Field once, before its first step, in the first list that has the words of the Fields. Then it is a smoke like any other.
- **Stands still** leaves out the steps. The list has three dispatches (Fill, Output, the copy into the volume textures), and the engine makes it again only when the shape changes.

Smoke only. Fire would need fuel and heat from one number, and water has its own start (`initialWaterLevel`).

## When the shape has changed

Core says it (`fluid3DNeedsStep`): a number over the words that the GPU reads (`world_field::stampOf`) and over the placement of the box. In it are the Field, the Fields behind a Composite, and the placement of the effect. Not in it are other Fields, the places of the data, and the clock, unless a Procedural Field moves with it.
Particles, a Simulation, a Gather and Carry have no number: they are another Field in every frame, so the smoke is made again in every frame. That is right, and it costs what it costs.

The engine asks before it hands over words, step or light. When nothing changed it does nothing but draw.

## What it does not do

- A smoke that stands still is no Field: who wants to read it reads the Field that fills it. The compiler says so.
- It has the memory of a smoke that moves (144 bytes a cell). The pool gives all grids at once; a smaller set for it is a change of the pool, not of this page.
- An effect that moves makes its shape again in every frame, as the Fields are in effect space and the noise in the box: one dispatch over the cells, not a simulation.
- Detail finer than a cell, made while drawing, is open. Recommended: wait for a picture that needs it, because it costs in every step of the ray and in every pixel.
- A 3D texture from a file (#137) is another way in; it would stand behind a Field as well, and then fill a smoke without a change here.

## Tests

`liberafx_fluid3d_fill_tests` (the shader's text: density, edge, noise), `liberafx_world_field_stamp_tests`, `liberafx_gpu_work_fluid_tests` (the lists), `--world-field` (pin, name, refusals), and the question `fluid_filled` to the three engines.
