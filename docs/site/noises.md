---
title: All kinds of noise
---

[Home](index.md) · [Procedural resources](procedural-resources.md) · [Draw a flame with nodes](flame-picture.md)

# All kinds of noise

> **For:** effect artists who look for a noise that fits. Every kind of the **Noise** card is here with its picture, what it is good for and which values it gives.

You do not need noise textures from anywhere else: add **Noise** to a Procedural Texture or Material and choose the kind from its list of pictures. How to set it up is in [Make a noise](procedural-resources.md#noise).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Read the pictures {#read}

- Black is 0 and white is 1. **Values** says between which numbers nearly all of the picture lies. You need them when you set the keys of a **Curve** or a **Color Ramp**.
- Every picture is one tile. Its left edge meets its right edge, and its top meets its bottom, so it can scroll without a seam.
- The runtime drew them with the same code that your effect uses. **Scale** is 3 for Gabor and the layered kinds, 9 for White, 64 for Blue and 4 for the others.

## One value for each place {#basic}

| Picture | Kind, and what it is for | Values |
| --- | --- | --- |
| ![White](images/editor/noise-kind-white.png){: width="192"} | <a id="white"></a>**White**<br>A new random value in each cell, with no smoothing.<br>For: Pixel blocks, broken screens, a different value for each tile of a grid. | 0 to 1, every value equally often |
| ![Value](images/editor/noise-kind-value.png){: width="192"} | <a id="value"></a>**Value**<br>Random values at the corners of the cells, blended smoothly. Soft and a little blocky.<br>For: Cheap, soft spots: uneven brightness, slow flicker. | 0 to 1, middle 0.5 |
| ![Perlin](images/editor/noise-kind-perlin.png){: width="192"} | <a id="perlin"></a>**Perlin**<br>Smooth hills and valleys of one size.<br>For: The map of **Displace**, soft smoke, swaying. | 0.2 to 0.8, middle 0.5 |
| ![Simplex](images/editor/noise-kind-simplex.png){: width="192"} | <a id="simplex"></a>**Simplex**<br>Like Perlin, with less of a grid to be seen.<br>For: The same as Perlin, where straight rows would show. | 0.1 to 0.9, middle 0.5 |
| ![Blue](images/editor/noise-kind-blue.png){: width="192"} | <a id="blue"></a>**Blue**<br>Even grain with no clumps. It is a bundled picture of 64 × 64 grains.<br>For: Dissolves and soft transparency without visible spots. | 0 to 1, every value equally often |

## Cells {#cells}

These kinds place one random point in each cell and measure from there. The node also has the outputs **Cell value**, **Center** and **Cell UV**, so a whole cell can light up or turn at once.

| Picture | Kind, and what it is for | Values |
| --- | --- | --- |
| ![Worley F1](images/editor/noise-kind-worleyF1.png){: width="192"} | <a id="worleyF1"></a>**Worley F1**<br>The distance to the nearest point: dark dots that grow into cells.<br>For: Bubbles, scales, torn edges of a flame. | 0 at the points, up to 0.85 |
| ![Worley F2](images/editor/noise-kind-worleyF2.png){: width="192"} | <a id="worleyF2"></a>**Worley F2**<br>The distance to the second nearest point.<br>For: Crystals, folded cloth, hard facets. | 0.25 to 0.8 |
| ![Worley F2 − F1](images/editor/noise-kind-worleyF2MinusF1.png){: width="192"} | <a id="worleyF2MinusF1"></a>**Worley F2 − F1**<br>The second distance minus the first: dark lines between bright cells.<br>For: Cobbles, dried mud, a web of light when you invert it. | 0 between the cells, up to 0.75 |
| ![Voronoi cells](images/editor/noise-kind-voronoiCells.png){: width="192"} | <a id="voronoiCells"></a>**Voronoi cells**<br>One random value for the whole of each cell.<br>For: Shards, mosaics, pieces that vanish one after the other. | 0 to 1, every value equally often |
| ![Voronoi borders](images/editor/noise-kind-voronoiBorders.png){: width="192"} | <a id="voronoiBorders"></a>**Voronoi borders**<br>The exact distance to the border of the cell. The lines are equally wide everywhere.<br>For: Cracks, glass that breaks, glowing seams in rock. | 0 at the border, up to 0.9 |

**Distance** changes how the Worley kinds measure:

| Euclidean | Manhattan | Chebyshev |
| --- | --- | --- |
| ![Round cells](images/editor/noise-kind-worleyF1.png){: width="192"} | ![Cells with diamond shapes](images/editor/noise-value-manhattan.png){: width="192"} | ![Cells with square shapes](images/editor/noise-value-chebyshev.png){: width="192"} |

## Layers {#layers}

These kinds put several layers of Perlin on top of each other. Each layer is finer and weaker than the one before.

| Picture | Kind, and what it is for | Values |
| --- | --- | --- |
| ![fBm](images/editor/noise-kind-fbm.png){: width="192"} | <a id="fbm"></a>**fBm**<br>Several layers of Perlin, each finer and weaker.<br>For: Clouds, smoke, fire, dirt. The kind to try first. | 0.05 to 0.95, middle 0.5 |
| ![Turbulence](images/editor/noise-kind-turbulence.png){: width="192"} | <a id="turbulence"></a>**Turbulence**<br>Layers of Perlin folded at the middle: billows with dark creases.<br>For: Thick smoke, explosions, marble. | 0.1 to 0.8, dark in the creases |
| ![Ridged](images/editor/noise-kind-ridged.png){: width="192"} | <a id="ridged"></a>**Ridged**<br>Layers with sharp bright ridges.<br>For: Energy, lightning, veins, mountains. | 0.05 to 0.95, bright on the ridges |

**Octaves** is the number of layers. Each one costs one more Perlin, and layers finer than a pixel change nothing; the card tells you when that happens. **Gain** says how strong each next layer is: small is soft, large is rough.

| 1 octave | 3 octaves | 7 octaves |
| --- | --- | --- |
| ![Only large, smooth shapes](images/editor/noise-value-octaves-1.png){: width="192"} | ![Large shapes with some detail](images/editor/noise-value-octaves-3.png){: width="192"} | ![Large shapes with fine detail](images/editor/noise-value-octaves-7.png){: width="192"} |

## Waves {#waves}

| Picture | Kind, and what it is for | Values |
| --- | --- | --- |
| ![Gabor](images/editor/noise-kind-gabor.png){: width="192"} | <a id="gabor"></a>**Gabor**<br>Waves in a direction that you choose with **Angle**. **Spread** 0 makes them parallel. The heaviest kind.<br>For: Cloth, brushed metal, ripples on water, hair. | 0.15 to 0.85, middle 0.5 |

## Stretch any kind {#stretch}

Turn on **Stretch** to give another number of cells upwards. This is fBm with 2 cells across and 12 up: streaks for wind, a trail or falling water. It still tiles.

![Long horizontal streaks](images/editor/noise-value-stretch.png){: width="192"}

## Curl Noise: a direction {#curl}

**Curl Noise** is a card of its own. It gives a direction in red and green instead of a brightness, and 0.5 means no movement. The flow never gathers anywhere, so what it moves does not clump. Connect it to **Map** of **Displace**.

![Soft areas in red, green and yellow](images/editor/noise-curl.png){: width="192"}

## Presets {#presets}

**Presets…** on the card sets the values for a use. Warped clouds, Wisps and Stone also put a few nodes around the noise; you can open and change them.

| Picture | Preset |
| --- | --- |
| ![Clouds](images/editor/noise-preset-clouds.png){: width="192"} | **Clouds**<br>fBm with six layers. No further nodes. |
| ![Warped clouds](images/editor/noise-preset-warpedClouds.png){: width="192"} | **Warped clouds**<br>Clouds that a flow pulls out of shape. The nearest to real smoke and flames. |
| ![Billow](images/editor/noise-preset-billow.png){: width="192"} | **Billow**<br>Turbulence with five layers: the round heads of thick smoke. |
| ![Wisps](images/editor/noise-preset-wisps.png){: width="192"} | **Wisps**<br>Thin, stretched ridges that a flow bends: threads of smoke or magic. |
| ![Ridges](images/editor/noise-preset-ridges.png){: width="192"} | **Ridges**<br>Ridged with six layers: energy and veins. |
| ![Stone](images/editor/noise-preset-stone.png){: width="192"} | **Stone**<br>Voronoi borders, bent and dirty: cracked rock. |
| ![Cells](images/editor/noise-preset-cells.png){: width="192"} | **Cells**<br>Worley F1 with five cells across. |

## Cost {#cost}

A noise in a Procedural Material is computed for each pixel that is drawn. White, Value, Perlin and Simplex are light. The cell kinds look at nine cells and more, the layered kinds cost one Perlin for each octave, and Gabor adds up to 36 waves. When the noise does not change its shape, [put it in a Procedural Texture](procedural-resources.md#bake-what-does-not-change): it is computed once, and the material only reads it.

## Next steps

- [Draw a flame with nodes](flame-picture.md), to see fBm, Worley F1 and Displace work together.
- [Procedural resources](procedural-resources.md#noise), for scroll, seed and saving a noise as PNG.
