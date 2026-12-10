# Draw order: Sort Groups, the Draw Stack and shared sort distance (#130)

Status: proposal, 2026-12-10 (before RC). Engine checks (§5) come before the contract is frozen. Bounds (#133) are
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
- Entries are renderer cards (Sprite, Model, Ribbon, Metaball, Fluid surfaces, standalone Ribbon Draw), not nodes.
- A new renderer card is appended to the end of its node's Sort Group (or the first group). Nothing is ever "not in
  the order".
- Each Target has its own section (§3 of post-process.md): the Framebuffer section has Sort Groups; a slot section is a
  plain list (Libera draws slots itself).
- Selecting an entry selects its node and card in the graph.
- Per-particle sorting inside one draw (distance, age, none) stays a renderer setting.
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

| Engine | Shared sort point | Distance offset | Risk |
| --- | --- | --- | --- |
| Godot | `sorting_use_aabb_center = false` (sorts by origin) | `sorting_offset` | low |
| Unreal | to verify (sorting uses bounds origin) | `TranslucencySortDistanceOffset` | medium |
| Unity | bounds centre moved to the anchor, shifted by *i* × ε toward the camera, extents padded by the shift | none dedicated | high (per-camera shift; split screen) |

The names above are from memory and are verified in §5.

- Opaque draws ignore order.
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
  `order` is the dense rank 0..n−1 inside the section (ties keep package order); the scope's render configuration
  lists `sortGroups` when any renderer draws into the Framebuffer.
- The anchor is the scope owner (effect / Spawnable instance) in this version; a choice of anchor (a named point, a
  bounds centre) is additive later.

## 4. Culling stays in the engine; Libera skips work for unseen draws (after RC)

Libera does not cull. Engines cull with true bounds (#133), including occlusion and per-view culling, which a
Libera-side culler could not join. Libera instead reads back whether a draw was rendered (Unreal WasRecentlyRendered,
Unity isVisible, Godot visibility notifications) and skips or thins the per-frame render data of unseen draws (CPU
build and upload). Simulation keeps running; whether to slow it is Scalability's call (#109). The existing debug
on/off per renderer card is the entry point. This changes no package shape, so it is a separate after-RC issue.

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
2. Several groups of one effect at the same anchor: Global Order decides; ties keep the stack's group order.
3. Whether Sort Group bounds (#133) are also offered as a culling unit where an engine cannot separate sort point and
   bounds.
