# Draw order: Sort Groups, the Draw Stack and shared sort distance (#130)

Status: decided, 2026-12-10 (before RC). Engine checks (§5) passed in Godot, Unreal and Unity (spike tests 5958642a, 4545e3c2, 231d3f45). Bounds (#133) are
designed together with this.

An effect needs two kinds of ordering, so a single Sort Order number is not enough:

- **Local order**: inside one effect, which draw comes first (smoke behind sparks behind a flash). The author decides
  it as part of the look.
- **Global order**: between effects, and against the game's own translucent objects (layers, distance). The game and
  the engine's sorting take part.

## 1. Draw Stack (authoring)

The root card view gets a **Draw Order** card: a wide card along the bottom, below the Effect Graph card, with an
arrow from the Effect Graph down to it (drawing is the last step of the flow). The card shows a summary per scope
(group names and draw counts, for example `Effect: Front (4) · Water (1) | Distortion (2) | Debris: Default (1)`).
Its Edit button enters the **Draw Stack** like any Edit Graph button (breadcrumb `… › Draw Order`).

The Draw Stack is one ordered list for the whole document. Each graph scope (the effect root, and each Spawnable,
since every Spawnable instance is placed and sorted on its own) is a top-level header; under it come the scope's
targets, Sort Groups and renderer cards.

```
Draw Order
 ▾ Effect
    ▾ Sort Group "Front"   Global Order 0
        ≡ Smoke    CPU Particle / Sprite
        ≡ Sparks   GPU Particle / Sprite
        ≡ Flash    Direct Draw / Sprite
        ≡ Sparks   GPU Particle / Ribbon      (card level: interleaving across nodes is fine)
    ▾ Sort Group "Water"   Global Order 10
        ≡ Surface  Fluid 2D
    ▾ Slot: Distortion
        ≡ Fade quad
        ≡ Shock-wave ring
 ▾ Spawnable "Debris"
    ▾ Sort Group "Default"   Global Order 0
        ≡ Chunks   CPU Particle / Model
```

- Entries move only inside their scope (each scope is sorted on its own at runtime).

- Order is changed by dragging; there are no numbers to keep consistent.
- Entries are renderer cards (Sprite, Model, Ribbon, Metaball, Fluid surfaces, Direct Ribbon Renderer), not nodes.
- A new renderer card is appended to the end of its node's Sort Group (or the first group). Nothing is ever "not in
  the order".
- Each Target has its own section (§3 of post-process.md): the Framebuffer section has Sort Groups; a slot section is a
  plain list (Libera draws slots itself).
- Selecting an entry selects its node and card in the graph.
- Per-particle sorting inside one draw (distance, age, none) stays a renderer setting: Sort Mode, particle-sort.md (#168).
- A graph was considered (top-to-bottom chains like the Topology Graph). A graph could express partial orders, but the
  engine mapping (§2) gives a total order inside a group, so the list matches the data and scales better.

## 2. Engine mapping: priority for the global order, a shared distance for the local order

Engines sort translucent draws by a priority first, then by distance. Mapping the local order onto priorities would
interleave effects (all smokes of every effect, then all sparks). Instead:

- **Global Order → the engine's priority** (Unreal Translucency Sort Priority, Unity sortingOrder, Godot
  render_priority).
- **Local order → distance.** Every draw of a Sort Group sorts from the group's anchor (the scope owner's position),
  so all members share one distance; member *i* gets a tiny distance offset (*i* × ε, ε about a millimetre) toward the
  camera. Groups at different distances sort as whole units; members keep the authored order. Two groups closer than
  about N × ε may interleave, which is not visible.
- **Only the sort key is false.** Geometry is drawn at its real position; bounds stay true, so the engine's culling
  (frustum, occlusion, per view in split screen and VR) is unchanged.

| Engine | Shared sort point | Distance offset (member *i*) | Global Order | Verified (§5) |
| --- | --- | --- | --- | --- |
| Godot | instance transform origin = anchor; geometry placed relative to it (MultiMesh element transforms or vertices); `RenderingServer.instance_set_pivot_data(rid, i×ε, false)` (= `VisualInstance3D.sorting_use_aabb_center = false`) | `sorting_offset` = i×ε (scalar subtracted from the camera distance, per view) | material `render_priority` (per material: groups that share a material need a copy each) | 5958642a: Forward+, Mobile, Compatibility; all checks pass |
| Unreal | primitive bounds centred on the anchor, extent padded to contain the geometry (the translucent sort distance is `|bounds origin − view origin|`; there is no separate sort point) | `TranslucencySortDistanceOffset` = −i×ε, constant, set at proxy creation | `TranslucencySortPriority` (int16) | 4545e3c2: D3D12, three eyes; all checks pass |
| Unity | the world bounds passed to `Graphics.DrawMeshInstancedProcedural` / `Graphics.RenderMeshPrimitives` (`RenderParams.worldBounds`), centred on the anchor shifted i×ε toward the camera, **per camera** in the per-camera submission hook; extents padded to contain the geometry (both pipelines sort and cull by the centre of those bounds) | the i×ε shift of the bounds centre (no dedicated offset) | `material.renderQueue` = 3000 + order per group (`RenderParams` has no sortingOrder; `rendererPriority` is ignored by built-in and URP) | 231d3f45: built-in and URP 17.3 (Unity 6.3), two cameras, 1 km and 10 km; all checks pass |

Findings that change the plan:

- **Unreal: the offset is not a per-view mechanism.** An offset computed as d(anchor) − d(bounds origin) is right
  only for the view it was computed for (a second eye: 2158 pixels in the wrong order) and is baked into the proxy.
  The bounds origin must be the anchor; the price is looser culling (bounds padded around the anchor), never a wrong
  image. This is why #133 (Bounds) is designed with this: in Unreal the engine bounds of a sorted draw are
  centred on its anchor.
- **Godot: the instance origin is the sort point.** Paths that put a Draw Matrix into the instance transform
  (CPU particles with `drawRows`, ribbons, metaballs, procedural draws) must move the origin to the anchor and fold the
  draw transform into the element transforms or vertices. Culling keeps the true AABB.
- **Exact ties interleave** (Unreal measured 983 pixels when two groups share one anchor distance; Godot's sort is not
  stable). Two effects at exactly the same distance are rare, but "not visible" in the text above is too strong:
  ties are visible when they overlap.
- **Unity: the shift must be per camera.** A fixed shift direction fails for a second camera on the other side
  (1805 pixels wrong); Libera already submits per camera, so the cost is one bounds computation per draw and camera.
  `SortingGroup` also works but applies only to Renderer components, not to Libera's `Graphics.*` instanced draws.
- **All three engines: the engine bounds become a box around the anchor** (Unreal, Unity) or keep the true box
  (Godot). Culling stays correct but is looser when particles drift far from the owner. #133 sizes these boxes.
- **Precision:** the key is a 32-bit float (Unreal in cm, Godot in m); ε = 1 mm holds to roughly 8–10 km. Unity's shift is part of a
  position, so there ε grows with the distance from the world's origin (two to four steps of a float; #602).

- Opaque draws ignore order.
- Decals have one number and no anchor (#647): `decal::sortOrder` in Core, Global Order x 1024 + place in the stack, is Unreal's `SortOrder` and is added to
  Unity's `_DrawOrder`. Godot sorts decals by distance, so there it becomes a sorting offset of 100 m for each step. Godot's Mobile and Compatibility
  renderers sort no decals.
- Render Texture slots: Libera's own pass (#112 R2) draws in the Draw Stack order exactly; groups of several effects in
  one slot are ordered by anchor distance. Order matters only for Alpha and Multiply blends.

## 3. Package

- Each scope lists its Sort Groups: `{ "name", "globalOrder" }`.
- Every renderer entry gets `sort`: `{ "group": <index>, "order": <position in the stack> }` (Framebuffer), or
  `{ "order": <position> }` in a slot section.

Implementation (#130, decided 2026-12-10):

- **Storage.** Every renderer node gets two hidden parameters next to `renderTarget` and `targetBlend`: `sortGroup`
  (string, group name; "" = the scope's first group) and `sortOrder` (int; a new renderer gets max + 1 of its
  section). The Draw Stack rewrites `sortOrder` of a section on drag (one undo step), so copy, paste and undo work like
  any parameter. A scope's group list is `SortGroups` on the root snapshot (persisted like the target engines) and the
  hidden `sortGroups` parameter of a Spawnable Group node; empty means one group `Default`, Global Order 0. Removing
  a group moves its renderers to the first group; a renderer naming an unknown group compiles into the first group.
- **Package.** `sort` sits in the renderer's `target` object (the order is per target):
  `{"kind":"framebuffer","group":0,"order":0}`, `{"kind":"renderTexture","slot":"Distortion","order":1}`.
  `order` is the place among the renderers of the scope with the same target, in the order of the Draw Stack, group after group. Core reads the
  scopes one after the other (`EffectPlan`): a scope begins after all places of the effect and of the Spawnables before it (#647; before, each
  section of each scope counted from 0, and the engine decided). The package does not count through the document, because Effect nodes of one
  file share their body; such scopes have the same places, as instances of one group do, and may still share their draws; the scope's render configuration
  lists `sortGroups` when any renderer draws into the Framebuffer.
- The anchor is the scope owner (effect / Spawnable instance) in this version; a choice of anchor (a named point, a
  bounds centre) is additive later. A Spawnable instance has no transform of its own yet, so every engine uses the
  effect owner's point for its sort, LOD distance and bounds; #262 gives each instance its Instance Matrix.
- Done in the editor, compiler and package (2026-12-10): `Editor/Models/Graph/DrawOrder.cs` (scopes, sections, ranks),
  `DrawOrderEdits.cs` (Draw Stack edits, append rule), `Converter/Cpu/DrawOrderLowering.cs` (runs first on the
  authored document: sortGroup → group index, sortOrder → place in the stack, read by `RenderTargets.Resolve`),
  `Editor/Views/Graph/DrawStackView.cs`, MCP `libera_draw_order*`, tests `--draw-order`. Global Order is limited to
  −128..127 (the narrowest engine priority, Godot render_priority); at most 16 groups per scope.
- Godot (2026-12-11): `Render/LiberaFxGodotDrawOrder.{h,cpp}` reads `group` / `order` / `sortGroups` (absent = 0);
  CPU sprite / model / metaball and ribbon instances sit at the anchor with the draw basis and positions shifted into
  it, GPU sprite / model / metaball / topology nodes sit at the anchor and their writers get effectToHost relative to it
  (`Gpu/LiberaFxGodotGpuDrawOrder.cpp`); a non-zero Global Order sets render_priority on own materials and copies of
  shared ones. The anchor of every scope, Spawnable instances included, is the effect owner (the nearest Node3D above
  the player): instances have no position of their own in the runtime yet. Test: `Tests/Engines/draw_order.py` (fixtures
  `--draw-order-fixtures`), Forward+, Mobile and Compatibility.
- Unity (2026-12-11): `Render/LiberaFxDrawOrder.cs` reads `group` / `order` / `sortGroups` and `bounds` (absent = 0 /
  engine bounds). `LiberaFxRenderSubmission` (CPU sprite / model / metaball, Direct Draw, Ribbon) and the GPU runtime
  (sprite / model / metaball, GPU Ribbon Renderers) give translucent Framebuffer draws world bounds centred on the effect
  owner's position shifted order × 1 mm toward each camera, per camera, grown to contain the true box; a non-zero
  Global Order draws with a material copy at render queue 3000 + Global Order. Draws with package bounds use
  `Graphics.RenderMesh` in the built-in pipeline too (`Graphics.DrawMesh` takes no bounds). The anchor of every scope
  is the effect owner, as in Godot. Test: `Tests/Engines/draw_order.py` (fixtures `--draw-order-fixtures`), built-in
  and URP.
- Unreal (2026-12-11): `Render/LiberaDrawPlacement.{h,cpp}` reads `group` / `order` / `sortGroups` and `bounds`
  (absent `order` = unsorted, absent bounds = the measured box as before); every native primitive (CPU sprite /
  model / metaball, Direct Draw, Ribbon renderer, procedural model, GPU sprite / model / metaball) takes
  `TranslucencySortPriority` = Global Order and `TranslucencySortDistanceOffset` = −order × 0.1 cm at proxy
  creation, and its scene bounds are the smallest box centred on the anchor (the effect's owner: the attached Libera Effect or the actor's root component (#209), for
  Spawnable instances too) that holds its true box (#133). GPU Ribbon Renderers (topology) draw in a pass after
  translucency and are not ordered. Test: `Tests/Engines/draw_order.py` (`-LiberaDrawOrderFixtures`).

## 4. Culling stays in the engine; Libera skips work for unseen draws (after RC)

Libera does not cull. Engines cull with true bounds (#133), including occlusion and per-view culling, which a
Libera-side culler could not join. Libera instead reads back whether a draw was rendered (Unreal WasRecentlyRendered,
Unity isVisible, Godot visibility notifications) and skips or thins the per-frame render data of unseen draws (CPU
build and upload). Simulation keeps running; whether to slow it is Scalability's call (#109). The existing debug
on/off per renderer card is the entry point. This changes no package shape, so it is a separate after-RC issue.

Done (#135, 2026-12-11): see `visibility-skip.md`. A card is skipped after 2 unseen frames, builds again in the frame it
is seen (in Unreal one frame shows the last built data), and still builds one frame in 8 while skipping so its bounds follow the
particles.

## 5. Engine checks before freezing

In each engine, two copies of an effect (smoke then sparks) placed one behind the other, and side by side, from
several camera angles:

1. each copy keeps smoke behind sparks;
2. the copies do not interleave;
3. Global Order puts a group in front regardless of distance;
4. frustum and occlusion culling still work (bounds untouched or padded only by ε);
5. Unity: the per-camera shift with two cameras.

If an engine cannot share a sort distance, the contract changes for that engine (for example: order inside a group is
guaranteed only for slots and same-material draws). That is decided before RC.

## 6. Open points

1. ε and the maximum members per group (precision of the engine's sort key at large distances).
2. Two instances of one draw at the same point (also two Effect nodes of one file), and two effects at the same point: still a tie (see 6.1).
3. Whether Sort Group bounds (#133) are also offered as a culling unit where an engine cannot separate sort point and
   bounds.

### 6.1 Two instances or two effects at one point (#647, not built)

The place in the Draw Stack orders the draws of one effect. Two instances of a Spawnable Group at one point, or two Effect nodes of one file, have the same places, and so do two
effects at one point. Two effects then also mix, place by place: the first draws of both, then the second draws of both.

**What happens today**

- *In one shared draw* (`draw-batching.md`; every engine): the draws lie far to near, and equally far ones in the order of their serials
  (`LbDrawBatches.h`). A serial rises whenever something about the draw changes. While both change in every frame, that is the order in which they
  are handed over, the older one first. A draw that stands still, or that is skipped because nobody sees it, keeps its old serial and falls under
  the others.
- *Separate draws, Unreal:* the translucent sort key is priority, distance and the mesh's number in its primitive. Equal keys go by the number of the
  instancing bucket, and what is still equal by a sort that is not stable (`FCompareFMeshDrawCommands`). None of them says which is older.
- *Separate draws, Unity and Godot:* neither engine documents an order for equal distances. Measured on 2027-01-02 with two different
  effects of two cards each, played in the same frame, seen 4 and 34 steps later: in Godot (Forward+, Mobile) the one played first lay over the other; in Unity's built-in pipeline
  the one played second; in URP the same effect lay on top in both orders. In each of these an effect stayed together. Unreal (Deferred) mixed the two: of the
  first cards the one of the effect played first lay on top, of the second cards the one of the effect played second.

**Decided (2027-01-02):** the later play lies on top, and no draw is added for it: in a shared draw the members lie in the order of their plays, and the shared draws keep the order of the Draw Stack. Core does it with the
draw list (F5, then F6 and G4), not the plugins before; until then the answers above are a known difference between the engines.

Of two instances, the one born later is drawn over; of two effects, the one started later, and where they share no draw an effect stays together instead of mixing with the other.

**Would Core's draw list (`draw-list.md`) give it for nothing?** No, but it is the place for it, and no plugin would change:

- In one shared draw a member needs the number of its birth, compared before the serial: a few lines.
- Between separate draws the distance decides, and the list already gives each engine that offset. Core would count through the entries at one point, by
  the start of the effect, the birth of the instance and the place in the stack, instead of taking the place alone. Nothing of that is written.
- Without the list each plugin would have to do the same for itself, so it waits for the list.
