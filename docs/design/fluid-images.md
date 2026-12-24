# A fluid or a texture as pictures (#400, #425)

Status: design (2026-12-23). Section 9 was decided by recommendation and in part shown to the user on 2026-12-23, no objection. Built: the writer of the files (section 6), and
the pictures from Godot with the window and MCP (section 3), the pictures of a Procedural Texture and the way into the sprite editor
(section 10). Pictures of a fluid from Unity and Unreal, and sending the sheet to the engine (section 7), are open.

A fluid that looks right can be written out as pictures that follow each other: one PNG for each frame, or one sheet with all
frames as tiles. The sheet plays on an ordinary sprite, so a heavy fluid becomes a light effect.

## 1. What the user does

1. Right-click the fluid's card (on the Local Field screen, in the Local Field graph) and choose **Write pictures...**
2. Change what is needed, press **Write**. A bar shows the progress; **Cancel** leaves no file. (A small preview in the window is
   not built.)
3. Press **Open in the sprite editor** (section 10). *Make a sprite of it*, which would make a CPU Particle at once, is not built.

| Setting | At first | Range |
|---|---|---|
| Output | One sheet | One sheet / One file for each frame |
| Picture size | 256 x 256 | 16 to 2,048 a side; the sheet at most 8,192 a side |
| Frames | 64 | 1 to 512 on a sheet, 1 to 4,096 as files |
| Length | 2 s | more than 0, up to 30 s |
| Start | 0 s | 0 to 30 s: skips the time in which the fluid fills |
| Loop | Off | Off / Soft |
| Look from | Front | Front, side, top. A Fluid 2D has one side only. "As the preview looks now" is not built: the editor does not know the engine's camera |
| Alpha (folded) | Straight | Straight / Premultiplied |

The frame rate is frames divided by length and is only shown (64 in 2 s = 32 a second). Two settings that give a third would
otherwise contradict each other. The number of tiles in a row is chosen by itself and shown ("8 x 8, 2048 x 2048").

## 2. What is there already

| Part | Use |
|---|---|
| Preview pictures (`preview-pictures.md`) | An engine draws the open effect at given times in a world of its own, with exact steps of 1/60 s, without touching the preview. Godot only; JPEG of 8 bits, no alpha, at most 16 pictures in one message of 1 MiB |
| Sprite animation (`SpriteAnimationData`, `sprite-materials.md`) | Plays cells of a sheet, loops, blends two frames. At most 512 cells and 8,192 pixels a side |
| `PngWriter` | 8-bit RGBA, used by the Flow Map bake |
| The Fluid 3D shaders as C++ (#349, `fluid-3d-light.md` section 6) | A tool for tests: simulates and draws one Fluid 3D on the CPU |

## 3. Who draws

**The connected engine, through the preview pictures.** The editor has no renderer of its own and gets none.

| | Connected engine (recommended) | Without an engine, on the CPU |
|---|---|---|
| Fluid 3D | yes | yes, from the shader's own text (#349) |
| Fluid 2D | yes | no: its shaders have no CPU form yet |
| World Field forces (wind) | yes | no: the CPU form answers 0 |
| Same picture as the preview | yes, it is the same program | up to rounding |
| Same picture on every PC | nearly: GPUs round differently | yes |
| Time, 64 frames of 64³ in 2 s | not measured; the simulation plays about as fast as in the preview | about 40 s (0.2 s a step x 120, about 0.2 s a picture) |
| Needs | an engine that is connected | the simulation inside the editor's native library, one fluid at a time |

The issue recommended the CPU. That is turned round here: only the engine draws both fluids with everything that acts on them,
and there is then one way to maintain. The CPU way stays possible later for work without a screen; it would feed the same
writer (section 6), which does not know who drew.

### The request

`preview_pictures` grows; no second request type:

- `format: "rgb16f"`: linear light, not cut at 1, zlib over half floats. Needed for bright fire and for alpha.
- Two draws of the same step, one before black and one before white; the engine sends both. The editor makes colour = the black
  picture and alpha = 1 - (white - black). This is right for every blend mode, and no engine has to say what it leaves in the alpha
  of its target.
- `view`: an orthographic box in place of `camera`. *Front* is exactly the front of the fluid's box, so a sprite as wide and high
  as the box lies exactly where the fluid was. The volume shader draws orthographic views already (`fluid-3d.md` section 5).
- The reply comes picture by picture, in order. The limit of 16 times belongs to one contact sheet, not to this.
  That gives the progress, keeps each message under 1 MiB (a picture is cut into strips of rows) and makes Cancel simple: a cancel message, or the end of the connection, stops the engine before the next picture.
- The fluid runs once from time 0 to the end; pictures are taken on the way. Times are rounded to 1/60 s as before.

**Only the fluid is in the picture.** The editor sends a copy of the effect in which nothing but this fluid is drawn. Everything
still runs, so wind from other cards still pushes it. The user's effect is not changed. `preview-pictures.md` has the messages.

**The fluid's Draw Matrix is left out**, so the editor knows where the box stands. The simulation does not change by that, with one
exception: World Field forces push where the box is. If the fluid has such forces and more in its Draw
Matrix than the Owner Matrix, the result says that the wind at the effect's origin was used. A Spawnable Group around the fluid plays once, from the start of the effect and at its origin (its Spawn input is wired to On Start in the copy that is drawn), whatever spawns it in the effect. Nested groups too.

**Light.** With the light of #349 the direction of the light is fixed in the pictures. The pictures use the fluid's *own light* if
the card has one, and otherwise the light of the preview pictures' world. The dialog says so in one line.

The exposure of the camera is not in the pictures (no tone curve, exposure 1).

## 4. Colour and alpha

The engine gives, for each pixel, light `C` (premultiplied, linear) and cover `a`. Fire has much light and little cover, so
`C` is often larger than `a`. Smoke with an opacity below 1 has this too: `Fluid3DVolume.lsl` scales only the alpha by the
colour's opacity, not the light. An ordinary PNG with straight alpha can not say that: its colour would have to be above 1.

The writer keeps the light right, always:

- **Brightness** `s`: one number for all frames, at least 1: the brightest value of the whole sequence. One number, because one for
  each frame would flicker. It is written into the description, and *Make a sprite of it* puts it into the particle's colour.
- **Straight**: alpha' = max(a, brightest channel of C / s), colour = C / (s x alpha'). Drawn with the ordinary alpha material and the
  colour times `s`, the light is exactly `C`. The only thing that changes: behind bright fire the background is covered a little
  more than it was, by at most C / s. With an additive material the picture is exact.
- **Premultiplied**: colour = C / s, alpha = a, both unchanged. For materials that say they want it. LIBERA's own Sprite material
  uses straight alpha, so *Make a sprite of it* is offered for straight pictures only.
- Colours are stored as sRGB, alpha linear. For *Premultiplied* the multiplication happens in linear light, before sRGB.
- Pixels without cover take the colour of the nearest covered pixel. Otherwise filtering mixes in black and gives a dark rim.

`s` costs precision: at s = 8 the steps of dark colours are larger, but sRGB keeps them small where the eye sees them. EXR
would keep everything; it is left out at first (section 9, question 2).

## 5. Loop

**Soft** draws a quarter more frames and blends them over the start: with N frames and K extra,
frame i (i < K) = mix(source N + i, source i, i / K). Frame 0 is then the picture that follows the last one, and frame K is
untouched, so nothing jumps, neither at the seam nor at the end of the blend. The mix is made on premultiplied light.

It works for smoke, fire and water that keep going. For a single explosion it is wrong: the dialog says "for a fluid that keeps
going". Start should then skip the time in which the fluid fills.

## 6. The files (built)

`Editor/Services/Bake/PictureSequence*.cs`, no user interface, no engine, no graph:

- **Names.** Files: `Smoke_0000.png`, `Smoke_0001.png`, ... Sheet: `Smoke_8x8.png` (columns x rows). Beside them `Smoke.pictures.json`: size,
  frames, columns, rows, frames a second, loop, alpha, brightness and the list of files. Characters that a file name can not
  have become `_`.
- **Place.** The user picks a folder; at first `<project>/Baked`, as the Flow Map bake does.
- **Writing again.** Without *replace* nothing is overwritten. With it, exactly the files named by the old description are replaced
  or removed, so a shorter sequence leaves no old frames behind, and no other file is ever touched.
- **Cancel or an error** leaves the folder as it was: everything is written under temporary names first.
- **Sheet.** The number of columns gives the smallest larger side; then the fewest empty tiles. Frames go left to right, top to
  bottom. Empty tiles are transparent.
- **Border.** On a sheet the outermost pixel of each tile is transparent, because filtering reads half a pixel into the neighbour.
  The result says when the fluid reached that border, so the dialog can say "the fluid is cut off at the edge".
- **The sprite.** The description gives the `SpriteAnimationData` for the sheet: cells, frames, rate, loop.

All frames are kept as half floats until the brightness is known: 64 frames of 256 x 256 take 32 MiB, 512 frames of 362 x 362 on
the largest sheet 512 MiB. More than 2 GiB is refused before anything is drawn, with a sentence that says what to lower: 256 files
of 1024 x 1024 are the most at that size.

## 7. From the file to the sprite

Sprites take their texture from the engine's assets, never from a file of the editor (`sprite-animation.md`).

- Unity and Godot import a PNG by themselves when it lies in the project's folder. Unreal needs an import.
- **Where the project lies** is said by the engine when it connects (`hello.projectFolder`). The window proposes
  `LiberaPictures` in it (Unity: `Assets/LiberaPictures`) when exactly one engine is connected and the folder is a project
  on this computer. The folder that the card used last comes first, and an effect that itself lies in a Godot or Unity project
  keeps its `Baked`.
- **The import is asked for** (#450): the editor writes the PNG into the project and sends `asset_import` with the file; no picture goes
  over the connection. The plugin imports it and answers with the asset's path. A new sheet is sRGB, straight alpha, clamped and
  not scaled. An asset that was there keeps the settings the user gave it, and gets the new picture.
- Unreal: `/Game/LiberaPictures/<name>`, not saved: the user saves it like every new asset. An asset of that name which came
  from another file is not replaced.
- Only a sheet with straight alpha is imported, not single pictures. When the import fails, the files are written all the same and the window says why.
- The sprite: one particle, life = the length, size = the size of the box, Frame blending on, the brightness in its colour.

## 8. Steps

1. **The writer** and its tests: built.
2. **The engine's pictures**: the larger request, Godot first, then Unity and Unreal; the dialog, the progress, MCP
   (now `libera_write_pictures`). The command line has no engine, so it can not draw; it follows only if the CPU way is built.
3. **To the sprite**: built (#425, #450).
4. **Later, each an issue of its own**: a whole effect with particles (the request can do it, the box and the light need thought);
   movement between frames (motion vectors) for fewer frames; EXR.

Checks for step 2: smoke, fire and water from Godot; the fluid drawn live over a coloured background and the sheet drawn on a
sprite over the same background, compared; a loop played over its seam.

## 9. Questions and decisions

Decided on 2026-12-23 by the recommendation, by the coordinator. The last column says which of them were **shown to the user on
2026-12-23, no objection**. The others the user has not seen; they stay decided by recommendation. All can still change.

| # | Question | Decision for now (= the recommendation) | State |
|---|---|---|---|
| 1 | Should the connected engine draw the pictures, or the editor by itself without an engine? | The engine: it can do both fluids and shows the same as the preview. An engine must then be connected | Shown to the user on 2026-12-23, no objection |
| 2 | Fire is brighter than a PNG can hold. Is a PNG plus one brightness number enough, or is EXR needed from the start? | PNG plus the number. LIBERA's sprite sets it by itself. EXR later, if another program needs it | By recommendation |
| 3 | Are 64 frames of 256 x 256 in 2 seconds, on one sheet of 2048 x 2048, a good start? | Yes. It takes 16 MiB in the engine, or 4 MiB compressed | Shown to the user on 2026-12-23, no objection |

## 10. A Procedural Texture, and the sprite editor (#425, built)

The same window (`WritePicturesWindow`), settings, writer and MCP tool. `PictureWriting` chooses who draws.

- **The editor draws a texture itself** (`ProceduralPictures`), with Core's pixel evaluator, the reference of the shaders and the one its previews use. A texture can hold no
  node that needs more: Core refuses particle values, Sprite Time, texture slots and depth fades there; those belong to materials.
  Wired inputs (`stage_*`) have the values on the card, and the window says so.
- **Time.** Frame k of n is drawn at start + k x length / n, not rounded: there are no steps. No time in the program: one frame.
- **A picture that fills its tile.** A fluid's tile has an empty border of one pixel. That would draw a frame around a texture that
  goes up to its edge. Such a picture is drawn one pixel smaller on each side, its outermost pixels are repeated in this
  **gutter**, and the sprite's cell is cut inside it. So the sprite shows the whole picture in its right size, and filtering
  never reads a neighbour. A picture that ends before the edge keeps the whole tile.
- **A dark frame** needs a cell that shows nothing: Core and the engines refuse a frame without a cell, and that stays. The sheet has
  an **empty tile** (on at first for a texture), which becomes the cell *Dark*. The sprite editor also finds an empty place in a sheet
  of other origin, on its grid.
- **The settings stay with the card** (`editor.pictures`, a value of the editor that no package reads), one undo step. The folder is
  relative to the project where it can be. A copy of the card starts with its own name, so it does not replace the first one's files.
- **The timing stays** when the same pictures are written again in the same number: known by the name of the sheet, in the open
  sprite editor or in the sprite of the effect. The cells keep their ids and follow the new tiles.
- **The texture.** Written into the project of a connected Godot or Unity, the PNG has a known asset path, and the sprite editor
  chooses it. In Unreal it is the path that the import answers with (section 7).
- **Drawn in blocks of 16 lines**, on all cores, whatever the shape (#450). Pictures that were not square were drawn pixel by pixel before. Measured on 2026-12-24
  (`CommentImageSmokeTests --write-pictures-timings`; another program used a little of the CPU at the start, so read the times as about right):

  | One picture | In lines | Pixel by pixel | 64 pictures, with the PNG |
  |---|---|---|---|
  | 256 x 256 | 1.1 ms | 1.7 ms | 0.55 s |
  | 512 x 256 | 1.7 ms | 1.5 ms | 0.81 s |
  | 512 x 512 | 2.8 ms | 3.1 ms | 1.62 s |
  | 2048 x 1024 | 10.2 ms | 17.7 ms | not measured (one: 0.19 s) |
  | 2048 x 2048 | 17.8 ms | 33.3 ms | not measured (one: 0.36 s) |

  Large pictures are drawn in about half the time; small ones hardly differ. Most of the waiting is not the drawing: 64 pictures of
  512 x 512 take 0.2 s to draw and 1.6 s in all.
