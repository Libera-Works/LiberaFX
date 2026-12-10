# Draw order: Sort Groups and the Draw Order graph (#130)

Status: proposal, 2026-12-10 (before RC). Open points are listed in §6.

A single Sort Order number cannot express both kinds of ordering an effect needs:

- **Local order**: inside one effect, which draw comes first (smoke behind sparks behind a flash). The effect author
  decides it as part of the look.
- **Global order**: between effects, and against the game's own translucent objects (distance, layers). The game
  and the engine's sorting take part.

## 1. Idea

Local order is a **top-to-bottom graph**, like the Topology Graph: a draw connected below another draws after it.
Only the top of each chain, a **Sort Group**, carries the global order.

```
[Sort Group "Front"  Global Order 0]      [Sort Group "Water"  Global Order 10]
  │                                         │
  CPU Particle  (smoke)                     Fluid 2D  (surface)
  │
  GPU Particle  (sparks)
  │
  Direct Draw   (flash)
```

- The order is visible and changed by rewiring; there are no numbers to keep consistent.
- An effect may have several Sort Groups (independent parts of an effect, sorted separately against the world).

## 2. Units: nodes in the graph, cards inside a node

| Level | What it orders | How |
| --- | --- | --- |
| Draw Order graph | Drawing nodes: CPU Particle, GPU Particle, Direct Draw, Fluid 2D / 3D surfaces, standalone Ribbon Draw | top-to-bottom wiring |
| Inside a node | Its renderer cards (Sprite, Model, Ribbon, …) | the card list order (drag to reorder) |

- Cards are not nodes of the Draw Order graph, so the graph stays readable. Interleaving "node A card 1 → node B →
  node A card 2" is not expressible; split node A instead.
- Per-particle sorting inside one draw (distance, age, none) stays a renderer setting.

## 3. Meaning

- **Draws of one Sort Group sort as one unit.** The engine sorts the whole group by one distance, from the camera to
  the group's anchor (the owner of the graph scope: the effect, or the Spawnable instance), then draws the group's
  members in graph order. Per-draw distance sorting would otherwise break the authored order.
- **Between Sort Groups** (of this effect, of other effects, and other translucent objects): higher priority first by
  Global Order, then by distance. Global Order is an int (default 0); it maps onto the engine's priority within equal
  distance, so the game's own sorting still applies around it.
- **Per Target.** Order applies within each Target separately (#112): the Framebuffer order and a slot's order are
  independent. A slot's fade quad is "first in the slot".

## 4. Where the graph lives

A **Draw Order** card on each graph scope's overview (the effect root, and each Spawnable, since every Spawnable
instance is placed on its own and sorts on its own), opening a top-to-bottom graph like the World Topology graph:

- Nodes: **Sort Group** (top; Global Order, name) and one reference node per drawing node of the scope (picked from
  the scope's drawing nodes, like ◆ names). A drawing node appears at most once.
- A drawing node that is not in the graph joins a default Sort Group (Global Order 0) after the wired ones, in a stable
  order (§6).

## 5. Package and engines

- Every renderer entry gets `sort`: `{ "group": <index>, "order": <int, position in the group> }`; each scope lists
  its groups: `{ "name", "globalOrder" }`. The order counts nodes in graph order and, inside a node, cards in card order.
- Engines: one sort key per group (anchor distance + Global Order), members drawn in `order`.

| Engine | Group priority | Inside a group |
| --- | --- | --- |
| Unreal | Translucency Sort Priority + a shared sort anchor (custom sort point) | consecutive priorities |
| Unity | sortingOrder / renderQueue, shared sorting position | consecutive sortingOrder |
| Godot | render_priority, shared sorting offset | consecutive render_priority |

Each engine's mapping and its limits (priority ranges, how a shared anchor is set) are verified per engine before RC.

## 6. Open points

1. Drawing nodes left out of the graph: a default group appended in a stable order (graph position? creation order?),
   or an error. Proposal: a default group, with the Draw Order card showing which nodes are implicit.
2. The Sort Group anchor: always the scope owner, or a choice (owner / a named point / a node's bounds centre, #85).
3. Several Sort Groups of one effect at the same distance: Global Order decides; ties keep the graph's group order.
4. Engine limits: priority ranges and the cost of a shared sort anchor in each engine.
5. Opaque draws (Model with an opaque material) ignore order; only translucent and Target draws use it.
