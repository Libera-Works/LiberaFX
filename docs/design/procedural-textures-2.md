# Procedural textures 2: Displace, Curve, one Noise card, no limits (#114, #357, #356)

Status: design, 2026-12-22. "As built" says what exists. Section 8 has the questions for the user and the answers.
Builds on [Procedural nodes](procedural-nodes.md) (stages 1 and 2 are built). This design replaces its stages 3 and 4 and
its limit numbers. The tile and shape nodes of #348 are not built here, but the format has their place.

## In short

- **Displace** takes a finished picture. The compiler asks the picture for its colour at a moved place. Two displacements
  in a row cost the sum of their parts, not the product. No texture is baked behind the user's back.
- **Curve** is one node with the F-Curve editor and the F-Curve tables. **Color Ramp** takes any number of keys.
- **Noise** is one card with a picture list of kinds. Its scale is a whole number, so every kind always tiles.
- The program gets **one new form**, made once before the first release: no packed bits, no 32 operations, no 4,096 bytes.
- Registers are reused. A material that needs more than 8 at one time computes a value again.
- The CPU preview is compiled from the shader source. The hand-written copy goes away, so nothing is written twice.

**What was measured, and how.** Counts come from small Python programs and from the HLSL compiler (`fxc /O3`, loops
unrolled). They are instruction counts, **not times**. No GPU time was measured in this step; stage A measures.

## 1. Displace

| Pin or value | Meaning |
| --- | --- |
| **Picture** | What is moved: any image, also the result of many nodes |
| **Map** | How far each place moves. 0.5 does not move |
| **Strength** | The distance, as a part of the picture's width. Can be wired |
| **Mask** | Optional. Multiplies Strength; without a wire it is 1 |
| **Read map as** | *Amount* (red moves along **Direction**, an angle) or *Vector* (red and green move across and up) |

Warp UV stays. It moves coordinates, for graphs that are built from the UV forward.

### How it runs

`Displace(uv) = Picture(uv + (Map(uv) - 0.5) * Strength * Mask(uv))`

The compiler walks the graph backwards from the result and asks each node for its value **at a UV**. For Displace it
asks Map and Mask at the present UV, adds one *move* step, and asks Picture at the UV that step made. One pair of node
and UV is computed once. A node that does not depend on the UV (a constant, the particle's age) is shared by all UVs.
Normal Map uses the same rule with four shifted UVs, so its special loop in the shader goes away.

| Way | For | Against |
| --- | --- | --- |
| **Moved UV (chosen)** | Exact at every size. Works in materials with particle values and time. No memory | A picture that is asked at several UVs is computed for each |
| Bake the picture to a texture | A heavy picture is computed once | Blurry when enlarged, needs memory and a pass, cannot hold particle values |
| Bake automatically above a cost | Nothing to know | The look changes at a point nobody sees |

Baking stays possible by hand: put the picture into a Procedural Texture and wire it to Texture Sample.
A Displace of a Texture Sample is only one move and one read.

### What it costs

| Graph | Nodes | Steps that run | Noises |
| --- | --- | --- | --- |
| The dark flame: the result of one Displace is the map of the next | 9 | 9 | 2 |
| One picture displaced twice in a row | 5 | 5 | 3 |
| The same, with the once and the twice moved picture mixed | 6 | 9 | 5 |
| The dark flame with a Normal Map | 10 | 41 | 8 |
| Each picture moved by itself, 4 deep | 5 | 31 | 16 |
| The same, 8 deep | 9 | 511 | 256 |

So nesting as in the reference video costs **nothing extra**. The cost grows only when one picture is asked at different
UVs. The last two rows are the bad case: it doubles with each level.

### How the user sees it

- The owner says how many times the calculations of a simple material it has (the next section). It counts what runs, not the nodes on the screen.
- A card that runs more than once says so: *runs 4 times*. Its tooltip names the Displace or Normal Map that asks. This is a count; no colour goes with it.
- *Make this a texture* is offered if the picture has no particle values and has more to calculate than a material that only reads one.
- A picture that the compiler refuses shows *Does not fit* in red instead of the total, with the compiler's message.
  **Graph problems** has the same message on each level above the picture and in it; a click opens the picture and selects the node
  to make a texture. The small pictures of the nodes stay.
- A line says so when a quarter or more of the calculations are values that are computed again
  (section 4). It names the node that saves the most as a texture, and how much. The editor compiles the picture with
  up to 16 nodes as a texture to find it, and names none that saves less than a fifth.
- All this runs in the background, one picture at a time, and only the newest edit follows. The compiler takes 21 ms for a
  random graph of 120 nodes (most 58) and 70 ms for 300 (most 180) in a debug build; the search for the node takes about as
  long again. The small pictures run only in the editor, so they get the 128 registers of a bake and need no search: 1 ms.

### The cost as a ratio (#356, decided by the user 2027-01-01, built)

![The Inspector of a snow crystal, a moving flame picture and a cloud picture that stands still: a ratio or "Calculated once", facts, the largest nodes, Details](../images/picture-cost.png)

**No word, colour, bar, border or mark on a card says that a picture is heavy.** *Why:* this tool is to be used for many years. "Heavy" is a word about the speed of the hardware of one year, and in a few years it
is wrong. The plan from the same morning had four words and borders measured on one PC; the user took it back for this reason. The yellow and red of before, their borders and the count of 0.05 for a step are gone.

- **The ratio:** *About 53 times the calculations of a material that only shows a texture.* The two are counted in the same way, so the ratio stays true on every machine. In whole numbers; below 1.5
  *About as many*, below 0.75 *Fewer*.
- **The simple material** reads one texture and multiplies it with the colour of the particle: 3 calculations. It is defined once, in `SimpleMaterial` (`Converter/Cpu/PixelProgram.cs`), as a number. A test compiles that
  material and fails when the two differ, so the ratio never moves by accident.
- **The count:** each step of the compiled program is 1. A noise counts the layers of Perlin noise that it is worth on top (section 3). A material may calculate a value several times; each time counts.
- **Facts** in place of advice by feeling. All of them are true on every machine: a material is calculated for each pixel that it covers, and again where particles overlap. A texture that stands still is calculated once. At
  half the resolution a texture that moves has a quarter of the calculations. What reads nothing of the particle can be a texture.
- **The largest parts:** up to three nodes with 5 % or more, with their part in percent. Large graphs often have none, and then it says over how many nodes the calculations are spread. A click selects the node, also inside a Graph Group of the picture.
- **Details**, closed at first: calculations for each pixel, those of the simple material, noises, reads of a texture, different textures of 12, and what is calculated again.
- **More than 12 textures** and a picture that does not fit are in the colour of errors: these are real limits that stop the export, not a judgement of the speed.
- **The AI tool** `libera_picture_cost` gives the same sentence, facts, nodes and numbers. **The command line** names materials that compute much again, as before, and judges none.
- **The compiler's own weights** (`PixelStepWeights.Of`) stay. They only choose which values are computed again when the registers are full, and nobody reads them. Another choice there changes the programs of packages.
- **Times of real machines** are #646: the target machines of a project, measured by a small program, with a quality tier for each. A time belongs to a machine; the ratio belongs to the picture.

## 2. Curve and Color Ramp

**Curve** has one input, one curve and one output. It works on each channel. The editor is the F-Curve editor, with the
input from 0 to 1 on the horizontal axis. Outside the range the end values hold, or the curve repeats.

The tables of #270 fit: 512 samples of 16 bits, the same bake (`GpuCurveTable.Bake`) and the same steps for a hard key.
Only the storage differs. Materials carry the program in a float texture where packed words do not survive, so each
level is one whole number in one float: 128 texels for a curve. The lookup keeps its arithmetic and gives the same bits.
Equal curves in one program share one table. The number of keys has no limit, because the shader never sees keys.

**Color Ramp** has any number of keys (two by default), each with a position, a colour and an alpha. Between keys it is
*Linear*, *Smooth* (today's look) or *Step*. Keys go to the shader as they are, not as a table: a key's colour can then be wired
from a parameter, and hard edges stay hard. The shader finds the key by halving, so 16 keys take four looks.

## 3. Noise

One card, **Noise**. The kind is chosen from a list of small pictures. Changing the kind keeps the shared values.

| Value | For | Meaning |
| --- | --- | --- |
| **Scale** | All | Cells across the picture: a **whole number** of 1 or more. A wired value is rounded |
| **Stretch** | All | Off: one Scale. On: one each for across and up |
| **Seed** | All | A number, and a pin. Particle Seed wired here gives each particle its own noise |
| **Scroll** | All | Whole turns across and up, and the seconds they take. The end meets the start |
| **Octaves, Gain** | fBm, Turbulence, Ridged | How many layers, and how strong each next one is |
| **Distance** | Worley | Euclidean, Manhattan or Chebyshev |
| **Angle, Frequency, Spread** | Gabor | Direction of the waves, how many in a cell, how much the direction varies |

All results are 0 to 1. The signed kinds have their middle at 0.5, which is where Displace does not move.
Presets are starting values of this card and of small graphs: Clouds, Warped clouds, Billow, Wisps, Ridges, Stone, Cells.
The card shows its picture as 2 × 2 tiles on request, and can save it as PNG.

### Which kinds go into the shader

The catalogue has 16 names. Fifteen are formulas and go in, as seven functions. **Blue** is not a formula but a ranked
picture. It is bundled as an image; stage D below says how it gets into a program.

| Names | Function | Hashes | Instructions | Compared with Perlin |
| --- | --- | --- | --- | --- |
| White | White | 1 | 28 | 0.3 |
| Value | Value | 4 | 82 | 0.8 |
| Perlin | Perlin (any direction, not 8) | 4 | 97 | 1 |
| Simplex | Simplex | 3 | 98 | 1 |
| Worley F1, F2, F2 − F1, Voronoi cells, other distances | Cells, 3 × 3 | 9 | 211 | 2.2 |
| Voronoi borders (exact) | Cells with a second pass | 18 | 287 | 3 |
| fBm, Turbulence, Ridged multifractal, 6 octaves | Octaves of Perlin | 24 | 567 | 6 |
| Gabor, 4 waves in each of 9 cells | Gabor | 72 | 1,061 | 11 |

- **Cells must search far enough.** With 3 × 3 cells, 0.003% of 60,000 places have a wrong F1, 0.013% a wrong F2 and 0.025% a
  wrong border, by up to 0.1. In a large picture these are visible specks. Always searching 5 × 5 costs 505 and 726 instructions. So the outer
  ring is searched only where the second nearest point is farther than the ring. The test compares it with 11 × 11 cells.
- **One hash gives both coordinates of a cell's point** (16 bits each). Today it takes two.
- **Sine and cosine** come from `LiberaMath.lsl`, so the picture does not depend on the GPU's own sine.
- **Curl** stays a node of its own and uses the new Octaves.

### Tiling

The hash wraps its cell at Scale, for each axis. Octaves turn by the whole-number matrix (2, −1; 1, 2).
A check of 4,000 places showed that this is **not enough for a stretched noise**: turned in cells, Scale 8 × 2 has a jump of
0.54 at the upper edge. Turning the UV before the scale tiles, but each octave then stretches in another direction.
So a stretched noise doubles its octaves without turning, each with its own shift and seed. It tiles for every pair of scales.
Simplex needs an even Scale upwards to tile. An odd one is raised by one, for both directions if they were equal, and the
card says so.

### As built (stage N)

`Core/Shared/Shaders/Procedural/PixelNoise.lsl` has twelve kinds behind one call, `LiberaNoise`. Voronoi cells is no
kind of its own: it is the cell value of Worley F1. The Worley kinds return the row of section 5.

- **Range.** F2 is multiplied by 0.75 and Manhattan distances by 0.75 more, the exact border by 2, so that the results
  fill 0 to 1. `LiberaNoiseCells` gives the distance in cells, without this.
- **Same bits.** MSVC, Clang and GCC give the same bits, and the test keeps them. The same text as HLSL on Direct3D's software
  device gives the same bits too. Only Gabor differs, by 0.0000001 at most, where the shader compiler reorders the arithmetic.
  Real GPUs were not tried yet: that is stage D's equal-pictures test.
- **Shader size.** With loops kept as loops, all kinds together are 797 instructions, and a shader with Gabor alone is 126.
  So Gabor is slow to run, not large to compile.
- `liberafx_pixel_noise_tests --sheet file.pgm` writes the picture of all kinds, `--bits` the numbers to record.

### As built (stage D)

The node files have the names, defaults and conditions of the values, and the stack, the canvas and the pins read them
there. `NoiseCard.cs` has the rules the compiler shares with the card, `NoisePresets.cs` the presets. Test: `--noise-card`.

- **Hidden, not grey.** A value that the kind does not use is not shown, and is not a pin. It keeps its number.
- **Blue is in the program, not a Texture Sample.** A Procedural Texture has no texture input, and an engine only gets a picture as an
  imported asset. So the 64 × 64 ranks stand in the program's rows as a held curve of 4,096 samples, read with operations that
  exist. That is 16 KB for a program that uses it, and works in textures, materials, the preview and every engine alike. The Scale is the
  next multiple of 64. `Tools/Write-BlueNoise.py` writes the picture (void and cluster).
- **Curl** is multiplied by 0.1 and its middle is 0.5. With 4 octaves 99.5% of the places are within 0 to 1. More octaves
  or a higher Gain go beyond, which a material keeps and a texture cuts off.
- **Cells.** The Worley kinds and Voronoi show one number as a grey. The other numbers of the row are #348's outputs.
- **Alpha** has the number too, as with the other patterns, so Noise × Radial is a soft puff without a further node.
- **Octaves** go to 16. The card says from which one on a texture of this resolution does not change.
- A noise read by a Color Ramp costs no extra step for its grey, so the costs of section 1 stay.

**The old noises** in 14 samples and the same 14 past assets were converted once with a script, which is deleted (2026-12-22, user: projects of a preview are not carried over). All were
Fractals. Measured on 512 × 512 pictures, 9 cells of the new fBm have the grain of 16 of the old one. The old one got greyer with each octave, the new
one keeps its contrast, so the script moves the ramp's positions or adds a ramp of greys. These settings were chosen by eye afterwards:

- Smoke puffs: Seed 56, which has their old density. They keep the ramp of greys: without it they get hard and stringy.
- Beam: 3 × 1 and Seed 2, so its streaks run along it.
- Tornado's streaks: 1 × 15 and Seed 2, long and thin.
- Toon flame: fBm, 4 × 2, 2 octaves, Seed 40, greys from 0.3 to 0.8, Linear 2.8 (3.5 before). It was chosen by the whole life of 24
  particles: a ragged body that burns down to a wisp. A Value noise of one layer stayed in one piece, but looked like an egg.

## 4. No limit on operations: the new form

One change for everything in this document, before the first release. The version number starts at 1 again and there is no
reader for the old form, as decided for the formats before.

### The program

A header, then a list of rows of four numbers: the steps, then the constants. All engines and Core read the same rows.
`LbPixelProgram.h` is the contract, with every operation and its inputs. `PixelProgramPacketFixture.h` is the dark flame as
bytes, which Core must read and the converter must write.

| Row | x | y | z | w |
| --- | --- | --- | --- | --- |
| Step, first | Operation | Destination register | Input A | Input B |
| Step, second | Input C | Input D | First row of its own table | Variant (kind of noise, way of mixing) |

- **An input** of 0 or more is a register. A negative one is a constant row: −1 is row 0. So any value of any
  node can be wired inside the graph, and an Add with a number needs no extra step. A node's values stand in groups of
  up to four, and each group is one input: a noise reads its UV, its scale and seed, its octaves, and its waves.
- **Scroll is a step of its own** that moves the UV by whole turns. So it works for every pattern, not only for noises.
- **Every number in a step is whole and below 2^24.** It survives a float texture, so Unreal and Godot need no
  packing: the 6 bits are gone. A seed of 32 bits is a constant of two halves.
- **Maths operations use the numbers of the shared operation table.** Image operations start at 1,024.
- **A wired value** is listed with its constant row and, for each lane, which of its components goes there. Lerp's blend is
  one number and goes to all four lanes.
- **2009 to 2015** were the old noises, for the join of A and B only. They are gone, and Core refuses them.
- **An operation may write two registers** next to each other. The operation number says so; none does at first.
- **Constants** hold the nodes' values, ramp keys and curve tables. A wire from the effect graph writes its constant row.
  Copies of a node made for a moved UV read the same row, so a wired value is written once.
- **In a material** the rows lie in a float texture 256 wide. A step reads two texels and its constants, where today
  every operation reads four. The plan's proposal B wanted the particle program's packet here. Its packed words do not survive
  the float texture, and it loads a colour as four words. What is shared is the operations' code and numbers.

### Registers

| Measured | Result |
| --- | --- |
| 184 image graphs in the bundled samples (some samples hold one twice) | At most 22 operations and **4** registers at one time |
| Random graph of 120 nodes, all used | 158 steps, 28 registers |
| Random graph of 300 nodes, all used | 369 steps, 55 registers |

The compiler gives a register back after its last use and computes the hungriest input first. **A material has 8 registers, a
texture bake 128.** With eight variables instead of an array of 32 a graphics card reads a register faster, and every pixel
pays for that. The large form stays in the shader source behind its define, tested, and no engine uses it.

Above the limit the compiler **drops a value and computes it again**. What that costs, and which pictures a material refuses:

| Measured with the real compiler, 8 registers | Over 8 | Cost against no limit | Refused |
| --- | --- | --- | --- |
| Bundled pictures (479) | 0, at most 4 registers | 1.00 | 0 |
| The two flames | 0, 8 registers | 1.00 | 0 |
| Six graphs as a designer makes them, 42 to 397 plain steps | 1 | 1.35 for that one | 0 |
| 100 random graphs of 32 nodes | 90 | median 1.17, most 2.82 | 0 |
| 100 random graphs of 120 nodes | 100 | median 6.5, most 39 | 3 |
| 100 random graphs of 200 nodes | 100 | median 12.5 | 61 |

The rows of the random graphs are counted again without the joining and the reordering (#395); with them it was 1.13, 5.1 and 12.5, and 0, 0 and 38 were refused. The rows above are from before.

Random graphs read any earlier node anywhere, which nobody draws by hand. The one designer graph over the limit has 12
patterns, and each is read for the colour and again for the edge. Nothing in it reads the particle, so any pattern, or all of
it, can be a texture. It runs 57 steps, and 45 without a limit. (Before the Noise card 53 and 41: four of its patterns are
cells, and the card takes one number out of each in a step of its own.) Without a node that moves the UV, the smallest picture
that can be refused has 64 nodes: 48 different noises, put together four by four. With Displace fewer do: 22 nodes, where four
displaced copies stand side by side, four times over.
The message names the node where it happens and the node to make a texture.

### Fewer steps

Each step belongs to one node, and no step does the work of two (#395, [effect-ir.md](effect-ir.md), section 2.4). Until 2026-12-30 the compiler
joined steps (operations 1000 to 1005 of `LbPixelProgram.h`, and a bit in the destination that limits a result to 0..1). It makes none of them any more, and the
shaders still draw them for packages from before.

- **What changes nothing is left out** (`PixelIrPasses.cs`): x + 0, x * 1, a Saturate of a noise, sums of constants. The result has the same bits.
- **A power** is one step with its limit (operation 1006), as one node asks for it.
- **Only when a value must be computed again**: several orders of all steps. The cheapest wins. The number of tries is fixed and never a time, so one graph gives
  the same bytes on every machine. No result changes.

Counted over the bundled samples, with the joining and without: textures 1,209 → 1,416 steps (weight 527 → 537), materials 2,386 → 2,651 (289 → 302). No picture is
refused, and no material needs more than 8 registers. Time was not measured. `PixelProgramOptimiserTests.cs` draws all pictures, and 1,500 small graphs with infinite,
huge and tiny numbers, with and without what is left out, in Core's CPU form: the numbers are equal.

**Two things we do not do:**

- **Several numbers in the lanes of one register.** Each input would need a choice of lanes. The loop alone grows from 142 to
  190 instructions (FXC) for one lane and to 527 for any lanes. All steps pay that, and only graphs with more than about 30
  nodes that share many values would gain.
- **16-bit numbers.** UVs, seeds, scroll times, the places on a curve and the heights of a normal map need 32 bits. The author
  cannot be asked which value may be short. Two halves packed by hand cost more than the lanes above. `min16float` left the
  loop at 142 instructions with FXC and made it 486 instead of 435 with DXC; real 16-bit types need DXC. It stays an idea for
  mobile and VR, whose cards may gain, and needs a measurement there.

### Limits

| Limit | Today | New |
| --- | --- | --- |
| Operations | 32 | None. A file is refused as broken above 65,536 rows |
| Program size | 4,096 bytes | The same guard: 1 MiB |
| Octaves | 8 | None in the editor. Above the point where a cell is smaller than a pixel the card says that more change nothing |
| Texture size | 16 to 1,024 | 16 to 8,192, with its memory shown (8,192 is 512 MiB at 16 bits a channel) |
| Images in one material | 4 | 16 as the target, in its own stage: each engine must be checked. More than the engine has stops the **export** |

As built (stage F): the size, the number of operations and `Limits.json` (`procedural-texture-size`, `pixel-program-rows`). The pixels of a
texture no longer count in the 64 MiB that Core allows a configuration, nor in the effect budgets of Unity (128 MiB) and Godot (256 MiB): a
4,096 texture alone was over it. Before an engine creates a texture it asks the device (`procedural_adapter::textureSizeProblem`) and
logs both numbers. `textureMemoryProblem` does the same for the graphics memory: Unreal gives it the budget that the driver reports for the
program (`FRHIMemoryStats::BudgetLocal`), Unity the size of the whole memory, which is all it reports. The budget is not what is free at
that moment, because an engine can move its streamed textures out.

A bake that would hold the GPU too long is split into bands over several submissions. This is needed: a very large program in one
dispatch can make the system reset the graphics driver. Bands cannot help a material, so its red mark says it plainly.

### As built (stage A)

- **One source.** `PixelInterpreter.lsl` reads rows only. `PixelShaderCpp.cmake` writes it, with the noises, as the C++ that
  Core's check, preview and Point Texture run.
- **What an engine passes.** A bake gets the rows as a buffer, the number of steps, and the result as a signed number (a
  register, or −1 − n for constant row n). Unity's materials get the same buffer. Unreal and Godot get a texture 256 wide,
  and there the count is **one more than the steps**: 0 means no program, and a program that is one constant has no step.
- **Registers.** One source, one define. A bake (`registers-bake.lsl`) has an array of 128. A material (`registers-material.lsl`)
  has eight variables, which a GPU reads faster than an array. Three macros in `PixelInterpreter.lsl` are all that knows the
  difference. `LIBERA_PIXEL_LARGE` makes an array of 32 for a material; no engine defines it, only the tests, which draw the
  same programs with both. Core refuses a material that needs more than eight.
- **Inputs.** A step reads only the inputs that it has. This is one question before each input, and it matters: see the times.
- **Several operations in one step.** Operations 1000 to 1006, and 256 in the destination to saturate the result. They give the
  same bits as the separate steps, also far out of range; `liberafx_pixel_program_operation_tests` compares them.
- **Bound.** The interpreter itself refuses more than 32,768 steps (`kPixelMaximumSteps`) and returns 0. A count that nobody
  set must cost a wrong picture, not the graphics device: 0 less 1 is four billion steps. Checks in the callers stay.
- **Bands.** `libera_procedural_pixel_bake_lines` says how many lines one dispatch draws: 2^27 pixels × plain steps, where a
  noise counts as several steps. The number is an estimate, not yet measured on a slow GPU. A 1,024 texture stays whole up
  to 127 plain steps. Unreal and Unity submit after each band. Godot's shared rendering device has no submit, so
  its bands are only separate dispatches.
- **Pixel Size** in a material is `fwidth` of the UV.

Compiled outside the engines, today's shader and the new one, which also has all noises of section 3:

| Shader | Instructions, FXC | Instructions, DXC |
| --- | --- | --- |
| Unity material | 4,178 → 2,976 | 6,999 → 4,809 |
| Unreal material | 4,410 → 3,078 | 7,374 → 4,905 |
| Bake | 3,788 → 2,776 | 6,494 → 4,408 |

Compile time did not grow with FXC and DXC. In Godot the bake's pipeline takes the same time; the material's times were too
noisy to compare and are measured again with the other timings.

GPU time against the shader before this change, **measured on one GPU** (Radeon RX 6700 XT) in Unity, while other work ran on
the machine. A material is a layer of 1,024 x 1,024 pixels, the fastest of 15 rounds; a bake is 2,048 x 2,048, of 9. Below 1.00
the new one is faster. "Converted" is the same sample with the Noise card, which is what ships.

| Program | Before, ms (D3D11) | Fused, D3D11 | Fused, D3D12 with FXC / DXC | Converted, D3D11 | Converted, D3D12 with FXC / DXC |
| --- | --- | --- | --- | --- | --- |
| Light, 2 steps (3 before) | 0.14 | 0.63 | 0.86 / 0.75 | 0.61 | 0.96 / 0.81 |
| Tornado, 10 (12); converted 14 | 0.63 | 1.03 | 1.18 / 1.12 | 1.44 | 1.57 / 1.23 |
| Smoke, 19 (22); converted 23 | 0.92 | 0.86 | 0.97 / 0.86 | 1.11 | 1.18 / 1.03 |
| Fireworks, 16 (22) | 0.91 | 0.90 | 1.04 / 0.78 | 0.90 | 1.06 / 0.77 |
| Bake of the tornado | 2.55 | 0.72 | | 1.09 | |
| Bake of the smoke | 4.12 | 0.69 | | 0.86 | |

The same program measured twice in one run differed by up to 1 % on D3D11 and up to 15 % on D3D12, so the D3D12 columns are rough.

**Why the converted tornado is slower.** Each of its two old noises became three steps: Scroll UV (0.030 ms), fBm (0.208 ms against
0.101 before the change) and a two-key ramp for the contrast (0.040 ms). The new fBm adds layers of Perlin noise with a direction
of any angle at every corner; the old one added layers of value noise. A layer costs about 0.040 ms. Two cures that keep
the bits were tried: wrapping the four corners once saved 2 %, asking for the layered kinds first nothing. For a heavy picture that no particle value drives, a
texture is the cure.

What was learned with FXC on D3D11:

- Reading only the inputs that are there makes a step with one or two inputs 20 to 45 % faster.
- An operation that is rare but large belongs in a branch of its own: moving the old noises out took 5 % off every other step.
- These gained nothing and are left out: a `switch` for the maths, common operations first, other ways to write a register, a
  branch hint, and a bit that says that a step's second row is empty.

### Later: the four heights of a Normal Map in four lanes

Normal Map evaluates its height at four places. A graph of 8 layers blended by masks has 82 steps, and 333 with a Normal Map:
16.9 ms for a layer of 1,024 x 1,024 pixels instead of 3.9 (one GPU, D3D11). None of the 333 steps is a repeat. A part of the
height that does not depend on the UV is already made once only.

- **What an author can do today:** make the height a texture, unless a particle value drives it. The Normal Map then has 9 steps,
  an *estimated* 0.3 to 0.5 ms; the texture read is not measured yet.
- **A later step, in the compiler only.** A height is one number, which today fills four equal lanes. The compiler could put the
  heights of the four places side by side in one register. All maths and curves then run once instead of four times. Noises,
  patterns and Scroll UV still run four times. For the graph above that is about 204 steps and an *estimated* 12.5 ms, a
  quarter less, with the same picture. Neither the packet nor the shader changes. It needs a height that is one number all
  the way. Least certain is what a curve costs that reads four different positions. Worth building only if designers use Normal Map on
  heavy heights that a particle drives.
- **Not wanted:** three places instead of four (the picture leans to one side), and the screen's own differences (blocks of
  2 x 2 pixels that change with the view, and neither a bake nor the preview on the CPU has them).

### Not built: stop where a pixel is transparent (#536)

The idea: put the steps that alpha needs first, and stop where alpha is 0 (for additive light: where the colour is 0 too). It was
read on paper and not built. **Nothing here was timed.** The counts come from the recorded programs of the 298 materials in
`Tests/Fixtures/Procedural/PixelPrograms.json`; a cost is the compiler's own weight, in layers of Perlin noise.

**Alpha first leaves out almost nothing.**

| Materials | What an early stop leaves out |
| --- | --- |
| 266 | nothing: alpha needs every step. All four materials of the cloud samples are among them, and they are the case of the issue |
| 30, additive | nothing in practice: the steps are for the colour, which must be 0 as well before the pixel may stop |
| 2 (Snow Crystals, Weather Snow) | 17 steps of 159 and of 145: 0.85 of 8.25 and of 7.4 |

**A mask first is the better form, and also reaches few.** Where a factor of the whole result is 0, the other factors need not be
made. In at most 12 materials that could leave out more than half a layer of noise. In at least three of these the factor is one value for the whole effect,
not a mask with empty places. The cloud samples could leave out 0 of 0.65 and 0.25 of 2.65. How many pixels lie
where a mask is 0 is not counted.

**What stopping breaks, and what it does not:**

- *Mip levels: nothing.* The size and the slope of a pixel are taken once before the loop, and a texture is read with that slope.
- *Blending.* Alpha 0 is not "no light" for additive light, and not for a slot of a render target that keeps all four channels.
  An opaque material does not use its alpha. So the rule would depend on the blend and on the target.
- *Depth.* A masked material may stop only below its cutoff, and must still cut the pixel. A new `discard` in the other materials
  could turn off the early depth test, so it would have to be a plain return of 0.
- *Registers.* A material has 8. Alpha first holds values for longer, so some are made twice: more work for every pixel that is seen.
- *The programs of packages.* Another order of the steps changes them.
- *Neighbours.* A graphics card shades pixels in groups, and a group is done when its last pixel is. Edges and thin shapes gain little.

**What everyone would pay:** one interpreter runs all materials, so each step of each material would ask "stop here?". Half of the
materials have 5 steps or fewer and can win nothing.

**What helps instead:** make the heavy part a texture, as above; and give the sheet of a cloud less empty space. Ask again if
designers make materials with a small mask over heavy noise. Then measure a mask that is a step of its own, which only such a material has.

## 5. Places for tiles and shapes (#348)

Every cell operation returns one row in the same order. This holds for the Noise card's Cells and for #348's hexagons, bricks,
triangles and rhombuses:

| x | y | z, w |
| --- | --- | --- |
| Distance (for tiles: to the edge, in cells) | Random value of the cell, 0 to 1 | Centre of the cell, in UV |

- The node shows them as outputs: **Distance**, **Cell value**, **Centre** and **Cell UV**. The compiler makes Cell UV from the
  UV and the centre with one step, so it needs no room. An output without a wire costs nothing.
- The centre is not wrapped. A cell on the seam has its centre at 1.02 on one side and 0.02 on the other. A tiling
  picture has the same colour at both.
- **Shapes** (polygon, star) return Distance the same way and leave the rest 0.
- **Hexagons on a sphere** take the UV of a Sphere as the direction, and their centre is a UV too. So they need no more room than the others.
- **Thin lines without flicker** need the size of a pixel in UV. Pixels cannot ask for it inside the loop, so
  it is taken once before the loop. A new operation, **Pixel Size**, reads it. In a bake it is 1 / resolution. After a Displace it is an estimate.

So #348 adds operation numbers and code, and no change of the form.

### As built (#348)

- **Shader and CPU:** `PixelTiles.lsl` has the four operations Tiles, Shape, Edge and Polar UV (1053 to 1056; 1057 is Exposure Compensation, fluid-3d.md §5.3). Pixel Size (above) is not an
  operation of the nodes: Edge reads the size of a pixel itself.
- **Distance has one meaning:** 0 at the edge and 1 in the middle, for every tile and shape, measured in the picture. Outside a shape it is negative.
  The middle of a triangle is the place equally far from its three sides.
- **Tiles that tile:** the numbers are whole. Hexagons, bricks and triangles have an even number of rows. `TileCard` in
  `Editor/Models/Graph/PictureCards.cs` has the one rule that the card, the compiler and the note on the card use.
- **Only quarter turns** (Rows run). Another angle needs Transform UV, and such a picture does not tile.
- **Polygons stand on a flat side** at Rotation 0, whatever the number of corners. A star has a tip above.
- **Several outputs:** a wire in a recipe is a `PixelSource`, the row and the place of the output in the node file. The first output
  is the row alone, so nothing else changed. The steps that two outputs share are made once.
- The cellular kinds of the Noise card have Cell value, Center and Cell UV as further ports. A noise without cells is one cell.
- **Tests:** `liberafx_pixel_tile_tests`, `--tile-card`. `Tests/TileCellFixture.cs` makes one effect for each kind of tile whose material and texture
  compare the cell values with those of Core, over the seam of a row and a column and with a large seed. The three procedural engine tests draw them.
- **Hexagons on a sphere** are the fifth kind of Tiles (variant 4 of operation 1053). The UV is that of the Sphere of a Procedural Model:
  once around, and from the lower pole to the upper one. So no engine needs a new vertex value, and it can be baked.
  - The tiles are the places nearest to the points of a triangle grid on an icosahedron with a corner at each pole. With n points along an edge
    there are 5 n tiles around the middle and 10 n² + 2 in all. **Tiles in a row** is rounded to a multiple of 5.
  - The grid is spaced by angles instead of straight lengths. The six-sided tiles then differ by less than a third in area.
  - The sphere is folded to a tenth of it before the search, so no list of points is needed.
  - `testSphere` in `liberafx_pixel_tile_tests` counts the tiles and checks one centre and one value for each, over every face, the seam and the poles.
- **Polar UV on a sphere** (variant 1 of 1056) measures along the surface. Variant 2 is not a choice of the node: the compiler makes Cell UV with it.
  Its centre is an input now, so a wire can move it in each pixel, and from an exposed value.

### Distance to lines (#405)

Lightning, cracks, ink strokes and magic circles are one shape made of lines with a core, a rim, an ink line and light around it. All of these are bands
of one number: how far a pixel is from the edge of the line. **Distance to Lines** (pixel kind 74, operation 1058, `PixelLines` in `PixelInterpreter.lsl`)
gives it, exactly and in one step.

- **Data:** strips of points, each with a place, a full width and a light fall. A strip may be closed and belongs to one of four sets, each with a
  distance of its own. The numbers are saved with the node (`lineStrips`); nothing is random while playing.
- **Result:** 0 at the edge, positive inside, negative outside, in widths of the picture, held within Reach on both sides. Light fall multiplies the outer distance only.
  This is a length, not Shape's 0 to 1, because bands beside a line must have the same width along all of it.
- **No seam:** a strip is one shape. Two pieces share their corner to the bit, and an end inside a strip is no edge.
- **Corners:** sharp ones are worked out by the compiler (`PictureLineTable`) and reach four half widths at most, so one of less than 29 degrees is cut.
  Round pieces are the shape around two discs.
- **Tight corners (#535):** where a corner goes back further than a piece is long, or a side of it would run backwards, the two pieces do not share the inner point of the corner
  (`PictureLineOutline`). Each goes straight to its own end, so they lie on each other and no hole stays open. Pieces that tight corners join say only what is inside (bit 4 of
  their ends); the parts of their sides and ends that no other piece of the turn covers are written beside them as edges without an inside. So the
  distance inside a tight turn is the one to the outline. A strip without a tight corner has the same rows as before. With the edges a table has up to 16,384 parts; more is an error that names Round.
- Inside, the distance of round pieces is the largest one of a single piece.
- **Texture only.** A material refuses the node with a sentence, and a material's shader does not contain the code (`LIBERA_PIXEL_BAKE`), so no draw gets heavier.
- **Cells:** the compiler gives each cell of a grid the pieces that can decide a distance in it. The numbers are those of a picture without cells
  (tested to 1e-6), only sooner. Core checks every number of the table before a shader sees it; the bands of a bake follow the fullest line of cells.

Measured before the form was fixed, with drawn bolts, Reach 0.12, 512 x 512 pixels, one CPU thread and one graphics card (RX 6700 XT, D3D11):

| Pieces | Cells a side | Rows | Tests for a pixel | CPU | GPU |
| --- | --- | --- | --- | --- | --- |
| 52 | none | 171 | 52 | 181 ms | 0.4 ms |
| 52 | 16 | 461 | 2.7 | 15 ms | 0.03 to 0.14 ms |
| 386 | none | 1,257 | 386 | 1,269 ms | 3.2 ms |
| 386 | 32 | 3,469 | 7 | 30 ms | 0.07 to 0.31 ms |
| 1,308 | none | 4,253 | 1,308 | not measured | 11 ms |
| 1,308 | 32 | 10,555 | 24 | 81 to 93 ms | 0.2 ms |
| 1,308 | 64 | 18,208 | 12 | 36 to 65 ms | 0.1 ms |

The two GPU numbers are the same work at two clock speeds of the card. So up to 16 pieces have 8 cells a side, up to 100 have 16, up to 1,500 have 32,
and more have 64. The largest node has 4,096 pieces (`picture-line-pieces`).

- **Lines of a Point Set (#467):** `PictureLineBinding` replaces the choice by strips before a picture is compiled, in the export and for the pictures of
  the editor. So the package, Core, the shader and the engines know drawn strips only. Core evaluates the curves (`libera_point_set_curve_preview`);
  `PictureCurveLines` fits them and leaves out the points that are within 1/4,096 of the picture of the line. A picture in the Attribute Graph cannot
  read a Point Set, because it helps to make them. Their corners are always round: the pieces of a curve are short, so its turns are tight corners,
  and round pieces need no edges beside them.

**Tests:** `testLines` in `PixelProgramOperationTests.cpp`, `--distance-to-lines`. `Tests/LineDistanceFixture.cs` makes an effect whose baked texture compares its
distances with those of Core along a row and a column; the three procedural engine tests draw it.

### Fresnel (#410)

Pixel kind 75, operation 1059, `PixelFresnel` in `PixelInterpreter.lsl`: `(1 - |normal . toward|) ^ exponent`, or one less that. Material only.

- **What a material gets.** `ParticleMaterialValues` ends with `normal` and `toward`, in one space and of any length. Only the step makes them length 1, so a material
  without it calculates nothing more. Zero is no surface and counts as one that faces the camera (bakes, render targets, the post-process billboards).
- **Toward** is the way from the pixel to the camera, or the view axis of an orthographic camera. The absolute value makes both sides the same, so no engine's rule
  for turning the normal of a back face matters.

| Engine | Normal | Toward |
|---|---|---|
| Unreal | `Parameters.TangentToWorld[2]`, in the Custom node of the 24 `M_Procedural_*` masters | `Parameters.CameraVector` |
| Unity | the mesh's, passed to the pixel in view space (`LiberaViewNormal`); a sprite's is that of its quad | `LiberaViewToward` |
| Godot | `NORMAL`; a GPU ribbon's own varying; `CUSTOM1` on a CPU or Direct ribbon, which its mesh has only for a material that reads it ([ribbon-materials.md](ribbon-materials.md)) | `LIBERA_SURFACE_ANGLE`, from `VERTEX` and `PROJECTION_MATRIX` |
| Core | a ball that fills the picture, for the preview | the view axis |

**Tests:** `PixelProgramOperationTests.cpp`, `Fresnel` in `ProceduralResourceTests.cs`, and in each engine a ball that is red above 0.4 (`Tests/FresnelFixture.cs`): how
much of it is red follows from the camera, seen orthographic, in perspective and from inside.

### Surface Normal (#490)

Pixel kind 76, operation 1060, `PixelSurfaceNormal` in `PixelInterpreter.lsl`: the normal in LIBERA's axes of the world ([material-axes.md](material-axes.md)), of length 1, W 1. Variant 1
(Space: Camera) gives the axes of the view that is drawn instead: right and up in the picture, Z towards the viewer. Material only. Its input is the normal that the [Normal slot](#the-normal-slot-490) bends, if there is one; **Normal: Surface itself** leaves it out.

- **What a material gets.** `ParticleMaterialValues` has LIBERA's three axes and those of the camera in the space of `normal`, and `acrossX` and `acrossY`, how the position
  changes to the next pixel; their cross product is the triangle's own plane. All are zero where there is no surface, and then the result is 0.
- **A pass without a viewer.** A shadow map is drawn with the light as the viewer in all three engines, so Camera gives the directions as the light sees them. A bake, a render
  target and the post-process billboards have no surface: 0.
- **The side that is seen.** The engines turn the normal of a back face by different rules, and a mirrored owner turns the triangles round. So the step takes no engine's rule: the
  plane is turned to the camera, and the normal to the plane. Fresnel stays as it was.

| Engine | Space | Axes of the world | Axes of the camera | Position |
|---|---|---|---|---|
| Unreal | world | constants: Y, Z, X | `ResolvedView`: `ViewRight`, `ViewUp`, `-ViewForward` | `Parameters.WorldPosition_CamRelative` in a pixel shader, else the seen side is that of the camera vector |
| Unity | view | columns of `UNITY_MATRIX_V` (`LIBERA_SURFACE_AXES`) | those of view space | the pixel's view position |
| Godot | view | columns of `VIEW_MATRIX`, the third one turned round (`LIBERA_SURFACE_ANGLE`) | those of view space | `VERTEX` |
| Godot, a GPU ribbon | world | constants: X, Y, -Z | columns of `INV_VIEW_MATRIX` | `topology_view`, turned to the world. Each ribbon shader defines these values as `LIBERA_RIBBON_SURFACE` |
| Core | the preview's ball | X right, Y up, Z away from the one who looks | right, up, towards the one who looks | the ball's normal |

**Tests:** `PixelProgramOperationTests.cpp`, `SurfaceNormal` in `ProceduralResourceTests.cs`, and in each engine a ball that is red, green and blue where X, Y and Z are above 0.3
(`SurfaceNormalBall`): the colour of every pixel follows from where its ray meets the ball, also with a turned and a mirrored owner, and from inside.
`SurfaceNormalBallCamera` is the same with the axes of the camera; in Unreal and Unity two cameras also draw one frame.
CPU and GPU ribbons: `normal-*` and `normalcamera-*` in `Tests/MaterialParameterFixtures.Ribbons.cs`, a strip that does not turn to the camera, in each engine's test of material parameters.

### The Normal slot (#490)

Decided by the user on 2026-12-24: *Picture* is the default of **Normal is**; Fresnel and Surface Normal in the slot's own graph read the surface's normal, and the card says so; metaballs get no bump from
a picture, and the editor says so; a bump looks as painted from both sides. The slot **Normal** on the Material's Result is the one place that says a material's normal. Without a wire it is the
surface's own, with the same program and the same bytes as before. LIBERA's materials know no light, so it changes a picture only through **Fresnel** and **Surface Normal**.

**The rule: one place turns, and nodes see one space.** Operation 1061, `PixelBendNormal`, makes every turn between spaces. Its result is a value like any other, in a register: a normal in LIBERA's axes of the
world, of length 1. Fresnel and Surface Normal take it as an input that the author does not see. Nothing overwrites `particle.normal`, so no order of steps matters, and a node that feeds the slot and is shown
too just has two values.

| Point | Decision | Why |
|---|---|---|
| **What the slot takes** | **Normal is**: *Picture* (0 to 1, as Normal Map makes it) or *World direction* (-1 to 1) | Nothing is guessed from the wire, and no node converts in a second place |
| **No ring** | The compiler copies the nodes that feed the slot and look at a normal, through others too (`WithNormal`). The copies see the surface | Equal steps still become one, so only what differs is calculated twice |
| **Nobody reads it** | The slot's steps are left out, and the list of problems says so | Otherwise the author pays for a bump that cannot be seen |
| **Under a Displace** | The normal is asked at the pixel's own UV | It belongs to the pixel |
| **Tangent** | From the change of position and of UV between pixels (`LIBERA_PIXEL_SLOPE`), along U and along V, each square to the normal and of length 1 | It works on sprites, models and ribbons without vertex data. Inside a triangle it is constant, so very coarse models show it a little |
| **Green** | Along +V of the UV that the program gets | Unity's sprite pass has turned V over already, so no engine needs a flip |
| **Mirrored** | The sign of the UV's change takes out the screen's direction, a turned UV and a mirrored owner | No engine flag is needed |
| **Bent away from the camera** | The part that points away is taken out, so it stops at the rim | A dark line would run inside the rim |
| **No UV** (metaballs) | *Picture* leaves the surface's normal; `NormalSlot.WithoutUv` tells the author. *World direction* works | A made-up UV would swim over the skin |
| **No surface** (bakes, render targets) | The slot does nothing | As Fresnel |

**Two normals.** The slot is read only while a pixel is drawn; it never reaches particles, collision or Point Sets. Emit from Shape and Read Point Attributes read the model's own normals. For particles
that follow the bumps too, the bump goes into the model (Noise, Wave), or a noise is added to the Normal in Spawn.

**Make this a texture** keeps the slot and what feeds it in the material. A node that the picture needs too is then in both, unless it has a pin of the owner: then nothing is moved.

**Tests:** `PixelProgramOperationTests.cpp`; `NormalSlotTests.cs` (`--procedural-graphs`), with values from Core. In each engine `BentNormalBall` (a picture that leans one way along U and another along V) and
`BentNormalBallWorld` (the surface's normal as (y, z, x), so every direction is on the ball): the colour of a pixel follows from where its ray meets the ball, also turned, mirrored and from inside.
`bump-*` in `Tests/MaterialParameterFixtures.Ribbons.cs`: the same picture on CPU and GPU ribbons, sprites and models in each engine's test of material parameters.

## 6. One source for the shader and the CPU

`Core/Source/Gpu/GpuReference.cmake` already compiles shader text as C++. The interpreter and the noises go the same way.
`LbProceduralPixel.cpp` keeps the check of a program and the entry points; its copy of every operation goes, and `LbPixelInterpreter.cpp` runs the
shader's text. Editor preview,
Point Texture and tests then run the shader's own text. An engine SDK has no `.lsl` files, so the generated C++ is shipped with it.

## 7. Stages

Each stage lands alone with green tests. A letter is one agent's work. Engine smokes and timings run through LocalCi.

| Stage | What | Files | Waits for |
| --- | --- | --- | --- |
| **0** Contract | The row form in a header, this document's numbers, a fixture program as bytes. Small, reviewed first | `LbPixelProgram.h`, `PixelProgramPacketFixture.h` and its test, in `Core` | Batch 14 |
| **A** Form, shader side | New interpreter, reader in Core, CPU from the source, three engine loaders, 128 variant, bands. Pictures stay equal to today | `PixelInterpreter.lsl`, snippets, `RenderTargetSprite`, `LbProceduralAdapter.h`, `LbParticleMaterial.h`, `LbProceduralPixel.cpp`, `LbPointRule.cpp`, the engines' `Procedural` folders | 0 |
| **B** Form, compiler | Asking at a UV, constants, registers, computing again, Normal Map without its loop | `ProceduralPixelCompilation.cs`, `ProceduralDefinitionWriter.cs`, new `Converter/Cpu/Pixel*.cs` | 0 |
| **N** Noise functions | The seven functions in a new file, with tests as C++ | New `Core/Shared/Shaders/Procedural/PixelNoise.lsl`, `Core/tests/Procedural` | Nothing |
| **E** Editor parts | Picture list, ramp editor with many keys, curve on a card, 2 × 2 tiles, PNG, cost marks (first with made-up numbers) | `Editor/Views/Procedural`, new view files | Nothing |
| **A + B** join | One merge; measured times set the registers and the two cost borders | | A, B |
| **C** Displace and Curve | Two nodes, and the ramp with many keys | `ImageNodeCatalog.cs`, `ProceduralResourceSchema.cs`, node JSON, interpreter | A + B |
| **D** Noise card | The node, presets, seed pin, scroll; the old six noise nodes convert once and go | The same catalogue files, `PixelNoise.lsl` import, samples | A + B, N |
| **F** Limits | 8,192 textures, `Limits.json`, texts, the docs page | `Limits.json`, `ProceduralResourceSchema.cs`, engine texture creation | A + B |
| **G** Images | 16 images in one material; Unreal materials are rebuilt once | Snippets, engine binding code, 24 `M_Procedural_*` assets | A + B |
| **H** Dark flame | The sample, its film and page | Samples, docs | C, D |

**In parallel:** 0 alone first, then **A, B, N and E** together. A can be split again after its shader part: one agent for each engine loader.
After the join **C, D, F and G** run together. C, D and F all touch `ProceduralResourceSchema.cs` and the node
catalogue, so C's first commit adds the empty entries for all three. H is last. Tiles and shapes (#348) can start after the join.
Before stage A, rebase over the instance fields of #326 and #340 in the interpreter and the generated files.

### Tests

| Test | What must hold |
| --- | --- |
| Old look | Stage A + B: the pictures of all bundled samples before and after are equal, within the tolerance the smokes have today |
| Equal pictures | One fixture with every operation, every noise kind, and Displace in Displace: Unreal, Unity, Godot and the CPU give one picture, as a texture and as a material |
| Both edges | Each noise kind × Scale 1, 2, 3, 7, 16 × stretched or not × 1 and 6 octaves: the value at u and u + 1, and at v and v + 1, is equal at 4,000 places |
| Scroll | The picture at the start and after the given seconds is equal |
| Cells | Distances equal a 7 × 7 search |
| Compiler | Step and noise counts of the table in section 1. A graph of 300 nodes gives one result with 8, 32 and 128 registers |
| Broken files | A register, constant row or operation out of range, a loop, a program above the guard: refused with an error, in Core |
| Old noises gone | Stage D: no program of a sample or past asset has an operation from 2009 to 2015, and neither the contract nor the shader knows them. Needed before the first release candidate |
| Speed | `LocalCi measure`: samples of today are not slower in any engine, and the shaders' compile time does not grow noticeably |

**If compile time grows:** Gabor goes first out of the materials' shader and stays in the bake. A large body in this loop
once cost minutes (#195). Stage N found Gabor small as a loop, so this is not expected.

**As built, stage B** (`Converter/Cpu/PixelProgram*.cs`, test `--pixel-programs`): it took the place of the old
writer at the join. `Tests/Fixtures/Procedural/PixelPrograms.json` holds its programs of all samples, past assets and modules.

- All kinds of nodes of today have a lowering. The new ones (Displace, Curve, many-key ramp, Noise, Curl, Scroll) can be compiled, so
  stages C and D only add the nodes.
- The costs of the table in section 1 come out exactly. The 479 pictures of the samples, past assets and modules need at most
  21 steps and 4 registers.
- More than 32 values: eight random graphs with more than 32 values alive run 1.0 to 2.0 times their steps with 32 registers. A picture that
  does not fit even so is refused with an error.
- A wired *From* and *To* of Smoothstep that are equal while playing give 0, not a hard step. Fixed values keep the hard step.
- Results are limited to ±65504. So Power with a negative exponent near 0, or a particle's whole number above that, is
  smaller than before.

**As built, join, on the CPU:** the 479 pictures before and after differ by at most 0.000011. They are 32 different programs, so 306
more were compared: each kind of node of today with six sets of values. They differ by at most 0.00002, except the two cases beyond
±65504. A value that a wire writes while playing gives the picture of the same value saved, for each of the 27 kinds that have pins.

**As built, the costs in the editor** (test `--procedural-graphs`): the total stands above the picture in the Inspector, for Stack and
Nodes. The marks stand on the cards and chips of Stack and under the pictures of Nodes; a chip shows its node that runs most.
*Make this a texture* moves the picture's nodes into a new Procedural Texture of the material's resolution, with their pins and
wires, and leaves one Texture Sample in the material. It is one undo step. Unused nodes that a texture cannot have stay in the
material. It is not offered if the picture reads the particle, the scene or a texture, or if no node or slot is left.

**The proof:** the dark flame from the reference video, built from nodes a user has: Stripes → Curve, displaced by Perlin
noise; that picture is the map that displaces Worley cells; a Linear gradient → Curve is the mask; a Color Ramp with
more than three keys gives the dark core and the bright rim.

**As built, stage H** (samples `DarkFlame` and `ToonFlame`, `FlamePicture.cs`, page `docs/site/flame-picture.md`): two graphs with the same
shapes out of nodes that a user has. *Soft* has fBm layers that fray the edges, a rim that fades out and a dark core; *Toon* has a Step ramp of
flat colours. Two layers rise at different speeds, and the picture repeats after 3 seconds. The user liked both looks. Then two things were refined:

1. **The lower half stays filled.** The flame split because its Displace read below the bottom edge, where the thin top of the next tile is. The
   mask of the displacements is now 0 at the base, and a smaller body, the heart, is a lower limit for the brightness (Max). Before, *Toon*
   had a gap between dark parts in 36 of 60 pictures of the loop, now in none; *Toon* has no bright rim inside, *Soft* at most 8 of 128 × 128 pixels (116 before).
2. ***Soft* has fewer thin bright lines and more dark area:** the bright share went from 28 to 22 %, the dark share from 34 to 45 %.
3. **Small flames have their own picture.** The large one shrunk to veins and specks on them. A texture is drawn once for each effect, so a
   particle cannot hand it a coarser scale; the second picture has one noise, 256 pixels, and its drawing is estimated at a tenth (*Toon*) to a twentieth (*Soft*) of the large one. They stand on a ring around the foot.
4. ***Toon* ends in short tongues** instead of a round bottom: a Displace bends the line at which the foot is cut, within the lowest 6 % that the test leaves out.

To try when an engine shows them, not before: (a) *Toon*: the foot is a wavy cut without the bright rim. Let the flame start a little below
the ground, so the floor cuts it and both rims run into the floor; without a floor the tongues need their rim. (b) *Soft*: the small flames are
flat and pale beside the large one. A hint of the dark core and the bright rim would make them the same fire.

`--flame-samples` checks the pixels of both every 0.05 s: no gap, no rim inside, the right way up, nothing cut off at the top edge, and the
end equal to the start. V is 0 at the top of a picture, so the graph turns the UV over once at its start.

## 8. Questions for the user

**All six were answered on 2026-12-22: (a), as recommended.**

**Q1. How does Displace get its picture?** (a, recommended) At a moved UV, never baked automatically; (b) baked above a cost.
Why: exact, works in materials, and nesting costs nothing extra.

**Q2. What happens with a Scale that is not whole?** (a, recommended) The field takes whole numbers and a wired value is
rounded, so every noise always tiles; (b) a switch *Tiles* that can be turned off. Why: one rule, no seams by accident. The cost: a wire cannot zoom
smoothly. Transform UV still can.

**Q3. What happens above the registers of a material?** A value is computed again. Decided 2026-12-22: 8 registers, measured
(section 4), and no second shader with more: that would double Unreal's 24 materials.

**Q4. Do all fifteen formulas go into materials too?** (a, recommended) Yes, with the cost shown, and Gabor only in textures if
the shaders compile too slowly; (b) the heavy ones only in textures from the start.

**Q5. May the script convert the old noise nodes in the frozen past assets once?** (a, recommended) Yes. Their recorded results
change, because the noises look different; the tests record them anew; (b) no, take these files out of the test. The answer to P4
covered one other change only.

**Q6. The largest Procedural Texture?** (a, recommended) 8,192 with the memory shown; (b) 4,096.
