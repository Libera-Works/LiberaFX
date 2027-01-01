# Snow crystals that grow by calculation (#542)

**Built (2027-01-01): Repeat, Last Picture and the run of the steps; the two groups; the sample `SnowCrystals`; the near flakes of `WeatherSnow`.** The pictures below come from the trial outside the product. The design keeps the decision of 2026-12-30: a Procedural Texture can **repeat** its graph and
read its **Last Picture**, the crystal is a ready-made group, and there is no node that only makes snow. New is **where the steps run: at export**.
Then no plugin has to change. Core got one function, which only the converter and the editor call.

## What the author sees

| Part | Meaning |
| --- | --- |
| Setting **Repeat** on the Result of a Procedural Texture | Off, or a number of steps. With it come the slots **Start** (the picture before the first step) and **Next** (one step) |
| New node **Last Picture** | Reads one cell of the step before: this cell, or one so many cells beside it. Setting **Mirror**: *None* or *Six-fold*, where a twelfth is calculated and the rest is its mirror image |
| Group **Snow Crystal** | Made of these and of existing nodes. Pins: **Seed**, **Kind** (*Mixed*, *Plates*, *Stars*, *Ferns*), **Changes of weather**, **Crystals** (how many stand side by side in the texture) |
| Group **Snow Crystal Look** | For a Procedural Material: one Texture Sample, light and colour. Pins: **Growth** (0 to 1), **Light direction**, **Colour**, **Fresh ice** (how bright the growing edge is) |

After the last step the ordinary graph of the texture goes on from Last Picture, once: here it makes the slope and the shape. Each node keeps its own instructions.

**The simplest effect:** a Spawn Rate, a Sprite Renderer, a Procedural Material with *Snow Crystal Look*, and a Procedural Texture with *Snow Crystal* on its slot.
**Growth** gets the particle's age through a Curve. Without that wire the crystals are complete.

## The rule

The published model of Gravner and Griffeath (2008) on a hexagonal lattice: vapour spreads, freezes at the rim, and a cell becomes ice when it has enough water.
All six arms have the same weather, so they are equal. The weather changes while the crystal grows, and that makes its shape.

The seed chooses three to five spells out of five climates (plate, broad branches, leaves, star, fern) and moves their numbers a little.
Two limits came from looking at the pictures: only **one** broad spell for each crystal, because two of them look like a flower, and a small first plate, because a large one looks like a button.

## What makes each flake different

- **The shape:** the seed of the texture and the number of the crystal in it. The same seed gives the same crystal.
- **The particle:** its Particle Seed chooses one of the crystals, the turn and the mirror image. Size, tilt and growth are its own as well.

So two flakes can have the same shape in another position. A shape of its own for every particle would need a calculation for every particle, which costs seconds each.
Recommended: 4 crystals for `WeatherSnow`, 16 for a close-up.

## Growth

The texture keeps **when** each place froze. The material shows what is older than **Growth**, so any moment can be shown, forwards, backwards or held, with the same single read.
The time is counted by the reach of the tips, so a crystal gets larger evenly.

| Channel | Holds |
| --- | --- |
| Red | When the place froze, 0 to 1. It goes on for four cells past the edge, so that a blended read is right there |
| Green, blue | The slope of the ice, for a light that stays in its place while the flake turns |
| Alpha | 0 outside, 0.5 to 1 on the ice: shape and thickness |

Melting is not part of this proposal. It is a second rule with the same nodes, not growth backwards.

## How it reaches an engine without plugin code

The converter runs the steps and writes the last picture into the program of the texture as held curves. Blue noise is stored in this way today, as 4,096 samples.
The engine then bakes the texture with operations that it has. An engine never sees Repeat or Last Picture.

| | One crystal | 4 | 16 | Limit |
| --- | --- | --- | --- | --- |
| Rows of the program, two numbers of up to 16 bits for each of 3,721 cells | 1,861 | 7,444 | 29,776 | 65,536 |
| Size in the package | 30 KB | 119 KB | 476 KB | |
| Baked texture, 256 x 256 a crystal, 16 bits a channel | 512 KiB | 2 MiB | 8 MiB | |

**The price of this way:**

- A pattern without mirrors is limited. One number a cell at 256 x 256 needs 16,384 rows (and two curves, since one holds 65,535 samples), so three numbers are the most.
- The seed is fixed at export. An effect cannot get new crystals while the game runs.
- The first export takes time (see Cost). The result is kept, so only a change of the steps calculates again.

Steps on the graphics card, at import or while the effect runs, stay possible later with the same nodes. **They need code in all three plugins.**

### As built

- **Last Picture** has the number 1062 in `Editor/Assets/Vm/Operations.json`, marked `atExport`: Core and the converter know it, the shaders do not. A package
  that contains it is refused.
- `libera_procedural_pixel_repeat` runs the steps (`LbPixelRepeat.inl`). It reads the program once and works on blocks of 256 cells. What does not depend on the
  last picture is calculated once, channels that nobody reads are left out, and a block sleeps while it and its neighbours stay the same. The run ends when
  nothing changes. **The bits are those of the interpreter**; `PixelRepeatTests.cpp` compares them.
- `Converter/Cpu/PictureRepeats.cs` calls it. Several pictures of a texture, and several textures of an effect, run side by side.
- **Where results are kept:** in memory (up to 64 MiB, the last used), and in `LiberaFx/RepeatedPictures` of the application data (the last 512), which the editor and the
  command line share. The name is a hash of both programs, the cells, the steps and Core's own library. Seeds are part of the programs.
- **The window never waits for the steps.** Export, Write Pictures, the check of a texture and the Point Set viewer calculate beside it, and the last picture
  stays until the new one is there. The steps of all effects together use half of the processors.
- **A newer edit ends the older steps**, unless something else still waits for the same picture. The caller writes the largest number into the counter of
  `libera_procedural_pixel_repeat`, and Core ends before the next step.
- Each channel that is read becomes a curve of 16-bit numbers. Whole numbers stay exact. Even rings at the rim are not kept.
- After the steps Last Picture is made of ordinary operations: the cell from the UV, one Curve for each channel, and a blend of four cells (three hexagons).
  No operation does the work of several nodes.
- **Pictures** on the Result makes several with the same steps. The output Number tells them apart, and the input Picture number chooses one. So one texture can hold
  several crystals.

### The two groups, as built

- `SnowCrystalGraphLibrary` makes them from image nodes, `--regenerate-modules` writes the files, and a test compares both. Before, a picture could not hold a Graph Group;
  `PictureGroups` now puts the nodes of each group in its place, first of all steps of an export.
- **A random number without state:** white noise read at a place made of the seed and the number of the crystal. Each crystal reads its weather from the reach of its tips.
- Broad spells change between a plate and broad branches, so *Plates* are not all plain hexagons. A ramp of *steps* holds the five climates.
- At the end of the steps the vapour and the water are set to 0. Nobody reads them, and a package gets 40 % smaller.
- **When a cell froze** is how far the crystal reached at that moment, not how far the cell is from the middle. Otherwise a growing crystal is the finished one
  cut along a hexagon, with straight ends.
- **No crystal reaches the border:** the steps end when the tips are at 74 % of the grid, whatever *Cells* is, and a finished crystal fills 94 % of its square.
- **More pins than planned:** *Cells* (the group must know how far the edge is), *Crystals* and *Turn* on the look (a turned sprite turns its light too), and *Soft dot below*.
- **Small flakes:** the new node **Pixel Size** gives the operation that Core and the shaders had already. Below 32 pixels the look fades into a soft dot. This stays
  until textures have smaller copies ([Small sizes of a baked texture](small-sizes.md)).
- The look keeps the place and the direction of the light in one value: a material has 8 registers, and the first version calculated half of its work again.
- In `WeatherSnow` the sprite turns, so its Update gives the material the direction of the light turned back (*Set Material Param*).

## Cost

| What | Measured |
| --- | --- |
| Growing, compiled C++, one core, 24 crystals with 120 cells from the middle to the tip | 110 to 527 ms, mean 280 ms, for 3,209 to 16,728 steps |
| The same crystal cell by cell through the interpreter: 6,724 cells, 145 operations, 11,442 steps | 21.6 ms a step, so about 4 minutes (calculated from 10 steps) |
| Core's function, the same crystal | 2.2 s with one thread, 1.1 s with four |
| Export of a texture whose crystals are made of image nodes, radius 120 cells, 32 logical processors | 1 crystal 0.8 s, 4 crystals 1.0 s, 12 crystals 3.8 s |
| The same export again | 4 ms, 20 ms, 31 ms, from memory or from the files |
| Longest time the window stood still, 12 crystals that nobody had calculated | Before: Export 4,243 ms, Write Pictures 4,258 ms. Now: 25 ms and 55 ms. Opening the texture 184 ms, a compile of the live preview 260 ms: that is the work of the window itself, not the steps |
| From a newer edit to the end of the older steps | 15 ms |
| While the effect runs | The material of the near flakes has 145 steps a pixel, that of the sample `SnowCrystals` 161. No crystal is grown again |

`WeatherSnow` before and after, and the sample. The computer was busy, so these show the order of magnitude only. The frame times before and after differ less than two runs of the same effect:

| What | `WeatherSnow` before | `WeatherSnow` now | `SnowCrystals` |
| --- | --- | --- | --- |
| Crystals, and cells from the middle to the tip | none | 4, 96 | 9, 128 |
| Export for three engines, nothing stored yet | 2.4 to 3.4 s | 5.0 to 6.2 s | 16 s |
| The same with the steps stored | | 3.5 to 4.7 s | 3.0 s |
| Package | 109 KB | 183 KB | 220 KB |
| Memory of the crystal texture | none | 512 KiB | 8 MiB |
| Particles on the CPU, a frame, Godot | 2.5 to 2.7 ms | 1.6 to 2.2 ms | 0.3 ms |
| GPU, a frame, Godot, 1920 x 1080 | 2.1 to 4.3 ms | 2.3 to 2.6 ms | 8 ms |

`SnowCrystals` is a close-up: its crystals fill much of the picture and lie over each other. Use the look on large sprites with care.

## What the trial shows

Twelve seeds in a row (1 to 12, none left out), three crystals in six moments, a scene with sizes from 6 to 430 pixels, and small sizes. Every picture went through
the route above: numbers, texture of 256 x 256, one read a pixel. It ran in Python and C++, not in an engine.

- **A person sees a snow crystal at the first look**, in all 24 crystals that were drawn.
- Seeds 1 and 2 are like sisters: both are a fern that ends in plates. Five climates are few, and a sixth or wider changes would help.
- At 400 pixels the ice looks a little like embossed paper: no refraction, and hard white rims. Enough for falling snow, not for a macro shot.
- **Below about 48 pixels thin arms glitter**, because the engines bake textures without smaller copies (mip levels). The ways out are compared in
  [Small sizes of a baked texture](small-sizes.md).

## Decisions

Agreed (user, 2027-01-01): the two ready-made groups, and the near flakes of `WeatherSnow` become crystals.

| Question | Recommended |
| --- | --- |
| Where do the steps run? | At export. No plugin code, the same bytes in every engine |
| Which layers of `WeatherSnow` change? | Only the near flakes, which then have to be in focus. The two far layers keep their soft dots |
| Neighbours as a node of its own? | No. Six Last Pictures in a group do the same |
| Melting | Later |

## Order of work

1. Done: Repeat and Last Picture in the converter and in the preview, with the store for finished pictures.
2. Done: the two groups and the sample `SnowCrystals`. Small flakes fade into a soft dot.
3. Done: the near flakes of `WeatherSnow`.
