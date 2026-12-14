# Visual checks: decals and soft particles (#175 box 7)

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

## Results (2026-12-15)

| Engine | Decal | Soft particles |
| --- | --- | --- |
| Godot (mobile, forward_plus) | Pass: 30.0–30.6° against 30.0°, elongation 4.0 (the Z flip is handled) | Pass: soft 0.06 against hard 0.16 near the ground; 0.62 = 0.62 at 0.8 m |
| Unity 6.3 URP | Open: the marker passes (30.0°, 3.99), but no decal pixels | Not reached |
| Unreal | Not written yet | Not written yet |

Unity finding:

- The LIBERA FX side is correct. The DecalProjector sits at (−2.5, 0, 0), faces down, has size (2, 0.5, 0.5),
  fade 1 and material `Shader Graphs/Decal`.
- URP still draws nothing. The URP asset and its DecalRendererFeature are built at runtime through reflection.
- Setting the feature's technique to Screen Space by reflection made the whole image black.
- Next step: repeat with a URP asset and renderer saved in the test project with a Decal feature (as a user would set
  it up), to decide between a test-setup limit and a product bug.
- `LiberaGpuDecalVerification` checks projector placement only, not pixels.
