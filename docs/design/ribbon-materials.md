# Procedural Materials on ribbons

Issue #341. Status: built in Unity, Godot and Unreal, 2026-12-20. Related: [shared materials](shared-materials.md) (#300), model particle values
(#337), GPU ribbon materials (#181).

## 1. Decision

Decided (user, 2026-12-20): a ribbon evaluates its Procedural Material **in the strip's pixels**, as sprites and models do.
This is final, even where a scene gets slower: there is no choice between two ways and no before/after timing. The path that
draws the material into a texture and puts that on the strip is removed for ribbons completely: CPU, GPU and Direct, in
Unity, Unreal and Godot. Nothing warns, because no material is left that a ribbon cannot draw.

Still baked: a **Procedural Texture** that a material samples (or that an Engine Material takes), as everywhere else. The
evaluated texture of a Procedural Material stays for what asks for a texture, such as a Procedural Texture that reads it.

Before this change a ribbon's material could not know where it was: the bake set every particle value to 0, the scene "far"
and LOD Fade "fully shown".

## 2. What the material reads on a ribbon

| Value | On a ribbon |
|---|---|
| UV | U along the strip, V across, as the U mapping gives them (§5) |
| Particle Color | the colour the strip has at that pixel: after the Render Graph, Tint, the taper and the rule's own colours |
| Normalized Age, Age, Life | the **particle's own**, interpolated between the joined particles |
| Custom, linked material parameters | the particle's own, interpolated |
| Particle Random | the value of the segment's older particle, **not** interpolated (§3) |
| Scene distance (soft particles), view, LOD Fade, time | as on a sprite or model |

- **Point List and Point History** ribbons have no particles: the values are 0, as on a metaball. Colour, UV, view, LOD Fade
  and time work.
- **A Field** captures age and life, so these work; Random and Custom are 0 until a Field captures them.
- The result is multiplied by the strip's colour, as on sprites and models and as the texture was. A material that also
  reads Particle Color therefore shows it twice, the same as on a sprite.

**Age here is not Age in the ribbon's Render Graph.** There (#149) Age is the distance along the strip from its newest point,
because a strip point has no age of its own. A material that wants the place along the strip has U for that; one that wants
the distance takes it through the Render Graph's colour. The two are documented side by side.

**A trail's points** are one particle at several moments. A point keeps the values the particle had **when the point was
laid**, as its colour and width already do; the newest point has the values of now. So Normalized Age rises from tail to
head, a trail outlives its particle without a jump, and a particle that takes over the slot changes nothing in the old
trail. Random and Life are the same along the whole trail.

**To make something depend on the place along the trail instead of the particle's values, use U**: with **Stretch**, U is 0 at
the tail and 1 at the head, whatever the particle's age. The site's ribbon page says this next to the table of values.

## 3. Between two joined particles

Colour, age, life and custom values are interpolated linearly along the segment, with the same `t` as width and colour
(also within Subdivisions).

**Random is the value of the segment's older particle** (its first point), constant over the segment. Reasons:

- Random is an identity, not a quantity. A value between two particles' randoms belongs to neither, and values between
  many pairs gather around 0.5: a material that picks one of four looks would show the middle ones along every segment and
  run through looks that neither particle has.
- On a Trail, the rule gives one value for the whole strip without a special case.
- One value for the whole strip was the alternative for joined particles. It needs a stable owner: the first particle
  of a chain dies and the whole ribbon would change its look at once. With the segment rule only the segment that goes
  away changes. An effect that wants one look per strip uses Custom or Color.

**A net is different (#479, 2026-12-25).** Spatial, Surface Edges, Shortest Path and Neighbor Propagation join particles two by two, and
many links start at one particle. With the first particle's value all of them looked alike. So a link of these rules has a number of its
own: a hash of the random values of its two particles, as whole numbers of 24 bits, the smaller one first. It does not matter which end
is the first, and the link has the same number as long as both particles live. `LiberaLinkRandom` (`GpuShared/LinkRandom.lsl`) is the only
place it is written; the CPU takes the same text as C++, so both give the same bits. The topology puts it into the rows of the link's two
points, so the pixel does nothing new and §4 stays as it is. A net over a Point Set has it too: there a point's own value comes from its
place in the set, and all other values are 0. Without a material that reads particle values nothing is computed.

A segment's first point is the older particle for the rules that join by birth. Radial and Custom Topology join from their own first
point, which is then the one used.

## 4. How the values reach the pixel

One mechanism for CPU, GPU and Direct ribbons in every engine:

- **Value table**: one row per strip point, in the layout CPU sprites already use (`LiberaParticleMaterialValues`, six
  float4: standard, colour (unused here), custom0–3). Trail rows are the recorded ones.
- **Each strip vertex carries two floats**: `row`, the segment's first point, the same on all vertices of the segment, and
  `t`, 0 to 1 along it. Colour stays the vertex's own.
- **The pixel** reads rows `row` and `row + 1` and calls the shared function, the only place the rule of §3 is written:

```
// Core/Shared/Shaders/GpuShared/RibbonMaterialValues.lsl, part of the procedural pixel program of every engine
float4 LiberaRibbonStandard(float4 a, float4 b, float t);   // lerp, but w (Random) = a.w
float4 LiberaRibbonCustom(float4 a, float4 b, float t);     // lerp
float  LiberaRibbonRepeatU(float u, float repeat);          // §5
```

`row` is constant over a segment, so vertices cannot be shared between segments. GPU strips already have six vertices of
their own per quad. A CPU strip gets four instead of two per point **only when the table exists**.

**A plain ribbon pays nothing.** Core finds out from the material's operations, when it reads the draw's description, whether
they read a particle value (`ribbon_adapter::Definition::particleValues`; `libera_procedural_pixel_particle_rows` says how many rows a
GPU point needs, `gpu_payload::TopologyDraw::valueRows` has it for each GPU ribbon); the package needs no field for it. Without a Procedural Material, or with one that reads only colour, UV, time, view and LOD Fade, there is no
table, no read of the particles' values, no larger vertex and no larger history; the pixel does not load a row.

Alternatives that were not taken: the values themselves in the vertices (Unreal has room for 14 floats after the UV, and its
hit-proxy pass takes registers too); one running point number per vertex, which keeps shared vertices but loses `t` to
rounding in long strips and lets Random bleed over the segment's edge.

### CPU ribbons

Core builds the table, the engines upload it:

- `ribbon_adapter::Geometry` takes one more callback, `ReadParticleValues`, next to `ReadParticles` (same order), and gives
  `materialRows()`: the table and two floats per vertex. In C: `libera_ribbon_adapter_set_particle_values` and
  `libera_ribbon_adapter_particle_values`. The calls that exist do not change, so a caller that never asks gets today's strip.
- The topology carries, beside each strip point, the two input particles it lies between and the weight, so Filter, long
  strips, Subdivisions, rings and the taper need no second rule. Trails keep a row per committed point, and the length cut
  interpolates it with the point.
- Points at the same place collapse to one ring of vertices. The table has one row per ring, not per point, so `row + 1` is
  always the next point drawn; the seam of a ring gets the first row again.
- A further camera's strip (#285) has its own rings, therefore its own table.
- **How the surface looks** (#501): with `setSurfaceNormals` (C: `libera_ribbon_adapter_set_surface_normals`) the strip also has a normal per vertex: across
  the side and the tangent of its point, the rule of a GPU ribbon. Between two points it turns evenly, also where the quads share no vertices. Unity and
  Unreal always ask for it, as any material of the engine may read it. Godot asks only when the Procedural Material has a Fresnel or a Surface Normal
  (`procedural_adapter::readsNormal`): other ribbons keep their vertices. Test: `twist-*` and `twistvalues-*` in `Tests/MaterialParameterFixtures.Ribbons.cs`.
- **Topology backend ComputeOnly**: the kernels return each point's source slot, so rules without history look the row up.
  A Trail whose material reads particle values is built on the CPU (fallback `ParticleValues`, in the status), because the
  readback carries no recorded values.

**The Render Graph's custom attributes (#494).** The Render Graph of a CPU particle's Ribbon card reads Render Particle Custom from
the same rows. `Definition::graphSlots` has the slots it reads (`RenderGraphProgram::customSlots`), and their values stand behind
the material's floats in the row, so they pass Trail, Filter, Subdivisions and the length cut with the material's. When only the
graph reads values, a row is four unused floats (the topology does not mix lane 3, Particle Random) and the slots.

- The four vertices per quad and `materialRows()` hang on the material alone (`Definition::materialFloats`). A graph that reads
  attributes keeps the shared strip.
- An engine always passes `ReadParticleValues` when `valueFloats()` is not 0; without it such a ribbon is an error, not a ribbon
  of zeros. In C the graph's values need no call: `libera_ribbon_adapter_set_particle_values` is about the material.
- The slots are places in the card's own particle. A card that draws the points of a list, a history, a Field, a Point Set or
  another particle is refused by the converter (`RibbonRendererSchema.Owner`).
- A ribbon of GPU particles reads them from the lanes of section 4, "GPU ribbons" (#507).

### GPU ribbons

In Unity and Unreal a ribbon with a Procedural Material takes the path its Engine Material takes today: `GpuTopologySurface`
makes the triangles and the metaball surface path draws them, with soft particles, slots and LOD Fade already there. In Godot that
surface is made for one camera, while the strip shader turns the ribbon to every camera that draws it and has the copies per
camera (#285). There the material runs in the **strip shader's** pixels (`topologyProgramShader`), so nothing is lost in split screen.

- `uv0.zw` of `LiberaTopologySurfaceVertex`, 0 today, hold `row` and `t`.
- The rows go **behind the points in the same buffer**: `Points[PointCapacity * 3 + point * ValueRows + r]`, with
  `ValueRows` 0, 1 (standard) or 2 to 5 (and one to four rows of lanes) in free bits of the `Planes` constant, as the push block is full at 128
  bytes. `GpuTopology` and `GpuTopologyCustom` write a point's rows where they write the point. Existing indices and
  bindings do not move.
- A Trail's recorded rows go behind its history in the same way.
- Pixel access: Unity reads the buffer; Godot reads the texture its publish step copies the points into (the rows are copied
  with them as further points, so the shared kernel does not change); Unreal materials
  can only read textures, so one small kernel copies the rows into a float texture in the table's layout.
- **Lanes (#225, #507).** The converter gives each number of a particle's attributes that the material or the Render Graph reads
  a lane, four to a row, at most 16 (`GpuRibbonValues`, `pointValues` in the payload: the packet slot and the scalar type). The
  kernels read the words from the record or from `CustomData` and write them as floats, so whole numbers and bools pass too
  (`RibbonPointValues.lsl`). An attribute that nothing writes has slot 65535 and reads 0.
- The material's lanes come first: lane n is its channel 8 + n. The Render Graph reads lane n as attribute word n
  (`GpuTopologyRender`). A lane that both read is there once.
- Without a reader there are no rows, and a ribbon costs what it did.
- `GpuTopology` binds 10 storage buffers and `GpuTopologyCustom` 11, two more than before: `CustomData` and the list of lanes.

## 5. What changes in the look

- No texture: no filtering of a small image over a long strip, and no 8-bit clamp. Detail is sharper.
- **Tile** and **Tile (World)** repeated the texture, so the material saw U from 0 to 1 in every repeat. It must still, or
  every gradient would end after the first repeat: in these two modes the pixel takes `u - floor(u)`. The evaluator samples
  its textures at mip level 0 (`PixelTexture`, `SampleLevel` / `textureLod`) in all three engines and no operation takes a
  derivative, so the jump of U at the wrap shows no seam. An operation that samples mips later must take its gradients from
  the U before the wrap. The other modes end at U = 1 exactly and are not
  wrapped.
- Blending of a GPU ribbon followed the card's **Additive**. A CPU ribbon's followed the material in Unity and Godot, and
  was the fixed ribbon material's in Unreal. All now follow the material (blend, double sided, emission). The card's
  **Additive** itself goes away for every renderer (#342): a ribbon without a material draws as alpha.
- No sample or module in the repository has a material on a ribbon (42 ribbon cards in 187 files, 2026-12-20), so none changes. The
  GPU ribbon of GpuGlowTrails passes its material input on to the particle, where nothing is wired.

Sprites and models take blend and emission from their Procedural Material too, in every engine (#342, #343; Unreal had fixed
blends before). Sprites are always double-sided; models follow the material.

## 6. What comes for free

| | Today on ribbons | With this |
|---|---|---|
| Soft particles | "far": no fade | work; the shaders and masters that take over already read the scene depth |
| LOD Fade | "fully shown" | works, CPU (per group of views, #285) and GPU; `ReadsLodFade` starts to say yes for these materials, so a ribbon gets a copy per group as with an Engine Material |
| View values | fixed | work |
| Render Texture targets | texture on a strip | work through the engine material's slot path (#132); the slot has no scene depth, as for models |
| Time | one bake per frame and effect | no pass; the program's time as on models |
| Program data | shared per material (#300) | the same. The value table and the material object that holds it are per ribbon, which is one draw per effect anyway |

## 7. Engine parts

| Part | Work | Size (lines, about) |
|---|---|---|
| Core | table, rows and unshared vertices in the topology and adapter, C calls, `particleValues`, tests | 600 |
| Converter | material parameters linked to particle values on CPU and GPU Ribbon cards, with the first engine: without a link a GPU ribbon's material cannot read Custom at all | 60 |
| Shared shaders | `RibbonMaterialValues.lsl`, `RibbonParticleRows.lsl` (a GPU particle's row), rows in `GpuTopology` / `GpuTopologyCustom`, `uv0.zw` in `GpuTopologySurface` | 150 |
| Unity | `LiberaProcedural.shader` gets a ribbon variant (both pipelines) that reads the table; CPU ribbon uploads it; GPU ribbon goes through `LiberaGpuTopologySurface`; `SetTexture` path removed | 300 |
| Godot | a ribbon shader from the procedural material shader; CPU ribbon mesh with `UV2` and the table as a texture; GPU ribbon in the strip shader; `applyProceduralSettings` / `topology_texture` path removed | 350 |
| Unreal | `M_Procedural_Particle_*` (made for ribbons, used by none) become `M_Procedural_Ribbon_*`: exact colour from UV2/UV3, `row` and `t` from UV1; CPU upload; GPU surface with the copy kernel; `GetResourceTexture` use removed. Eight masters (alpha, additive, opaque, masked; one- and two-sided) saved by Unreal 5.8 | 450 |

**Order.** (1) Core and shared shaders: they add, no picture changes. (2) Unity and the converter part, (3) Godot, (4) Unreal, each whole
(CPU, GPU and Direct together) in a request of its own, so no engine ever has both ways; the engines do not depend on each
other. Docs EN/JA and the release note go with the first engine, with the engine-differences row removed by the last.
All of it after #337 part 2, whose shaders and masters it changes again.

## 8. Tests

- Core: rows of every rule, a ring, collapsed points, the Filter, Subdivisions, a cut trail, a trail after its particle's
  death; a ribbon without particle values has byte-identical vertices and indices to today's.
- Pixel tests in each engine, CPU and GPU: two joined particles with different Custom values (half way in the middle), with
  different Random (one value up to the second particle), Normalized Age along a trail, colour, LOD Fade, soft particles, a Tile
  strip with a gradient. They fail before: every particle value is 0.
- No texture is made for a material that only ribbons use (the count the engines' tests already read).
- Pictures before and after per engine. No timings (§1).

## 9. Decisions

1. Direct drawing only, on every ribbon, also where it is slower (user, 2026-12-20).
2. Random: the segment's older particle, not interpolated (§3, 2026-12-20). Changed on 2026-12-25 (#479) for the four rules that join
   two by two: the link's own number, because all links that start at one particle had the same. Chain, Trail, Radial, Sequential, Point
   Order and Custom Topology are as before. No bundled sample changes its look: none reads Particle Seed on a net.
3. Trail points keep the values of the moment they were laid, like their colour (§2, 2026-12-20).
4. Blending, double-sided and emission come from the Procedural Material, not from **Additive**; the release note names it (§5,
   2026-12-20).
5. Tile and Tile (World) repeat U in the pixel (§5, 2026-12-20).
