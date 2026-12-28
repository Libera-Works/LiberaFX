# Topologies and ribbons

## Where a topology lives

- **Particles**: the Topology cards in the stage **Connect** of a CPU or GPU Particle are its **Topology Graphs**
  (rules such as Chain, Trail, Spatial, Surface Edges, Shortest Path, Propagation, Merge, Filter, Custom).
- Topology Outputs are ◆ names a CPU/GPU Ribbon Renderer card or a Direct Draw's **Direct Ribbon Renderer** card can
  draw (an effect-graph ribbon is always a Direct Draw; there is no standalone ribbon node).
- **Local Topology** (#202). Each scope can also have a **Local Topology graph** (hidden `LocalTopologyLayer`
  container; `libera_graph_enter` with nodeId `"localTopology"`, created when missing). Same cards as World Topology
  (`TopologySource`, rules, `TopologyOutput`); a Source names a Point Set, a remembering Field the scope can read
  (Local or World) or a particle system. Its ◆ names are drawn only by Ribbon renderers of that scope and the scopes
  below; a sibling or parent reading one is a build error. Topology Points in the Attribute Graph read only the root's
  Local Topologies. ◆ names are unique across World and Local. Compilation merges Local Topologies into the root
  topology (no runtime difference, zero cost when unused).

## Draw lines

- To draw lines: each CPU/GPU Particle has a stage **Connect** after Update (Emission → Spawn → Update → Connect →
  Renderers) with any number of Topology and Constraint cards, run top to bottom. `libera_graph_particle_connect`
  lists, adds, moves and removes them; `libera_graph_enter` with a `cardId` opens one. In a Topology card create
  ordinary nodes (`TopologySource`, rules such as `TopologyTrail` / `TopologyChain` / `TopologySpatial` /
  `TopologySurfaceEdges` / `TopologyCustom`, and `TopologyOutput`) and wire them through their `points` ports, top to
  bottom. The Topology Output's `name` is the ◆ name; pick it on a CPU/GPU Ribbon Renderer card or a Direct Ribbon
  Renderer card.
- For a net on a shape take `TopologySurfaceEdges`, not `TopologySpatial`: it joins the points along the edges of the
  Point Set named in `pointSet` (empty when the Source is that Point Set). The shapes `EvenSphere` / `EvenHemisphere`
  (only U segments) have evenly spread points. With particles, spawn one per point (Point Set Count) and put Particle
  ID into the Index of Point Set Sample.
- Trails (#149): `TopologyTrail.maxLength` and `RibbonPointHistory.maxLength` (scene units, 0 off) cap a trail's
  length alongside its age and point count (first limit wins, tail cut smoothly); `RibbonPointHistory.minDistance`
  stores a point only every that distance. Ribbon card `uvMode` 4 = Tile (World): `repeatLength` tiles counted from
  where the trail started, so the texture stays in the world. In a ribbon Render Graph, Render Particle
  `normalizedAge` runs 0 at the newest point to 1 at the tail: multiply Size/Color by 1 - it to taper. Samples
  `CpuGlowTrails`, `ReferenceTrail`.
- Rings (#186): Ribbon card `loop` (bool, default false; CPU, GPU and Direct Ribbon Renderers) joins each strip's last
  point to its first: one more segment, width/colour/facing continuous across the join, U over the whole loop (Stretch
  0..1 once round, Tile per loop length). Strips of 2 points or fewer stay open; Filter / Break longer than cuts stay
  open. Use it for a Chain round a circle or a Point List ring; not for trails. Sample `CpuRibbonFaceCamera`.
  `libera_graph_particle_capabilities` lists the current node kinds.
- Point Set outlines without particles (#183): in the Attribute graph put **Sort Points** (`PointSetSort`: `sortBy`
  keep|axis|angle|distance|attribute, `axis`, `center`, `attribute`/`lane`, `descending`, `strips` one|parts|attribute
  with `parts` or `stripAttribute`/`stripLane`/`stripStep`) before the Point Set Output; in World Topology wire
  `TopologySource` (the set name) → `TopologyPointOrder` (`closed` makes every strip a ring) → `TopologyOutput`; draw
  the ◆ name with Direct Ribbon Renderers, placed and turned by each Direct Draw's `drawMatrix`. No particle system is
  needed; the topology is built once. Procedural Disk/Ring points run row by row from +X towards +Z (UV0.y = the row),
  splines along the curve. Point Order is for Point Set sources only; Sort Points not on curves or GPU sources. An
  effect whose root holds only Direct Draws has no end of its own: it plays until stopped, with `AutoDestroyWhenIdle`
  on or off. Sample `DirectPointSetRings`.

## How a ribbon turns

- **Ribbon Render Graph**: Direct Draw Ribbon cards and CPU particle Ribbon renderers evaluate it per point (outputs
  Position, Width = `size`.x, Color, Normal; a nonzero Normal twists the ribbon). GPU particle ribbons evaluate a
  non-default graph on the GPU per strip point (GPU-usable nodes; Tangent ok; no ID, Seed or Render Particle Custom).
- Ribbons with nothing on their Material pin draw with each engine's shipped default ribbon material (Unreal
  `M_LiberaRibbon`); nothing to bind. Ribbon colors brighter than white (HDR Tint or point colors) reach the screen in
  all three engines; an engine material reads the exact color from UV2/UV3 (Unreal) or `CUSTOM0` (Godot), since the
  8-bit vertex color is clamped to 0–1.
- Presets (face the camera, along the ground) and **Ribbon Facing**:
  [renderers-and-render-graphs](renderers-and-render-graphs.md#orientation).

## Old drafts

- Trail / Chain *drafts* and the topology "DAG" from early previews cannot compile, and the tools that write them are
  legacy. Opening the file again moves a draft into the Topology Graph. Use `libera_graph_inspect_particle_topology`
  only to find drafts; remove a draft with `libera_graph_delete_topology_draft` and rebuild the line in the Topology
  Graph. Do not create new drafts.
