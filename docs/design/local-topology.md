# Local Topology and the five root cards (#202)

Status: implemented 2026-12-15 (#202). Related: [world-layers.md](world-layers.md) §6 (World Topology),
[field-kinds.md](field-kinds.md) §10 (Local Field), [point-sets-attributes.md](point-sets-attributes.md),
[constraint-domain.md](constraint-domain.md) (#193), [quality-lod.md](quality-lod.md) (#185).

## 1. Decisions (2026-12-14, the user; "the current plan: change it if it looks wrong on screen")

- The root page has **five** cards: Attribute on top; World | Effect | Local in the middle; Draw (Stack and LOD) at the bottom.
- **Attribute is one card**, not split into World / Local. Each Point Set carries a **badge** for where its points come
  from: this effect, an engine mesh, the game (External Points; shared through a library), or particles (Particle Points,
  event points, Topology Points). Any Point Set can be read from World, Effect and Local alike; its points are converted to
  effect space when they are read.
- **World and Local are a triangle of Field, Topology and Constraint**: three peers that read each other, not a pipeline.
  The triangle draws **only the connections the effect uses**. The order they run in is fixed in one place and shown
  small on the card; whatever runs later is read as of the previous frame.
- Between World / Local and Effect, **read** (solid) and **write** (dashed) are different lines. The direction of an
  arrow never implies an update order.
- **Local Topology is a new domain**: the effect's own topology, kept per scope like the Local Field. It is not the
  Particle Topology (a particle's Topology Graph), which stays inside each particle and is no longer listed at the root.
- The Constraint corner counts the Constrain Points cards; the points decide the side (#193, `constraint-domain.md` §11.3).
  An arrow is used when both its ends are on the same side, as Field and Topology do.

## 2. Local Topology: the contract

A domain is self-contained and meets the others only through explicit data (domains-independent rule). The contract:

| | What |
| --- | --- |
| **Where it lives** | One hidden container `LocalTopologyLayer` directly in a scope graph: the Effect Graph root or a Spawnable Group. Its child graph is an ordinary topology graph (node place `topology`): Source, the rules, Merge, Filter, Topology Output. |
| **Inputs** (Source names) | A Point Set name (the Attribute Graph); a remembering Field the scope can read (its own Local Fields, its ancestors', or a World Field); a point producer or CPU / GPU particle system with that Source name, found next to the card that draws it (the same lookup as World Topology). |
| **Output** | ◆ names (Topology Output). Topology names are unique in the effect: World Topology, every Local Topology and every particle's Topology Graph share one name space. |
| **Who may read ◆ name** | A reader in the owning scope or a scope below it: a Ribbon renderer card, a Derived Field (From = Topology) of a scope that can see it, a Constraint's link set. The Attribute Graph and the World Field graph belong to the root scope, so **Topology Points** and World Fields read the root's Local Topology (and World Topology) only. A reader in a sibling or parent scope is an error that names the reader, the topology and both scopes. |
| **Sources it may name** | A Local Field of a scope it cannot see is an error (same rule as Field reads, field-kinds.md §10). |
| **Time** | Like World Topology: rules run after each step on the points as of that step; a reader that runs before (a Field reading the topology) sees the previous frame. |
| **Runtime** | None of its own. Compilation moves each Local Topology into the root topology graph (`TopologyLayer.HoistParticleTopologies`, which also moves particle Topology Graphs), after checking the scope rule; from there every route is an ordinary World Topology route. So CPU and GPU, all three engines, the package and the C ABI are unchanged, and the package format stays 1. |
| **Cost when unused** | Zero: a document without a Local Topology container compiles byte-identically. |

## 3. Point Set ↔ Local

- **Local Field reads Point Sets.** **Collect Libera Particles** is usable in a Local Field graph. There it collects only
  this effect's own sources (the runtime's `selfOnly` flag: never another effect, Match by the tags of this effect's
  tagged Point Set Outputs and particle systems), with Exclude this effect off. Like a Derived Field it also gives a
  Force toward the nearest point (Strength). Remember what comes in works as in the World Field.
  The runtime already accepted a Local `selfOnly` Collect (the Derived Field); nothing changes there.
- **Local Field to Point Set.** A Local Topology whose Source names a remembering Local Field turns the remembered points
  into lines; **Topology Points** in the Attribute Graph turns ◆ that topology back into a Point Set (root scope only).
  Compilation strips the Local Field graphs before the topology lowering, so `TopologyLayer.Lower` takes the Field and
  Point Set tables built before the strip (`SpawnableGroupPackage`, only when the effect has a Local Field graph; the
  Local rows follow the World rows) and `TopologyLayer.PointSetRoute` reads a root Local Field too.
- **Point Set to Local Topology.** A Local Topology Source may name a Point Set (Chain, Spatial, Point Order... as in
  World Topology), and Topology Points can read the result.
- Point Set page flow table (docs/site/point-sets.md): Attribute → Local Field → Emission, Attribute → Local Topology →
  Emission, Attribute → Local Field → Local Topology → Emission.

## 4. Editor

- `GraphLayers.LocalTopologyKind` (hidden container, `Editor/Assets/Nodes/LocalTopologyLayer.json`, places effect / spawnable);
  its child graph is place `topology`, so the topology nodes need no new place. `LocalFieldScope.TopologyContainer`
  records it per scope.
- The Local screen (the former Local Field screen) shows, per scope, a Local Field card and a Local Topology card with
  their ◆ / ◇ names and Edit Graph. `GraphWorkspaceViewModel.EnterLocalTopologyGraph(scopePath)` adds the container in one
  undoable step and opens the card flow. MCP: `libera_graph_enter` with `localTopology`.
- Add Node ▸ ◆ name lists World Topology, the Local Topologies the current scope can see, and particle topologies.
- The root page is computed by `RootFlow.Build(GraphSnapshot)` (`Editor/Models/Graph/RootFlow.cs`): the Point Set badges, which
  Attribute arrows are used, each triangle's used connections and the read / write lines to Effect. The view only draws it.
  #245: the view draws every possible arrow faint and the used ones strong (class `used`); the cards are World Graph and
  Local Graph, and each Field / Topology tile holds its count and the Edit button that opens that graph.

## 5. Order shown on the triangle

Field (frame start, what the step reads) → the effect step → Constraint (#193) → Topology (after the step).
The Constraint comes before Topology: [constraint-domain.md](constraint-domain.md) §2 fixes that order.
A Field that reads a topology (Derived Field, From = Topology) therefore reads the previous frame's lines.

## 6. Tests

- .NET `--local-topology`: container places, the editor (enter, undo, names by scope, MCP), hoisting (a document with a
  root Local Topology compiles to the same package as the same graph in World Topology), the scope rule (a sibling or
  parent reader fails with both scope names; Topology Points read only the root's), the Local Collect of Point Sets
  (native CPU values: a reader is pulled toward this effect's tagged points; nothing from another instance), the
  Field → Local Topology → Topology Points chain, and `RootFlow` (badges, arrows, triangle edges).
- No engine test is needed for the runtime (unchanged); the existing topology and Local Field engine tests cover the routes.
