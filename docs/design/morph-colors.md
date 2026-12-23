# Morph colours (#102): texture colour at a point, Source Color and the two-colour blend

Status: implemented 2026-12-12 (#102, stage 4 of #93). Builds on [particle-goal.md](particle-goal.md) (#99: Target,
Target Color, Home, Arrive) and [point-sets-attributes.md](point-sets-attributes.md) (#101 morphs, #106 Point
Attributes, #107 user columns).

## 1. Goal

A shape-to-shape morph carries colour too: a particle born on logo A takes A's colour there, flies to its point on
logo B and arrives with B's colour there. Three things were missing:

1. a way to read **the colour of a texture at a point's UV** (Point Attributes had no texture input and GPU kernels
   have no texture-read instruction);
2. a convention for **the colour the particle came from** (`SourceColor`), next to `TargetColor`;
3. a **decided blend** between the two, tested on CPU and GPU.

## 2. Decisions (2026-12-12)

The issue left these open; each was chosen to follow the existing Goal / Point Set / texture design.

1. **Texture colour is a Point Attribute, evaluated once per point when the Point Set is built.** A new context node
   **Point Texture** inside a Point Attributes card samples a texture at the point's UV0 (or UV1) and outputs a Color.
   The card writes it into Color or a user column like any other value, so particles read it with the existing
   **Read Point Attributes** / **Read Point Attribute** on CPU and GPU.
   - Why: the Point Set design already lists "texture colour at the UV" among the static values that are baked once
     per element. The result travels through the Color override and the user columns, which Core already packs into
     the GPU block, so CPU and GPU read the same numbers by construction, with no new GPU instruction, no texture
     bound to a simulation shader and no per-engine sampler.
   - Trade-off: detail follows point density. A surface sample on a triangle blends its three corners. For image
     detail, use a finely divided source (the logo sample uses a 64 x 64 grid plane).
   - Rejected: a GPU texture-read instruction (GPU only, so no CPU parity, and a new binding in every engine's
     simulation shaders); sampling per particle at read time (a texture table in the GPU block, much more memory and
     a new read path for one feature).
2. **Two texture sources.**
   - **Procedural Texture** (wired into the Point Texture's Procedural Texture pin): Core evaluates the pixel program
     at the point's UV with the CPU sampler the procedural textures already have (`libera_procedural_pixel_sample`,
     time 0). It is exact (no rasterization), needs nothing from the engine and works in the editor preview. Programs
     that sample other textures are refused.
   - **Engine texture** (the Point Texture's Engine texture parameter, a resource location assigned like an Engine
     Mesh's mesh): the engine sends the texture's pixels once, by asset identity, as it sends an Engine Mesh. Core
     samples them. A Point Texture with both sources, or neither, is a compile error.
3. **This does not change "textures reach renderers only through materials".** A Point Texture is a **simulation
   input**: it is read on the CPU when a Point Set is built and never bound to a renderer. Drawing a texture is still
   a material's job. The two never share a slot: an Engine Texture wired into a Point Texture is not a material
   parameter, and a Point Texture cannot feed a renderer.
4. **Sampling rule** (Core, the same for every engine):
   - bilinear between texel centres, texel (i, j) centred at ((i + 0.5) / width, (j + 0.5) / height);
   - **Address**: Wrap (default; `u - floor(u)`) or Clamp (to the edge texels);
   - row 0 is at v = 0 in the mesh's own UV convention (each engine sends rows in the order its meshes' UVs use, see
     §4), so a mesh and a texture from the same engine line up;
   - the result is **linear** RGBA. Engine pixels are RGBA8; when the engine says the texture is sRGB, Core decodes
     R, G and B with the sRGB curve (alpha stays linear). Procedural textures are taken as authored (linear);
   - an Engine Texture the engine has not sent reads (0, 0, 0, 0). When it arrives, every set whose rule reads it is
     rebuilt from its uncoloured geometry, so weights (Point Set Weight on Color alpha) follow. Until then a weight on
     that colour is 0 everywhere, and a set whose weights are all 0 picks unweighted (the existing Point Set Weight
     rule), so particles born before the texture arrives use the whole shape with transparent colour;
   - non-finite UVs read (0, 0, 0, 0); textures are at most 2048 x 2048 (engines pick a mip that fits).
5. **Source Color is automatic, like Home.** CPU particles get a `sourceColor` pin on Particle Stage Input / Output;
   GPU particles use a declared Float4 attribute `SourceColor`. When a stage reads Source Color and Spawn does not write
   it, Spawn records the particle's Color as Spawn leaves it (each Spawn Stage Output that writes Color also writes
   Source Color; with no Color write, the particle's current Color is recorded, the default white).
6. **The blend.** Colour = lerp(Source Color, Target Color, saturate(Progress)), per channel including alpha, in linear
   space, where Progress is Arrive's eased progress. The progress is clamped for colour only, so easings that
   overshoot (Back, Elastic) still overshoot in position but never push a colour outside the two ends.
   - CPU: the Arrive node has a **Color** output (advanced inputs Start Color and Target Color, defaulting to the
     stored Source Color and Target Color). Nothing is stored unless the output is used.
   - GPU: the authoring op **Arrive Color** (`ArriveColor`, 64; inputs start colour, target colour, time, arrival
     time, easing) is lowered before packets to `Lerp(start, target, Saturate(ArriveProgress(...)))`, like Arrive, so
     the interpreter and the engines are unchanged. The GPU workspace wires SourceColor, TargetColor and Age when it is
     added.

## 3. Core guarantees (the meaning)

- **Package.** The Point Attributes rule (LFPA, version 2) gains slot kind 6 (Texture: byte 1 = lane 0–3 | UV set << 2
  | clamp << 3, u32 = texture index) and, after the user column table, a texture table: u8 count (≤ 4), then per
  texture u8 kind: 0 procedural (u32 length + a PFX1 Procedural Texture definition), 1 engine (u32 length + UTF-8
  asset identity, ≤ 1024 bytes). Load refuses unknown kinds, out-of-range indices, procedural programs that sample
  textures and trailing bytes.
- **Sampling** (`point_set::sampleTexture`, `LbPointSet.h`): the rule in §2.4, including wrap and clamp, sRGB decode,
  non-finite UVs and absent pixels.
- **Rule evaluation** (`point_rule::run` / `apply`): a Point Texture's four lanes are host-computed slots, evaluated
  once per point and texture before the Render Graph runs
  (#401: one picture gives all four lanes; it is remembered for one point of one run only). A texture missing at build time reads zeros.
- **Engine textures** (`SpawnableHost::pointSetTextureIdentities`, `setPointSetTexture`; C ABI
  `libera_spawnable_host_point_set_texture_identities` and `libera_spawnable_host_set_point_set_texture`): the host
  lists the identities its packages read; a texture is published copy-on-write in the same snapshot as engine meshes
  (its own revision), and each world rebuilds the affected sets at its next step. Width or height 0 clears it.
- **Goals.** Source Color storage and recording (CPU custom channels after Home: Target 3, Target Color 4, Home 3,
  Source Color 4, only those used; GPU `SourceColor` recorded by `GpuGoalLowering`) and the blend formula of §2.6.
- **CPU = GPU.** The colours are in the Point Set (Color override, user columns), which Core packs into the GPU block
  that every engine already uploads; the blend is the same formula on both paths. `--morph-color` compares the CPU
  blend with the lowered GPU math, and the native test compares the CPU read of a textured set with the words packed
  for the GPU.

## 4. What each engine carries out (the execution)

Resolve the identity to a texture asset, read its pixels once (RGBA8, the largest mip ≤ 2048 on a side), say whether
it is sRGB, and call `set_point_set_texture` before the first step (with the meshes). Nothing per frame.

| Engine | Resolve | Read | Rows | sRGB |
|---|---|---|---|---|
| Unreal | Asset Bindings, then the asset path (as meshes) | editor: the texture's source mip (`FTextureSource::GetMipImage`), saved on the component (`PointSetTextureBakes`); cooked builds read the bake | top first (UV v = 0 at the top) | `UTexture::SRGB` |
| Unity | the binding asset's render assets (as meshes) | a readable texture: `GetPixels32`; otherwise the editor bakes it onto the binding asset (`pointSetTextureBakes`) through a blit; players read readable textures or the bake | bottom first (`GetPixels32` order; Unity UV v = 0 at the bottom) | the texture's graphics format is sRGB |
| Godot | `set_texture_binding` (the same table as Direct Draw textures, any `Texture2D`) | `Texture2D.get_image()`, decompressed and converted to RGBA8 | top first | always (Godot colour textures are sRGB) |

The editor's own preview evaluates Procedural Textures; an Engine Texture reads (0, 0, 0, 0) there until an engine
sends it (engine resources stay in the engine).

## 5. Verification

- .NET `--morph-color`: the logo samples compile for CPU and GPU (texture slots, weighting on Color alpha, the goal
  channels with Source Color); a Point Texture with no texture or with both sources is refused; the procedural rule
  reads the analytic logo colours at exact UVs and an engine rule reads zeros without pixels; the GPU lowering of
  Arrive Color stays on existing opcodes, records SourceColor with Color, and keeps overshooting easings in range.
  Through the C ABI host: the identity list, a texture over 2048 refused, transparent particles before the texture
  arrives, then the texture's colour blended by the eased progress, matching a managed evaluation of the lowered GPU
  math, and the logo particles ending on logo B's disc with its colours.
- Native `liberafx_morph_color_tests`: the sampling rule (texel centres, mean, wrap, clamp, sRGB, zeros for no
  pixels, non-finite UVs); with the fixtures, the Engine Texture rule (identities, zeros without pixels, the rule
  equals `sampleTexture`, the GPU block carries the colours the CPU reads, trailing bytes refused) and the
  procedural ring rule.
- Engines: the fixture `point-set-texture.lfxp` (an Engine Texture rule; the engine sends a 2 x 2 test texture) and
  the logo fixtures, in Unreal (`Libera.Runtime.PointSetTexture`), Godot (`point_set_texture_smoke.gd`, both
  renderers) and Unity (`LiberaPointSetTextureVerification`).

## 6. Progress

- [x] Design (this page).
- [x] Point Texture node, LFPA texture table, Core sampling, engine texture C ABI.
- [x] Source Color (CPU / GPU) and the blend (CPU Arrive Color output, GPU Arrive Color op).
- [x] Sample `CpuLogoMorph` (its GPU form is a test graph since #368, `Tests/MorphFixtures.cs`); docs EN/JA; MCP; operator skill.
- [x] Tests (.NET, native) and engine glue (Unreal, Godot, Unity).
