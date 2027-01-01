# Visual checks: decals, soft particles and HDR ribbons (#175 box 7, #223)

**Since #602 each of these questions is one shared test for every engine:** `Tests/Engines/decal_box.py` (decal), `soft_sprites.py` (soft and
built-in sprites, water), `bright_color.py` (HDR colours), `sprite_order.py` (sort methods). The hand-written tests named below are gone; the numbers
of 2026-12 stay as a record of how the rules were found.

Fixture: `ParticleSamples.DecalSoftVisualCheck` (test-only, not a bundled sample), written by
`--visual-check-fixtures DIR` (`visual-check.lfxp`). The fixture's own CPU sprites are checked alive in Core when it
is written.

## Decal orientation and default material (top-down capture)

- A Direct Decal Renderer (box 2 × 0.5 × 0.5 m, no material) at effect (−2.5, 0, 0).
- A flat procedural Box model with the same footprint at (+2.5, 0.03, 0).
- Both are turned 30° about Y by their Draw Matrix.
- The check compares their footprints' principal axes in one orthographic top-down image, so no per-engine axis
  convention enters it. A flipped Z shows as −30° against +30°.
- Requirements:
  - the decal footprint exists (the default decal material draws);
  - its angle is within 8° of the marker's;
  - its elongation is above 2.

## Soft particles (side capture)

- Twin sprites, 2 m across, centred 0.4 m above the ground at effect z = −6, so they cut it:
  - soft: Depth Fade 0.6 m;
  - hard: Depth Fade 0.0001 m.
- Lift = sprite luminance minus the ground's at the same height.
- Requirements:
  - at 3 cm above the ground, soft < 0.6 × hard;
  - at 0.8 m, soft > 0.8 × hard.

## Built-in sprite material (#219, side capture from the other side)

- At effect z = +6, seen from (0, 1.2, −2) towards (0, 0.4, 6), with no Material connected:
  - built-in soft: Soft distance 0.6 m, x = −1.5;
  - built-in hard: both fades off, x = +1.5;
  - camera fade: Camera fade start 0, length 20 m, x = +4.5 (about 9 m from the camera).
- Requirements: the soft / hard ones as above; at 0.8 m the camera-fade one is between 0.1 and 0.85 of the hard one.

| Engine | Built-in soft | Camera fade |
| --- | --- | --- |
| Godot (mobile, forward_plus) | Pass: soft 0.18 against hard 0.42 near the ground; 1.00 = 1.00 at 0.8 m | Pass: 0.71 of the hard one (sRGB capture) |
| Unreal Engine 5.9 (D3D12) | Pass: soft 0.230 against hard 0.628; 0.601 = 0.601 at 0.8 m (regenerated `M_LiberaSprite_*`, second run from the saved assets too) | Pass: 0.277 against 0.601 (0.46, linear HDR) |
| Unity 6.3 URP (DBuffer) | Pass: soft 0.282 against hard 0.792; 1.000 = 1.000 at 0.8 m; the same at render scale 0.5 | Pass: 0.459 of the hard one (9.2 m / 20 m) |

The Unity check now sets the camera's aspect to the capture's. Points are measured after the capture hands the camera
back to the screen, whose batchmode aspect differs. Without this, the camera-fade sprite at x = +4.5 was sampled
outside its quad. With the fixed aspect, the procedural side view reads soft 0.094 against hard 0.266 near the ground
and 0.365 = 0.365 at 0.8 m; the points moved, the pass/fail rules did not.

## HDR ribbon colours (#223, top-down capture)

- Two Direct Ribbon rings (the closed Point Order of a Disk's rim: radius 1 m, 0.3 m wide, lying flat with fixed up Y,
  so no camera enters the geometry; no material) at effect (∓1.5, 0.5, +10): Tint (4, 2, 1) and Tint (0.5, 0.5, 0.5).
- Read: the mean colour of 7 × 7 pixel patches on the four points of each rim, in linear values.
- Requirements: the gray ring shows and is neutral; the HDR ring is 6.5–9.5, 3.2–4.8 and 1.6–2.4 times the gray one in
  red, green and blue (8, 4 and 2 exactly). A colour clamped to white would give 2, 2 and 2.
- How each engine keeps it:
  - Unreal: the dynamic mesh's vertex colour is 8-bit (`FColor`). The exact colour travels in two float UV channels,
    UV2 = (r, g) and UV3 = (b, a), and the material of LIBERA FX reads them (then `M_LiberaRibbon`, since #647 the Procedural Material master). Two float UVs rather than an 8-bit colour plus a
    float intensity (RGBM): no quantisation of hue at any brightness and nothing to decode beyond an append, at 16
    bytes a vertex. UV1 stays the ribbon UV (Procedural Materials read UV1.x elsewhere). The 8-bit vertex colour keeps
    the colour clamped to 0–1 for materials that read Vertex Color.
  - Unity: `Mesh.SetColors(List<Color>)` stores float colours, and `LiberaGeneratedTexture.shader` multiplies them
    unclamped: no change was needed; the check proves it. The capture is half-float with URP HDR on.
  - Godot: `ARRAY_COLOR` is RGBA8 and the dynamic upload packed it to 8 bits. The ribbon mesh now also carries
    `ARRAY_CUSTOM0` as RGBA float, and the built-in ribbon material is a small unshaded spatial shader (it replaced the
    vertex-coloured `StandardMaterial3D`; same blend, cull, texture repeat and emission settings) that reads it. The
    capture uses a linear tonemap with exposure 0.2, so the HDR ring stays below 1 on screen. The Mobile renderer's
    3D buffer holds 0–2 (Godot's limit for every material), so there the expected ratios are 4, 4 and 2.
- Measured 2026-12-15: Unreal 8, 4, 2 exactly (two runs: the regenerated `M_LiberaRibbon`, then the saved copy);
  Unity 6.3 URP 8, 4, 2 exactly (no runtime change); Godot Forward+ 8.00, 4.02, 2.02; Godot Mobile 4.02, 4.02, 2.02.

## Particle sort methods (#226, front capture)

- Eight particle systems in a row at effect y = 20 (out of the other views), x = −7 … +7 every 2 m: CPU and GPU, each
  with Sort particles No, and View depth with Exact, Cells (4 per axis) and Buckets (16). Each is two alpha-blended
  sprites (alpha 0.5, built-in sprite material) on one line of sight: a blue one at z = +1 born first and a red one at
  z = −1 born second. The GPU renderers' Fixed box is centred on their pair (extent 1, 1, 1.5 m).
- Camera: orthographic at effect (0, 20, 12) looking along −z, so the blue sprite is the near one.
- Read: the mean colour of a 7 × 7 pixel patch at each pair's centre; margin = blue − red.
- Requirements: the unsorted pairs have margin < 0 (the far red sprite is drawn last and covers the blue one); every
  sorted pair has margin > 0 and more than 0.2 above the unsorted ones (back to front: blue over red); the six sorted
  pairs agree within 0.05 (every method, CPU and GPU, gives the same image). On black, linear blue over red is
  (0.25, 0, 0.5) and red over blue (0.5, 0, 0.25).
- Measured 2026-12-15: Godot Mobile and Forward+ sRGB (0.537, 0, 0.737) for all six sorted pairs and
  (0.737, 0, 0.537) for both unsorted ones (margins +0.200 and −0.200).
- #240 sprite size: every pair's sprites have Size 1.5 on the CPU and on the GPU (GPU `@Size` is the full width in
  metres, like CPU Size). Read: along the pixel row through each pair's centre, the run of pixels that differ from the
  background (read at x = 0, between two pairs) by more than 0.05 summed over R, G, B. Requirements: every pair is
  1.5 m wide (the projected width of x ± 0.75, within 3 px or 10 %), and the widest CPU pair and the widest GPU pair
  differ by at most 2 px.

## Water and what stands in it (#470, front capture)

- A box of still water (1 m, half full, 32³ cells) at effect x = −40.5 … −39.5, z = 0 … 1. White sprites of 0.16 m at height
  0.25: before the water (x = −40.25, z = −0.1), 15 cm deep in it (x = −40, z = 0.15), behind it (x = −39.75, z = 1.2). The test
  adds a black box of 0.1 m before it (x = −40.4, z = −0.1). One more white sprite stands at x = −30, z = 1.
- Camera: perspective, 60° vertical, at (−40, 0.25, −2) looking along +z; then the same at x = −30, where no water is seen.
- Read: linear luminance; a sprite's part is (sprite − water) / (1 − water), with the water read at x = −40.125.
- Requirements: the water shows; the black box is darker than 0.2 of the water; the part is above 0.9 before the water, 0.2 to
  0.55 in it (0.38 by the rule) and below 0.05 behind it; without water the sprite is above 0.9.

## Results (2026-12-15)

| Engine | Decal | Soft particles |
| --- | --- | --- |
| Godot (mobile, forward_plus) | Pass: 30.0–30.6° against 30.0°, elongation 4.0 (the Z flip is handled) | Pass: soft 0.168 against hard 0.402 near the ground; 0.366 = 0.366 at 0.8 m (2026-12-17, linear) |
| Unity 6.3 URP (DBuffer) | Pass: 30.0° against 30.0°, elongation 4.00; 5184 px = the 2 × 0.5 m box at 72 px/m | Pass: soft 0.144 against hard 0.397 near the ground; 0.366 = 0.366 at 0.8 m (2026-12-17, linear) |
| Unreal Engine 5.9 (D3D12) | Pass: 30.0° against 30.0°, elongation 4.00; 5184 px; the engine's default deferred decal material | Pass: soft 0.097 against hard 0.383 near the ground; 0.366 = 0.366 at 0.8 m (2026-12-17, linear) |

The Unity check (`LiberaVisualDecalSoftVerification`) saves a URP asset and Universal Renderer under
`Assets/LiberaFxVisualCheckUrp`, with a Decal renderer feature stored as a sub-asset of the renderer and Depth Texture
on, as a user sets it up. `LiberaVisualScene` holds the shared ground, capture and footprint code.

Unity findings (two product bugs, both fixed):

- **Decals were placed but not drawn.** The pooled projector GameObjects carried `HideFlags.DontSave`. In the Editor,
  URP skips a DecalProjector whose GameObject has `DontSaveInEditor`: a plain projector with only that flag draws
  nothing, and the same projector without it draws. `LiberaFxDecalProjectors` now uses `DontSaveInBuild | NotEditable`
  while playing; play-mode objects are not saved anyway. Edit mode keeps `DontSave`. The verification checks the flag.
- **Soft particles never faded under URP.** `LiberaFxSoftParticles` decided "depth ready" from
  `Shader.GetGlobalTexture("_CameraDepthTexture")` at `beginCameraRendering`, before the render graph publishes it.
  It now reads the camera's Depth Texture setting (camera override, else the URP asset's).
- `Tests/Engines/gpu_decals.py` now also looks at pixels. Using the same saved URP, it views the 16 decals top-down;
  they make one strip, 99 144 px, 0.0°, elongation 8.5, as expected for 8.5 × 1 m.

Unreal check (`Libera.Runtime.VisualDecalSoft`, `-LiberaVisualCheckFixtures`, PNGs with `-LiberaVisualCheckOutput`):
an isolated game world with a black default-lit receiver ground and orthographic and perspective SceneCaptures. Every view is
read from **Scene Color HDR**. Until #282 the world had no lights and the decal was read from Base Color; now it has
the one directional light of every engine's check (below). A decal without an Engine Material draws with the shipped
`M_LiberaDecal` (#282): Decal Color times a Texture parameter, which holds one white texel, so the decal fills its whole
box. The engine's own default decal material ignored the decal colour and drew black. No engine adds a shape of its
own to a sprite or decal without a material (#282, the user's decision): the built-in sprite is an untextured quad and
the built-in decal the whole box, both in the colour; a round look comes only from what the effect wires.

Later Unity additions:
- The check also asserts the fixture's red decal tint. The mean decal colour is (0.78, 0.09, 0.09).
- The side view also runs at URP Render Scale 0.5: soft 0.027 against hard 0.067, and 0.129 = 0.129. Under URP,
  `LiberaSceneView.hlsl` loads the depth at the fragment's pixel; the old uv from `_ScreenParams` is unscaled.

## Three-engine image comparison (#279)

The particle data is checked equal across engines by the engine-parity suite, but the final picture (tonemapping,
colour space, anti-aliasing, filtering, blending order) is each engine's own. After every full engine run
(`Select-Tests --run --include-engines`), `Tools/Compare-EngineCaptures.py` compares images that hand-written tests of the three
engines drew of one scene, pair by pair. The shared tests judge their own pictures, so only the scenes listed in
`Tools/engine-capture-pairs.json` are left. It only reports; it never fails a run.

- Images: a test saves each view under one name in every engine. Godot is compared on Forward+.
- Output, under `<work>/captures/diff/<comparison>/<image>/`: each engine's image and a difference image per pair
  (black where they agree, red to yellow to white where they differ, ×4). Numbers per pair: the share of pixels whose
  largest channel differs by more than 16/255, the mean difference and the largest one (0–255). The table is printed
  at the end of the run and written to `captures/diff.md` and `captures/diff.json`; the change since the last full run
  is a column, and a share that grew by 2 points or more is marked `!`.
- Settings made alike as far as each engine allows (recorded here; the differences that remain are listed per image in
  the pairs file):

| | Unreal 5.9 | Unity 6.3 URP | Godot 4.8 (Forward+) |
| --- | --- | --- | --- |
| Capture | SceneCapture2D into PF_FloatRGBA (linear), Scene Color HDR | camera into an ARGB32 render texture (sRGB) | the window's viewport (sRGB) |
| Colour space | linear | Linear project (#282; staged projects are switched, a Gamma project showed linear colours unconverted) | linear |
| Scene (#282) | empty and black: a receiver ground of albedo 0 and Specular 0, one directional light straight down (π lux, no shadows), no sky light, manual exposure | the same: ground albedo 0 with specular highlights and environment reflections off, light intensity 1, ambient black, reflections 0 | the same: ground albedo 0 with specular disabled, light energy 1, Environment: black background, no ambient or reflections |
| Cameras (#282) | sort view OrthoWidth 11 m × 16:9; side views FOV 60° vertical (Unreal's angle is horizontal) | the same | the same (`size` is the height, `fov` vertical) |
| Tonemap | none (before tonemapping) | none (camera post-processing off) | linear, exposure 1; the ribbon view reads exposure 0.2 |
| Anti-aliasing | off (TAA, AA show flags) | none | none (MSAA, FXAA, TAA off by default) |
| Bloom, fog, eye adaptation | off (show flags) | off | off |
| Written as | linear float → sRGB, clamped at 1 | as read | as read |
| HDR ribbon preview (#282) | linear / 4 → sRGB | linear / 4 → sRGB | the exposure-0.2 image rescaled to linear / 4 → sRGB |

- **A film or a picture of the three engines side by side** (#488) uses linear half floats in every engine, written as sRGB in one way: Unreal
  `SCS_SceneColorHDR`, or `SCS_FinalColorHDR` with `LiberaTestCapture::UngradedColours` (it also turns off the local exposure of the project); Unity an `ARGBHalf` linear target and no post-processing;
  Godot `use_hdr_2d` on the viewport. Measured with FlameInWind, the hottest pixel: 2.299 0.960 0.130 in all three before Unreal's colour
  grading, 2.793 0.886 0.035 after it with Unreal's defaults, 2.322 0.967 0.131 with Expand Gamut and Blue Correction at 0. The two were switched
  together, so the part of each is not known. Give Unreal's test world a player whose camera is the capture: without one, *Facing* looks
  from the origin of the world.
- The world is empty and black (#282, the user's request): the ground is only a receiver for the decal and for the
  soft sprites' depth, and shows nothing itself. Before, a gray lit ground (albedo 0.25) showed about 0.69 times as
  bright in Unreal as in Unity and Godot (the engine's shading of a lit surface, with exposure, specular, rough diffuse,
  shadows, sky and light direction ruled out); that difference is no longer in the images, except where something lit
  (the decal, the marker model) is drawn.
- No engine adds a shape to a sprite or decal without a material (#282): before, Unreal's built-in sprite was a soft
  round dot and Godot's default decal a soft disc. Each engine's own shading (lighting of lit surfaces, filtering,
  anti-aliasing of edges) remains.
