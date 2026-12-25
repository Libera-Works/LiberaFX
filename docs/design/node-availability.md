# Node availability: where each node is usable (#121)

Status: implemented, 2026-12-11 (before RC). The `places` field of the node definition JSON is a file-format change:
it replaces the old `layers` field. Prerelease policy applies (no reader for the old field).

Each node definition (`Editor/Assets/Nodes/*.json`, project node definitions) declares the places where it is usable. One
source of truth serves:

- the menus: right click > Add Node, the Node Catalog panel, node search, the candidates when a wire is dropped on
  empty canvas, the Layers flow view menu, quick-math keys;
- MCP: `libera_graph_list_node_types` lists only the types usable in the active graph (rows carry `usableHere` and
  `places`), `libera_graph_create_node` and plans refuse the others;
- the placement check (`GraphWorkspaceViewModel.SpawnPlacementError`);
- the compilers: `NodeAvailability.RequireUsable` at the start of the document compile, `RenderGraphSchema.RequireUsable`
  in every Render Graph lowering, the GPU Custom Topology check; the GPU Render Graph compiler's allow-list is now the
  definitions (the table in `GpuRenderGraph.Nodes.cs` and `renderNodes` in `operators.json` only translate);
- the documentation: the "Usable in" line of every node in the node reference (`Tools/Generate-NodeReference.py`) and
  the generated GPU Render Graph list in `docs/site/render-graph.md` (`Tools/Write-NodeAvailability.py`).

Code: `Editor/Models/Graph/NodePlaces.cs` (format), `Editor/Models/Graph/NodeAvailability.cs` (rules),
`Editor/ViewModels/Graph/GraphWorkspaceViewModel.Availability.cs` (editor diagnostics). Tests: `--node-availability`.

## 1. Places

| Id | Graph |
|---|---|
| `effect` | The Effect Graph (root) and Graph Groups in it |
| `spawnable` | A Spawnable Group's graph (its own scope) |
| `emission` | A particle's Emission graph |
| `particle` | A CPU/GPU Particle's, Fluid's or Direct Draw's own level: stages, renderers, Input Material/Model, Emission, Ribbon, Connect |
| `cpuSpawn`, `cpuUpdate` | A CPU particle's Spawn stage and its Update stage (#360) |
| `gpuSpawn`, `gpuUpdate` | A GPU particle's Spawn and Update kernel. The kernel itself uses the GPU operation palette; the places are for the Graph Groups in it (#360, [graph-group-inputs.md](graph-group-inputs.md)) |
| `cpuRender` | A CPU Render Graph: CPU particle renderers, Direct Draw, Ribbon renderer |
| `gpuRender` | A GPU Render Graph (GPU Sprite/Model/Metaball renderers) |
| `customTopology` | A Custom Topology's per-point rule graph |
| `pointAttributes` | A Point Attributes rule graph |
| `previewMotion` | The Motion graph of the preview ([motion-graph.md](motion-graph.md)): never in a package |
| `field` | The World Field graph |
| `topology` | The World Topology graph and a particle's Topology Graph |
| `attribute` | The Attribute graph |
| `localField` | A scope's Local Field graph (#120): the hidden `LocalFieldLayer` container in the Effect Graph root or a Spawnable Group |
| `constraint` | A Constraint of a particle's Connect (#193, #469): a hidden `ParticleConstraintLayer` container in the particle's `ParticleConnectLayer`; Constraint Shapes above the Constraint Solver |
| `topology` (Local Topology) | A scope's Local Topology graph (#202): the hidden `LocalTopologyLayer` container in the Effect Graph root or a Spawnable Group; its children use the topology place |
| `proceduralTexture` | A Procedural Texture's graph of image nodes (#114, [procedural-nodes.md](procedural-nodes.md)) |
| `proceduralMaterial` | A Procedural Material's graph: also the image nodes that read particles, sprites and the scene |

The place of a graph is found by walking the owners from the root (`NodeAvailability.ChildPlace`): a Graph Group keeps
its parent's place; a Spawnable Group opens `spawnable`; a CPU/GPU Particle, Fluid or Direct Draw opens `particle`;
Emission opens `emission`; a CPU stage `cpuSpawn` or `cpuUpdate`; a renderer with a Render Graph `cpuRender` or `gpuRender` (its
`rendererTarget`); Custom Topology `customTopology`; Point Attributes `pointAttributes`; the layer containers `field`,
`topology` and `attribute`; a Local Field graph container `localField`; a particle's Constraint container `constraint`; a
Procedural Texture or Material `proceduralTexture` or `proceduralMaterial`. Any other owner keeps its parent's place.

## 2. JSON format

```json
"places": { "default": "usable", "gpuRender": "usable", "cpuRender": "unusable" }
```

- The value of each entry is `usable`, `lowered` or `unusable`. `lowered` means the node is usable and the compiler
  substitutes another form there (for example a Game I/O read inside a Spawnable, a separate issue); the editor
  treats it as usable.
- Keys are place ids, the groups `default` and `all`, or `cpuStage` and `gpuStage` for both stages of a particle. `all` and `default`
  apply first, then the stages, then single places. Places not listed are unusable.
- `gpuSpawn` and `gpuUpdate` follow `gpuRender` when the entry names neither them nor `gpuStage` or `all`: one table translates both (#360).
- **No `places` field = the default group**: `effect`, `spawnable`, `emission`, `cpuStage`, `cpuRender`,
  `customTopology`, `pointAttributes`, `previewMotion`. Most math and utility nodes need no field. The GPU Render Graph, the particle
  level, the World layers and GPU kernels are opt-in, because each needs a translation or has its own contract.
  A renderer definition (`rendererTarget` set) without the field is usable only at the particle level.
- What `places` names, the export keeps (#534): `--node-places-export` puts every node into every place that it names and exports the effect.
- Errors at load: a value that is not an object, an unknown key or use, a key listed twice, and a node usable nowhere.

Typical entries:

| Nodes | places |
|---|---|
| Math that the GPU Render Graph translates | `{ "default": "usable", "gpuRender": "usable" }` |
| Signal, preview-only and resource nodes | `{ "default": "usable", "cpuRender": "unusable", "customTopology": "unusable", "pointAttributes": "unusable", "previewMotion": "unusable" }` |
| CPU stage nodes | `{ "cpuStage": "usable" }` |
| Render Graph context nodes | `{ "cpuRender": "usable", "gpuRender": "usable" }` |
| World Field nodes | `{ "field": "usable" }` |
| Field kinds shared with Local Field graphs (Primitive, Procedural, Composite, SDF, SDF Shape, Derived, Line Velocity) | `{ "field": "usable", "localField": "usable" }` |
| Comment, Graph Group | `{ "all": "usable" }` |
| Reroutes, Named Reroutes, group boundaries | `{ "all": "usable", "field": "unusable", "topology": "unusable", "attribute": "unusable" }` |

## 3. Value types

Reroutes, Named Reroutes and group boundaries are usable everywhere in the Effect layer; the value types guard them
instead. A place carries only some types (`NodeAvailability.Carries`):

- Render Graphs, Custom Topology and Point Attributes (pure per-item evaluation) carry no Signal.
- A GPU Render Graph carries only Float, Bool, Vector2/3/4, Color and Matrix.

A wire whose type the place cannot carry is refused when it is made. A node already connected that way (polymorphism
resolved, so typed Reroutes and boundaries are caught) is unusable and gets the red frame. The node definitions never
mark a node usable where its own types cannot flow; the test checks it, so tools that read only the JSON agree.

## 4. Structural rules stay in code

Places say *which graph*; a few rules say *how* a node sits in it and stay in `SpawnPlacementError`: CPU boundary and
Stage Event nodes directly in a stage, Direct Draw contents, stages/renderers/inputs directly inside a CPU Particle,
Life Time / On Destroy / Owner Destroy counts per scope, Game I/O at the root or directly in a Graph Group or Spawnable (#369),
instance Game I/O, group boundaries and spawn input lanes. Render Output cannot be added by hand.

## 5. Nodes that arrive where they are not usable

Menus offer only usable nodes, and MCP refuses the others. A paste or a load can still bring one in:

- Paste keeps a **leaf** node (no child graph, not stage-bound, not a boundary, renderer, Game I/O or spawn lane, and in
  the right World layer) and frames it red. Any other unusable node refuses the whole paste, so the saved document
  stays valid.
- The red frame carries the reason (`'Debug Text' is not usable in a GPU Render Graph. Remove it or move it ...`) in
  the node tooltip, the Inspector and **Graph problems** (click to select the node). Each owner on the way shows that
  its graph holds such nodes, so the path to them is visible from the root.
- Compiling fails with an error that names the node and its graphs. The error carries the node id and the owner path
  (`NodeAvailability.NodeError` / `TryGetNode`) so a front end can jump to it.

## 6. Agreement checks

`--node-availability` checks: the format and its errors; that no definition is usable where its types cannot flow;
the menus of every place (only usable nodes; every usable leaf node offered); paste of an unusable node (red frame,
reason, Problems, owner marker; containers refused); compile errors pointing at the node; the wire type guard; the MCP
catalog and create refusal; that the GPU Render Graph compiler translates exactly the nodes marked `gpuRender`
(Owner Matrix excepted: it lowers but the Render Graph runtimes do not feed the owner transform); that the generated
docs list matches; and that every sample loads without availability problems.
