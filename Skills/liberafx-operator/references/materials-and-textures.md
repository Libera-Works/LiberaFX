# Materials and textures

## Textures

- Connect Procedural Texture or Engine Texture outputs to Procedural Material `texture0`, `texture1` and so on (one pin for each Texture
  Slot, 0 to 31, that its nodes read; an export takes at most 12 different textures, limit `material-textures`)
  (sampled inside the material), or use an engine material, and connect the material to the renderer's Material pin.
  Flipbook/sprite animation is read by the material from system channels; do not try to wire textures straight into a
  renderer.
- **Types of the values in a picture** (#464), inside the graph of a Procedural Texture or Material: a pin is a `Float`
  (a grey, a mask), a `FloatX2` (UV, an offset), a `FloatX3` (a direction) or a `FloatX4` / `Color`. All have four channels
  while the picture is computed, so most inputs take every width; only an input for a direction refuses a number and a UV.
  The output of a maths node has the widest type of its inputs. `libera_graph_describe_node_ports` shows the types.
- **Size of a Procedural Texture**: its parameter `resolution` is a power of two from 16 to 8192 (default 256) and
  costs 8 bytes a pixel: 1024 is 8 MiB, 4096 is 128 MiB, 8192 is 512 MiB, once per playing effect when it moves or has
  a wired pin. Choose the smallest that looks right. The number of image nodes is not limited; the compile error
  `pixel-program-rows` means make a part of the picture a texture.

## Pictures from nodes

- **Noise in a texture or material** (#357): one node, `ImageNoise`; `noise` is its kind (`perlin`, `simplex`,
  `worleyF1`, `voronoiCells`, `voronoiBorders`, `fbm`, `ridged`, `gabor`, `blue`, ...). It always tiles: `scaleU` is a
  whole number of cells, `scaleV` counts only with `stretch` true, and `turnsU` / `turnsV` are whole turns in
  `seconds`. `octaves` and `gain` count for fbm, turbulence and ridged, `noiseDistance` for the Worley kinds and
  voronoiCells, `angle` / `frequency` / `spread` for gabor. Results are 0..1, in the colours and in alpha.
  `voronoiBorders` and `worleyF1` are dark at the border or point: `ImageInvert` gives bright lines. Input `extraSeed`
  with Particle Seed gives each particle its own noise. `ImageCurlNoise` gives a direction in red and green with 0.5
  as "no movement": the map for `ImageDisplace`.
- **Tiles and shapes in a texture or material** (#348): `ImageTiles` (`tiles`: `hexagons`, `bricks`, `triangles`,
  `rhombuses`, `sphere`; `scaleU` whole tiles in a row; `scaleV` rows, only with `stretch` true; `rowShift` for
  bricks; `tileRows` 0 across, 1 up; `lineWidth`, `softness`, `seed`) always tiles. Its output ports are `value`
  (Line), `distance` (0 at the edge, 1 in the middle), `cellValue` (random number per tile), `center` (UV of the
  tile's middle) and `cellUv`.
- `ImageShape` (`shape`: `polygon` or `star`; `corners`, `size`, `angle`, `dent`, `roundness`, `softness`,
  `lineWidth`) has `value` (filled), `outline` and `distance` (negative outside); a polygon stands on a flat side.
  `ImagePolarUV` has `value` (turn 0..1 clockwise from above, distance x `scale`), `angle` and `distance`. Name the
  port as the connection's source port.
- To light whole tiles, connect `center` as the UV of a Ring or Radial. `sphere` = hexagons of one size on a Sphere
  model's UV (10 n² + 2 tiles, n = `scaleU` / 5; before it, `ImageTransformUV` with V scale and V offset 0.5 for a
  Hemisphere). `ImagePolarUV` with `surface` `sphere` measures along the ball (1 = opposite side); its input `center`
  takes the place of `centerU` / `centerV`. Sample `HitShield`: Signal `ShieldHit` with a world position starts a wave
  over the tiles. The Worley and Voronoi kinds of `ImageNoise` have `cellValue`, `center` and `cellUv` too.
- **Lines with a core, rim and light** (#405), in a Procedural Texture only: `ImageDistanceToLines`. `strips` is
  `[{"points":[[u,v,width,lightFall],...],"closed":false,"set":0}]` (light fall 1, closed and set may be left out;
  width 0 is a hairline end; a branch is a strip that starts at a point of another one). `corners` is `sharp` or
  `round`, `reach` the largest distance. Outputs `value`, `distance1` to `distance3` (sets 0 to 3) and `all`: 0 on the
  edge, positive inside, negative outside, in picture widths. Feed one to `ImageColorRamp`: light below 0, rim around
  0, core above. At most 4,096 pieces a node. In a material, sample the texture.
- A word or a logo (#467): `linesFrom` = `pointSet` and `pointSet` = a Point Set with curves (a Text with `points` =
  `curves`, a Procedural Spline, or a library of one) in place of `strips`. `seenFrom` is `front`, `side` or `top`,
  `margin` the free edge, `width` the width of all lines; corners are always round. The distance is to the outline, so
  the inside of a letter is negative too.
- Keep the texture of lines still (no time, no wired pin): then it is computed once, at the engine's import or by the
  first effect, and shared. With time or a wired value every playing effect computes its own. Motion, colour and
  fading belong in the material.
- **A pattern that grows** (#542: frost, spots, cellular automata), in a Procedural Texture only: on `ImageResult` set
  `repeat`, wire `start` (the picture before the first step) and `next` (one step), and set `repeatSteps` (to 100000; it ends
  early when nothing changes), `repeatCells` (4 to 256 a side), `repeatMirror` (`none`, or `sixFold`: hexagons, `repeatCells`
  from the middle to a tip, a twelfth is calculated), `repeatOutside` (`repeats` or `start`) and `repeatPictures`. In `next`,
  `ImageLastPicture` reads one cell of the step before, `cellsRight` and `cellsUp` beside this one, without wires; for `color`
  it reads the finished picture at `uv`, `betweenCells` `blend` or `nearest`. Its output `number` is the number of the picture
  that is being made, for example for a noise's `seed` in `start`; its input `picture` chooses one at the end. `x` to `w` give one
  channel, and only what is read is kept. The steps run at export and in the editor, never in a game: Time and wires
  from the effect graph are refused in `start` and `next`.
- **Colour, curve and displacement in a picture** (#356), inside the graph of a Procedural Texture or Material.
  `ImageColorRamp`: the first key is `lower` with `startRed`..`startAlpha`, the last is `upper` with
  `endRed`..`endAlpha` (these can be pins), and `keys` holds any number of keys between them:
  `[{"position":0.5,"color":[1,0.5,0,1]}]`. `between` is `smooth`, `linear` or `step` (flat colours, for a toon look).
  `ImageCurve`: `curve` is a list of keys
  `{"time":0..1,"value":n,"interpolation":"cubic|linear|constant","in":slope,"out":slope}` that every channel goes
  through; `outside` is `hold` or `repeat`. `ImageDisplace` moves the picture on `picture` by the map on `map`: a map
  of 0.5 moves nothing. `mask` weakens it by place, `strength` is in UV, `readMapAs` is `amount` (red, along
  `direction` in degrees) or `vector` (red and green). Without a picture it gives the moved UV.

## Only in a material

- A Procedural Material's **RGBA output** (Result card) maps R, G, B, A each to an operation's channel or a constant (signed allowed): what a Render Target slot takes.
- Add Node offers the preset **Distortion Ring (built-in)** (`builtin:distortion-ring`: ring offset × Strength ×
  particle alpha in RG; Radius 0.65, Width 0.25, Strength 0.03 are material inputs), and **Glowing Line** for ribbons
  (`builtin:glowing-line`) and for sprites (`builtin:glowing-line-sprite`): white core, light color, full color, soft
  edge. Set its Line color, keep the ribbon's RGB at 1 and fade with the alpha.
- **Glow at the rim** (#410), in a Procedural Material only: `ImageFresnel` gives 0 where the surface faces the camera
  and 1 at its rim. `exponent` 0.01 to 100 (3; higher is thinner), `glow` `rim` or `middle` (inverted). Put it on a
  round model or metaballs: on a camera-facing sprite or a flat ribbon it is nearly 0. Feed it to `ImageColorRamp`, or
  multiply alpha by it.
- **Light that a material paints itself** (#490), in a Procedural Material only: `ImageSurfaceNormal` gives the
  direction in which the surface faces, -1 to 1: `space` `world` (X right, Y up, Z forward) or `camera` (right and up
  in the picture, Z towards the viewer; for a rim on one side or for bending). A `Dot` with the direction to the light
  into a Color Ramp gives a light and a dark side, and hard steps give toon tones.
- **Toon look** (#346): the group *Toon Shading* (module `34600000-0000-4000-8000-000000000001`) in the graph of a picture, for a sprite and for
  a fluid alike. `Density` takes how thick the smoke is, `Color` goes to the result; blend `masked` cuts hard. Smoke of a Fluid 2D:
  `ImageTextureSample` (bound to `FieldOutput`) → `ImageChannel` 2 → Toon Shading. Do not build the steps of light by hand.
- **Soft particles** (#169): in a Procedural Material, **Depth Fade** (`ImageDepthFade`, `fadeDistance` in metres) and
  **Camera Fade** (`ImageCameraFade`, `fadeStart` and `fadeLength` in metres) give 0..1; multiply alpha by them
  (TextureSample → AlphaMask with Depth Fade × Camera Fade). The editor preview shows 1 (no scene); engines read their
  depth texture (Unity URP needs Depth Texture on). Only the material has these fades: for
  a plain sprite that fades, connect a Procedural Material with a white Constant (`ImageConstant`). The old renderer parameters
  `softDistance`, `cameraFadeStart`, `cameraFadeLength` do not exist any more (#647).
- **Light that ignores the exposure** (#284): `ImageExposureCompensation` in a Procedural Material, last before the
  output, with `exposureCompensation` 0 (follows the camera's exposure, default) to 1 (looks the same at every
  exposure). It changes the picture in Unreal and Unity URP (Post Exposure), not in Godot. Sample:
  `ReferenceMagicFire`.

## The whole screen

- **Post process** (#526): an effect never changes the screen itself; it gives values. Add an `OutputProperty` node at
  the top of the Effect Graph with one of these names (the name sets the type): `PostProcess.RadialBlur.Strength`,
  `.RadialBlur.Center` (World Position; without it the effect's place), `.ChromaticAberration.Strength` (0 to 0.05),
  `.Negative.Strength`, `.Vignette.Strength`, `.Flash.Color`, and once for the effect `PostProcess.Weight`,
  `.FalloffStart`, `.FalloffEnd` (metres from the camera), `.FadeOffScreen`, `.Priority`, `.Override`. 0 = no change;
  wire curves or time into them. Another name that begins with `PostProcess.` does not compile. Exposure, colour
  grading and bloom belong to the game: give an Output Property with a name of your own. The game places one **LIBERA
  Post Process Controller** in its scene, else nothing is seen. For several places of the blur use the Radial Blur card and not `.RadialBlur.*`. Place and order are set on the engine's own asset
  (docs/site/engine-integration.md#post-process). Sample: `libera_create_particle_sample` style `HitFlash`.
