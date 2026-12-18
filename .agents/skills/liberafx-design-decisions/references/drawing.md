# Drawing decisions

## Draws do nothing extra

- **A draw draws exactly what it receives** (2026-12-17, #286). No hidden placement, pinning, spreading or default shapes. If something must move, the graph moves it where the points are made. *Why:* the graph must show what runs.
- **One Draw Matrix per point: the drawer's** (2026-12-17, #286). World position = the drawing node's final Draw Matrix × the point, applied exactly once.
  - CPU / GPU particles: simulation point × that system's final Draw Matrix.
  - Direct Draw ribbons: Direct Draw Matrix × each received point (Point List, History, Point Set, Field, ◆ Topology).
  - A ◆ topology built from a particle system reaches a Direct ribbon in that system's simulation space; only the Direct card's matrix applies (never producer matrix × Direct matrix).
  - A ribbon card inside a particle system is drawn by that system and uses its matrix.
  - Direct Sprite / Model / Metaball / Decal cards make their single item themselves, so the Draw Matrix is their placement.
- **Engines add nothing when no material or texture is given** (2026-12-17, #282). Sprite = untextured quad × colour, decal = the whole box × colour, in every engine. No built-in round glow, soft disc or soft decal edge. *Why:* defaults that differ per engine break "same effect everywhere", and a hidden shape is something extra.
- **Unconnected Draw Matrix and Emitter Matrix are identity = world origin** (#92, 2026-12-08; reaffirmed 2026-12-12 in #144 stage 5), also inside Spawnables and regardless of the instance origin. No engine adds an owner transform on its own.
- **Following an actor always means a wired Owner Matrix.** Owner Matrix may be placed anywhere and any number of times (compilation keeps one root port); all engines feed it every frame. Samples wire it explicitly (CPU/GPU Particle → Emitter Matrix; Fluid and Direct Draw → Draw Matrix) through the sample generators, never by editing `.lfxproj` by hand.
- **Spawnable Groups always receive their instance Matrix** (#262): unconnected = identity; LOD, sort and bounds are taken at that position.

## Render Graph and renderers

- **Every renderer has a mandatory, generic Render Graph** (#94, 2026-12-05). A renderer declares its output contract; editing, compiling and Core evaluation come for free; engines only write glue. No graph-less legacy path. See `.agents/rules/liberafx-architecture.md` §3.
- **Renderer cards come from node JSON** (`rendererCards`: `cpuParticle` / `gpuParticle` / `directDraw`, name + displayNameKey). No C# switch on type names. *Why:* projects must be able to add renderers without changing the tool.
- **Direct Draw** is one node with renderer cards (Sprite, Model, Ribbon, Sprite Animation, …), at the same menu level as CPU and GPU Particle; it has no Emission/Update cards and no lifetime of its own — it follows its scope (Lifetime node, natural end, Stop) (2026-12-08/09). The old standalone Model/Sprite/Ribbon/Sprite Animation Draw nodes are gone; do not bring them back.
- **Ribbons**: Ribbon is a real renderer in CPU and GPU particles; its topology is empty by default (the user picks one; no auto Trail). Non-particle lines (rope, beam, sword arc) use a Point List or History into a Direct ribbon (2026-12-07).
- **Engine built-in feature parity**: when an engine's own particle or trail system has a feature LIBERA FX lacks, plan to add it (for example length-based ribbon lifetime, #149). *Why:* users moving from engine tools expect it.

## Materials, textures and colour

- **Textures only through materials**, never directly on a renderer or render step (2026-12-08). New renderers take no texture slot.
- **Sprites**: material is a Procedural Material or an engine material. The flipbook lives on the material; the renderer's default Render Graph fills current cell, next cell and blend (and time values) per particle, so nobody wires normalized age by hand. A sprite is a model renderer drawing a built-in quad.
- **Custom data channels 0–31 are reserved for the system; user channels start at 32** (2026-12-08): 0–3 colour, 4–7 current rect, 8–11 next rect, 12 blend, 13 frame position, 14 frame count, 15 phase, 16 age (s), 17 normalized age, 18 lifetime, 19 random. Materials read them through named helpers (`LiberaColor()`, `LiberaFlipbook()`), never by raw index. Procedural Material lanes keep their own numbering (0–3 standard, 4–7 colour, 8+ user) and read a separate sprite block (#95, 2026-12-09).
- **Per-instance colour goes to materials as custom data** on every engine (Unreal PerInstanceCustomData 0–3, Godot `INSTANCE_CUSTOM`, Unity `_LiberaCustomData`), not vertex colour or a tint property (2026-12-08). Materials combine it themselves.
- **GPU model and mesh renderers use engine-native instanced drawing** with the user's materials: no read-back and no LIBERA-only shader (2026-12-08).
- **Exposure-independent emissive** (#284): magic fire and similar must stay visible whatever the exposure (EV); a real campfire may follow exposure. Provide it in the Render Graph (inverse exposure per view), not as a material trick, and evaluate it **per view** because split screen has a different exposure per view.

## Per view

- **Split screen and VR must be correct per view; the cost is accepted** (2026-12-16, #249). Share work while views agree, split only where they differ. A per-view shortcut that is wrong in split screen needs the user's OK.
- **Everything that depends on the view is evaluated per view** in every engine and on CPU and GPU (#285, 2026-12-17): view rows (billboards, facing), projection, LOD fade, sort, ribbon facing. Each draw declares which of these it uses, so a draw that uses none is evaluated once.
- **Compute builds the final vertex / instance buffers; engines draw them with any material** (2026-12-17, #285). Render Graph evaluation and vertex expansion run in compute once per view, ahead of the draw. The engine draws the result as an ordinary mesh with the user's material. Nothing on the user's side: no shader include, no material usage flag or setting, no engine modification; installing the plugin is enough. The CPU evaluates Render Graphs only where there is no compute (Godot Compatibility and similar), with bit-parity tests against the compute path. *Why:* designers build samples without a programmer; engine or material changes are only for people who fork LIBERA FX. Design: `docs/design/render-graph-compute.md`.
- **The plugin never changes the user's materials or engine project settings; it only reads them** (user, 2026-12-17, #285). It may read them at install or run time and set LIBERA FX's own runtime settings, nothing else. Where an engine has a cheaper instanced route that needs a material flag or a project setting, take it only when the user's project already has it, else expand vertices in compute:
  - **Unreal models**: ISM / GPU Scene only when the material already has the instanced-static-mesh usage flag; otherwise compute expands the instances into `FLocalVertexFactory` buffers. Sprites, ribbons and metaballs always use the local vertex factory (every material compiles it).
  - **Unity models**: BatchRendererGroup only when the project already keeps the BRG shader variants (Graphics settings, or Entities Graphics installed); otherwise compute expands into the Mesh raw vertex buffer drawn by `RenderMeshIndirect`. Built-in render pipeline: always expansion.
  - **Godot**: MultiMesh for sprites and models (any material reads the instance data); ribbons and metaballs write storage-flag mesh surfaces, so the Godot minimum is **4.8** (4.7 has no such route).
  - **CPU model custom data on the vertex-expansion route rides the last free UV channel, 4 values as they are** (user, 2026-12-18, #285). Never multiplied into vertex colour: models rarely use vertex colour as colour any more; it usually carries packed 8-bit x 4 data that a multiply would destroy. Materials read that UV channel themselves.
  - **Unreal expansion in cooked builds needs Allow CPU Access on the mesh** (user, 2026-12-18, #285): the expansion copies LOD 0 from the mesh's CPU data; without it the draw is refused with a message naming the mesh and the fix (enable the instanced usage on the materials, or Allow CPU Access). No GPU copy of the engine's index buffer.
  - **Statistics and the editor show which route each draw took** (instanced or expanded, and why), so a slow expanded route is never hidden.
- **No per-view decision inside shared simulation** (2026-12-16, #232 dropped): spawn amounts are decided before views are known, so per-tier amounts use separate particle cards per tier, picked per view.

## Sort order and render targets

- **Draw Stack per scope** (#130, 2026-12-11): an ordered list of cards under Sort Group and slot headers, dragged to reorder. Global order maps to the engine's priority; local order shares the anchor's sort distance with a tiny offset per member. Only the sort key is faked; geometry and bounds stay true. Culling stays in the engine.
- **Render targets** (#112, 2026-12-10): a Target card above the renderer cards; Framebuffer is the default but removable; Render Texture targets pick a named slot. Slots are defined in project settings (max 8); the runtime owns and registers the textures at init (no first-play allocation hitch); an unbound slot skips its renderers. Written value = the material's RGBA. Slot clear: Every Frame (default) or In Use only; fading is a view-covering Multiply quad sorted first. There is no dedicated Distortion renderer card.
