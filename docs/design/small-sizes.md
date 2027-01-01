# Small sizes of a baked texture (#542)

**Decided on 2027-01-01, not built** (see Decisions). A Procedural Texture is baked in one size. When a sprite is much smaller than its texture, each pixel reads one place out of many,
and thin shapes glitter while the sprite moves. This is true for every baked texture, not only for snow.

**The way:** smaller copies (mip levels) as a setting of the texture that is off by default. Existing effects then keep their picture, and only a texture that asks for
copies pays for them. It needs code in all three plugins.

## The ways, at 8, 16, 32 and 48 pixels

Three crystals from textures of 256 x 256, each pixel enlarged five times. The trial ran in Python, not in an engine.

![Three snow crystals at four small sizes: one size, a second texture, mip levels, a soft dot, and the exact picture](../images/small-sizes-ways.png)

**Glitter** is how much the total light of a flake varies while it drifts by parts of a pixel. **Error** is the mean distance from the exact picture, 0 to 255.

| Way | Glitter at 8 px | 16 | 32 | 48 | Error at 8 px | 16 | 32 | 48 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Nothing | 17.5 % | 7.2 % | 3.2 % | 1.8 % | 15.8 | 12.6 | 10.9 | 9.3 |
| A second texture, 64 x 64 | 12.4 % | 4.9 % | 1.4 % | 0.7 % | 13.9 | 10.4 | 7.6 | 5.9 |
| **Mip levels** | 1.8 % | 1.4 % | 0.7 % | 0.5 % | 8.2 | 7.5 | 6.1 | 5.4 |
| A soft dot | 0.2 % | 0.0 % | 0.0 % | 0.0 % | 13.1 | 19.5 | 25.0 | 27.5 |

- A second texture helps from 32 pixels up. At 8 pixels it glitters nearly as much as today.
- With mip levels flakes of 8 pixels are darker than the exact picture, because the light is calculated from an averaged slope.
- A soft dot is right only where nobody can see a shape.

## What it costs

| | Memory for 256 x 256 | For 512 x 512 | At each bake | At each read |
| --- | --- | --- | --- | --- |
| Nothing | 512 KiB | 2 MiB | | |
| A second texture, a quarter of the side | + 32 KiB | + 128 KiB | A second bake of 1/16 of the pixels | A second read, and a second texture slot |
| Mip levels | + 171 KiB | + 683 KiB | 1/3 more pixels, each a mean of four | One read that blends two levels |

The memory is calculated. **The time was not measured**, because no engine ran. A texture that moves is baked again and again, and its copies would be made each time.

## What would change in the samples if every texture had copies

A trial with the portable evaluator drew the 88 materials in 54 samples that read a Procedural Texture, as flat squares at one moment. The other 51 samples have no such material.
It chose the level in the two ways described below. Numbers are the mean distance, 0 to 255.

| Size | Error today | Error, level from the sprite | Error, level from the place that is read | Mean change of the picture (from the place) | Largest change |
| --- | --- | --- | --- | --- | --- |
| 16 px | 1.85 | 1.39 | 0.95 | 1.81 | 18.2 |
| 32 px | 0.91 | 0.91 | 0.56 | 0.98 | 14.7 |
| 48 px | 0.60 | 0.81 | 0.56 | 0.89 | 10.5 |
| 64 px | 0.42 | 0.46 | 0.23 | 0.41 | 9.4 |
| 128 px | 0.16 | 0.24 | 0.13 | 0.19 | 6.9 |
| 256 px | 0.08 | 0.12 | 0.07 | 0.07 | 4.4 |

- Most samples have soft textures and would hardly change. The largest changes are in `DirectTornado`, `WeatherSnow` (Cover material), `DirectDomeBurst`, `ToonFlame` and `FireBreath`.
- **Not every change is better.** At 48 pixels most materials get a little softer than the exact picture, and the streaks of `DirectTornado` are further from it at 32 and 128 pixels.
- So copies for all textures would change finished effects for little gain. This is why the setting is off by default.

## Why mip levels alone change nothing

Every material reads its textures at level 0, in shader text that all engines share (`pixel-texture.lsl`). The read is inside the loop over the steps, and there a pixel shader may
not ask how a value changes to the next pixel. `EvaluatePixel` asks once for the UV, before the loop. That leaves two ways:

| Level from | Good | Bad |
| --- | --- | --- |
| **The UV of the sprite, plus a constant that the converter writes for each read** (recommended) | One line in the shared text, no new input. Exact for a place that is only moved, turned or scaled, as in the crystals | Wrong for polar and strongly bent places. The author leaves the setting off there |
| The place that is read | Right for bent places too | Not allowed inside the loop. It would need another form of the interpreter |

The constant can go into the second value of the slot input of Texture Sample, which is 0 in every package today. 0 keeps level 0, so old packages draw as before.

## What each part would need

Line counts are estimates from reading the code.

| Part | Change | Lines |
| --- | --- | --- |
| Core, shared text | `PixelTexture` gets a level, calculated from `slope` and the constant. The generated shaders of all engines follow | 10 |
| Core | A flag in the texture's definition, the number of levels, one third more in `textureMemoryProblem`, the same level in the portable evaluator | 40 |
| Editor and converter | The setting, its text, the constant for each read, the memory shown to the author, copies in the preview | 80 |
| Unreal, `LiberaProceduralGpu.cpp` | `bAutoGenerateMips = true` before `InitCustomFormat`; the bake writes level 0 through a UAV of that level; after the last band `FGenerateMips::Execute` in a graph of its own; a sampler that blends levels | 10 |
| Unity, `LiberaFxProceduralResources.cs` | `useMipMap = true, autoGenerateMips = false`; after the last band `GenerateMips()`; `sampler_trilinear_repeat` for the read | 6 |
| Godot, `LiberaFxGodotProceduralGpu.cpp` | `set_mipmaps`; a view of each level with `texture_create_shared_from_slice`; a small compute program that averages four pixels, run once a level after the last band; `filter_linear_mipmap` for the read | 70 |

**Godot has no call that makes the copies** of a texture of the RenderingDevice (checked in the interface of 4.8 beta 4). Unity and Unreal have one.
The averaging program could also be shared text of Core and serve all three engines. Then all engines make the same bits, and Unity and Unreal need about 30 lines each instead.

## To watch

- Several crystals in one texture run into each other in the smallest copies. The margin of a crystal is about 8 pixels of 256, so copies are clean down to about 32 pixels a crystal.
  Below that the copies need a wider margin, or a last level that the converter sets.
- A bake that reads another baked texture, a vertex stage and a compute shader have no next pixel. They keep level 0.
- Numbers that are not colours, such as the time when a place froze, are averaged too. At an edge that gives a moment in between.
- Texture assets of the user are read at level 0 as well, even when the engine has made copies of them. The same setting could serve them later.

## Decisions

Taken by the coordinator on 2027-01-01, by recommendation. The user can still change them.

| Question | Decision |
| --- | --- |
| Which way, and for all textures? | **Decided:** mip levels, as a setting of the texture that is off by default |
| Who makes the copies? | **Decided:** one shared compute program of Core, so that all engines have the same bits |
| When? | After F2 and F3 are in all three engines, because it touches the plugins |
| What comes first? | Measure the time on the graphics card, and count the plugin lines again on the plugins of that day |
| Near flakes smaller than about 32 pixels fade into a soft dot? | **Part of the snow sample** (by recommendation, 2027-01-01; the user agreed to the sample, not to this detail); judged on its picture |
