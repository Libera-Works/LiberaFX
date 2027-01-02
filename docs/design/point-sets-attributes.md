# Point Sets and Attributes

Status: design, approved 2026-12-09 (Attribute layer, plain attribute names, Location in four CPU custom channels, engine mesh preview over the engine connection). Issue #103. Implementation starts with the procedural source. Builds the base for #101 (point sets as emitter and goal), #93 / #99 / #102 (goals) and #84.

## Goals

- One shape for "points and the values they carry", whatever they come from: a procedural mesh, an engine mesh, a skeleton, a topology or a particle system.
- One way to read them: Emission, Goal, Render Graph and Field read a **Location** and an **Attribute name**, never the source kind.
- Four routes by composition, not four features:

| Route | Example |
|---|---|
| Attribute → Emission | sparks from a mesh surface |
| Attribute → Field → Emission | smoke where a mesh, turned into a field, is dense |
| Attribute → Topology → Emission | particles along lines built from points |
| Attribute → Field → Topology → Emission | particles along a topology built from that field |

- Values that never change (UV, texture colour at the UV (Point Texture, see `morph-colors.md`), vertex colour, bone weights, rest position) are baked once, per element index. Only deforming positions and normals are computed per frame.
- Moving meshes are a **GPU particle** feature. CPU particles read static meshes and rest poses.

## Before Point Sets (survey, 2026-12-09)

> **Snapshot:** this section records the code as it was surveyed before #103 started. It is kept as the design's starting point and is not updated. Engine meshes, skeletal meshes, GPU Point Sets, curves and Point Attributes exist now: see [Current implementation](#current-implementation) and the phase notes below.

- **Mesh emission** works only on a Core-evaluated **Procedural Model**. The nodes are `CpuParticleInputMesh` and `CpuParticleGetMeshInfo`, which lower to `CpuParticleMesh{Position,Normal,UV,Color}` and `CpuParticleMeshVertex*`. One mesh per CPU system. Core samples it with `MeshEmissionSurface` (area-weighted triangles, barycentrics) in `LbMeshEmission.cpp`, rebuilding when the model's vertex revision changes. No engine mesh is read and there is no GPU mesh emission.
- **Procedural Model** is generated in Core (`Core/Source/ProceduralModel`). Each vertex has position, normal, tangent, uv, uv2 and colour, with `uint32` triangles. Engines build native meshes from the same view.
- **Skeleton:** only the skeletal pose source (one bone matrix as named I/O). No skinning.
- **Topology** nodes carry position, group and order, plus a `NodeRef` back to a particle; no per-point payload.
- **Fields:** a Local Field provider has one descriptor per value. World Field samples are a fixed struct.
- **Attributes:** GPU particles have named, typed attributes (`AttributeDeclaration`, `ReadAttribute`, `@name` writes). CPU particles have float-only, slot-indexed custom channels.
- **Layers:** `GraphLayer { Effect, Field, Topology }`, hidden root containers, root cards.

This design generalises the existing mesh emission; it does not sit beside it. Following the prerelease policy, the old mesh emitter nodes are replaced and the samples are regenerated, with no old-format readers.

<a id="current-implementation"></a>
## Current implementation (2026-12-09)

Where the plan below and the code differ, the code is:

- **Domains:** `Point` and `Primitive` only (`Domain` in `Core/include/liberafx/engine/PointSets/LbPointSet.h`). Bones are a weight (Point Set Weight, Bones (skin weight)) on Skeletal Mesh sources, not a domain.
- **Sources:** Procedural Model, Engine Mesh, Skeletal Mesh (skinned on CPU and GPU, morphs), particle systems, Topology, Procedural Spline, Engine Spline and External Points, read by CPU and GPU particles in Unreal, Unity and Godot.
- **Point Attributes (#106):** the compiler turns a set's point attributes into the Render Graph **Color** of the particles born on them.
- **User attribute columns (#107):** a Point Attributes card also declares named, typed columns; particles read them by name with **Read Point Attribute**. See [User attribute columns](#user-attribute-columns-107).

## Data model (Core)

### Point Set

A named, immutable-per-revision table owned by an effect instance:

- **Domains:** `Point` (vertices or points) and `Primitive` (triangles); each domain has a count. These are the two in `LbPointSet.h` (`Domain`). `Bone` and `Edge` are possible later domains, not implemented: bones today select points through skin weights (**Point Set Weight**, attribute **Bones (skin weight)**), not as a domain of their own.
- **Attributes:** columns per domain, stored structure-of-arrays.
- **Groups:** named subsets of one domain, stored as sorted index lists. Examples: "Left Arm" triangles, the bones of a hand. #101's "part of a mesh" is a group.
- **Revision:** increments when anything changes. Readers cache against it, as `MeshEmissionSurface` does with `vertexRevision`.

### Attribute

| Field | Values |
|---|---|
| name | unique in its domain; built-in names below |
| type | Float, Float2, Float3, Float4, Int, UInt |
| semantic | Position, Normal, Tangent, UV, Color, BoneIndices, BoneWeights, Id, Custom |
| rate | **Static** (baked, never changes), **Dynamic** (recomputed from Static data plus per-frame inputs such as bone matrices), **Animated** (read from the engine every frame; GPU only) |

Built-in names: `Position`, `Normal`, `Tangent`, `UV0`, `UV1`, `Color`, `BoneIndices`, `BoneWeights`, `RestPosition`, `Id`. User attributes take any other name.

### User attribute columns (#107)

A Point Attributes card declares its own columns on its Render Output, in the text parameter **Point attributes** (`pointAttributes`): `Name:Type, …`, types `Float`, `Float2`, `Float3`, `Float4` (a missing type is `Float`). Each declaration adds a Render Output pin `attr_<Name>` of that type; the card's value graph computes it per point, together with Color.

- **Names:** a letter or `_`, then letters, digits and `_` (up to 58: the runtime has 63 for the name of the pin); not a built-in name. As many as one wants (#356): the numbers go to 16,382, and memory ends long before that.
- **Scope numbering:** the compiler gathers the columns of every Point Attributes card in the scope (Attribute Graph order of first declaration). User column k is runtime attribute **10 + k** (0–5 are the built-in columns, 6 Binormal, 7 Scale, 8 Bone Indices, 9 Bone Weights). Every file holds a column in a u16. The same name must have the same type on every card that declares it. A set whose card does not declare a column reads zeros from it, so one reader works across sets.
- **Storage:** 4 floats a point for every user column, whatever its width. Points read their value; triangles blend their corners by barycentrics; segments and curves blend their two ends by u. A new mesh (`configure`) clears them; copies share them with the colours (`shareColors`).
- **LFPA rule:** after the Render Graph program comes the column table: `u16 count`, then per column `u16 scope index, u8 width, u32 output offset`. Core runs the program once per point and writes Color and each column.
- **Readers:**
  - **CPU:** `PointSetReadAttribute` (Attribute name, Type) lowers to `CpuParticlePointSetRuntimeRead1..4` (ops 0x9a, 0x92–0x94 by width) with the attribute number.
  - **GPU:** `PointSetRead` with `Resource` = the name and the declared type. `GpuPointSetBinding` sets `ComponentIndex` = 10 + k for the scope; an unbound read gets column `0xffff` and reads zeros. DSL: `pointSetRead("Glow:Float", location)`.
- **GPU block:** header word 24 is the offset of a table: a count, then one offset for each user column below it (0 = absent); word 25 is the pick lists (#101). `LiberaPointSetReadUser` in `PointSet.lsl` reads it.

### Location

Where a particle came from, or where it is going, in a Point Set:

    struct Location { uint32 set; uint8 domain; uint32 index; float u, v; }   // 16 bytes packed

- A vertex location uses `index`.
- A triangle location uses `index` plus barycentrics `(u, v)`.
- A bone location uses `index`.
- Reading an attribute at a triangle location interpolates the three vertices. Reading the same location later gives the moved value, so particles can stay stuck to a deforming surface.

On particles, the Location is one attribute:

- **GPU:** a `Float4` value `(set * 4 + domain, index, u, v)`. Indices stay exact below 2^24 elements; a kernel keeps it in a custom attribute when Update needs it.
- **CPU:** four custom channels, holding the integers bit-cast to `float`. This is exact, and the channels are already per particle.

## Sources

| Source | Domains | Static | Dynamic / Animated | Phase |
|---|---|---|---|---|
| Procedural Model | Point, Primitive | all vertex attributes from the Core view | re-evaluated when its parameters animate (CPU or GPU) | 1 |
| Topology | Point (nodes), later Edge | position, group, order; particle attributes through `NodeRef` | per frame | 3 |
| Particle system | Point | any particle attribute | per frame | 3 |
| Static engine mesh | Point, Primitive | baked at export | none | 4 |
| Skeletal engine mesh | Point, Primitive (bones as skin weights) | baked: rest position, normals, UVs, colours, bone indices and weights; morph deltas | skinned position and normal, from bone matrices (GPU) | 5 |
| Material-deformed engine mesh | Point, Primitive | as above | Animated: the engine's deformed GPU vertex buffer (Unreal Skin Cache, Unity `GetVertexBuffer`); per engine | later |

**Baking:** the engine plugin's import or export step writes the static attributes of an engine mesh into the package, keyed by mesh asset identity. At runtime no engine mesh is read on the CPU, so Unity Read/Write off and Unreal without CPU access still work. A source that needs data the package does not have reports a diagnostic naming the asset setting to change.

## Operations (Core, CPU and GPU)

- **Sample:** pick Locations from a Point Set. Modes:
  - Vertex (uniform)
  - Surface (area-weighted triangle, uniform barycentrics; today's behaviour)
  - Bone (planned; today bone groups weight Vertex and Surface picks, see Point Set Weight below)
  - By index

  A sample can be limited to a group and weighted by an attribute (for example, emit where `Color.r` is high, or where a mask texture sampled at `UV0` is bright).
  Done as **Point Set Weight** (Attribute Graph, between a source and its Point Set Output): one attribute lane mapped from Low (0) to High (1), or a mask when Low = High. Points pick by weight, triangles by area × mean corner weight; all-zero weights fall back to unweighted. Package: after a set's tags, u8 weighted, then u8 attribute, u8 lane, f32 low, f32 high. Core `PointSet::weight` keeps the running tables apart from the shared geometry, so engine meshes are weighted through a copy and a new pose keeps them (`shareWeights`). GPU: words 9-10 carry the weighted triangle table, words 16-17 the point table (18 header words a set). The viewer adds a Weight column. Verified on CPU, the C# GPU twin, Unreal, Godot and Unity (gpu-point-set-weighted.lfxp). Bone groups are attribute 6 (**Bones (skin weight)**, Skeletal Mesh only): the package adds u32 count + names after the high value; a point weighs its summed skin weight on the matching bones (`Name*` = prefix). Engines pass bone names with the skin (`set_point_set_mesh_skin(..., boneNames, boneNamesBytes)`, '\0'-separated): Unreal reference-skeleton names (baked as `BoneNames`), Unity `SkinnedMeshRenderer.bones[i].name` (baked as `boneNames`), Godot skin bind names (else the skeleton bone). Until names arrive the set picks unweighted. Verified in Core, .NET (two-bone quad), Unity (gpu-skeletal-bones-unity.lfxp: no particle on the Root face) and Godot (#210: gpu-skeletal-bones-godot.lfxp in `point_set_skeletal_mesh_smoke`, a Root / Hand_L skin; 0 particles on the Root face, 20 on the Hand_L face). Unreal passes names through the same call.
- **Read:** an attribute value at a Location, interpolated for triangles.
- **To Field:** splat a Point Set into a Local Field. Density comes from the points, distance from the surface, velocity from the frame-to-frame Position. The attributes chosen to **carry** become extra field outputs (one descriptor each, `Semantic::Custom`), so a particle born from the field can still read the mesh colour.
- **To Topology:** use a Point Set's points (or a group) as topology nodes, with their attributes looked up through the Location.
- **Sort Points (#183):** `PointSetSort` (Attribute Graph, one per set, not on curves or GPU sources) reorders the points and numbers strips. Core `PointSet::sort(SortOrder)` (`LbPointSetSort.cpp`) is a stable sort by (strip, key): key 0 keep, 1 axis, 2 angle around an axis through `center` (`atan2` of the next two axes, right-hand rule, [0, 2π)), 3 distance from `center`, 4 one attribute lane; strips 0 one, 1 `parts` equal runs (≤ 65536), 2 `floor(value / stripStep)` of one attribute lane. It permutes every column, triangle corners, bones/weights, morphs, the colour overlay and the user columns, drops the weight tables and bumps the revision. Package: after the Attribute Rule, u8 sorted, then u8 key, u8 axis, u8 descending, u8 strips, 3 f32 centre, u32 attribute, u8 lane, u32 parts, u32 strip attribute, u8 strip lane, f32 strip step. Engine meshes are sorted on their copy (a sorted set never takes the pose-only path). The topology read gives each point `id = (strip << 32) | (point + 1)`.
- **Point Order (#183):** topology rule 8 joins a Point Set topology's points by id, a strip each time `id >> 32` changes, skipping a point at the same place as the previous one. `desc.closed` (render config `topology.closed`, package u32 after `filterLength`) sets #186's `LIBERA_RIBBON_STRIP_CLOSED` on every strip and drops a last point that repeats the first. Point Set sources only (the compiler refuses others); not on the compute backend. A Point Set ribbon (`Definition::pointSet`) rebuilds its topology only when the read points change and places the strips every frame by the Draw Matrix, so the rule runs in the set's own space and no particle system is needed.
- **Surface Edges (#479):** topology rule 9 joins a Point Set topology's points along the edges of the set's triangles (`LbPointSetEdges.cpp`). Every edge counts once, also where two triangles share it. Corners closer than one millionth of the set's extent are one place, so a seam or a pole of a mesh gives no double lines. Particle and corner belong together as in Point Set Sample by Particle ID: corner = id mod corners, so a second round of particles joins among itself. Order-free and without a search: the cost follows the number of edges, not the distance between points. The set must have triangles; on the GPU the edges are packed once and each round reads them.
- **Merge Distance (#479):** a number on the Point Set Output, 0 for off. Core `PointSet::merge` (`LbPointSetEdges.cpp`, the same search as Surface Edges) runs after the sort and before the weight: a point no farther than the distance from an earlier one that stays is taken by it. Points, triangles and every attribute stay in the geometry, so UV seams and hard edges keep their corners; only who counts as a point changes. The points that stay are the point pick list (word 25 on the GPU, no shader change) and the set's `Chains` with `leaveOutGone`, so index and random picks, the count, the topology read and Constrain Points leave the others out, as they leave out a missing bone. Surface Edges numbers its edges by the points that stay. A captured Field takes them only, with ids that count on. After a Constraint, a taken point follows the one that stands for it, at its old offset. With a weight, the point that stays has the largest weight of its group. The rest pose decides and a new pose keeps the choice (`shareMerged`); a source that changes its form is merged each time it is rebuilt. Package: bit 2 of the byte that says "weighted", then f32 distance before the weight's own values; 0 writes nothing. Curves and GPU sources refuse it.

**Sections, picks, count and morph (#101).**
- **Sections** are attribute 7 of Point Set Weight (same package layout as bones: u32 count + names; `Name*` prefix, `#k` section k). Core `PointSet::setSections(first, count, names)` takes each section's first triangle (the first must be 0, starts non-decreasing; ≤ 1024). A triangle in a matched section weighs 1, others 0; a point weighs 1 when a selected triangle uses it; primitive weight = area × chosen. Engines call `set_point_set_mesh_sections` after `set_point_set_mesh`: Unreal material slot names (mesh description polygon groups, render-data and skeletal LOD sections; baked as `SectionFirst`/`SectionNames`), Unity the renderer's material per triangle submesh (`sectionFirst`/`sectionNames` in the bake), Godot the surface name, else its material's name. The editor accepts Sections only on Engine Mesh, Skeletal Mesh and Procedural Model sources (a procedural model is one section, `#0`).
- **Volume (#192, the inside of a shape)** is attribute 8, lane 0, no names. No card has it: the converter (`EmitShapeLowering.Fill`) gives it to a second, hidden set of a solid whose inside an emitter reads, so no other set is weighed. A triangle weighs the volume of its pyramid to the middle of the volume (`PointSet::weightByVolume`, whatever its area); every point weighs 1; a set without a volume picks by area. The emitter moves the place on the skin towards the middle, which the converter knows from `ShapeAbilities.Faces`, by the cube root of a random number; its Normal is the direction from the middle. Packet layout, GPU block and shaders are those of every weighted set.
- **Pick lists:** a weighted set keeps the elements with weight > 0 per domain. An index pick (index ≥ 0) counts through them (wrapping), and `pickCount` / Count op 0x96 return their size. GPU header word 25 points at 2 words (point list offset, primitive list offset); each list is a count followed by the indices; `LiberaPointSetPicks` reads them and `LiberaPointSetCount` returns the selected count.
- **Index mode** on Point Set Sample (`indexMode` wrap | clamp | fit, `fitTo`) is compiler-only: clamp lowers to `Min(index, Count - 1)`, fit to `Floor(index × Count(this) ÷ Max(Count(fitTo), 1))` with `CpuParticlePointSetRuntimeCount` and generic math. GPU kernels write the same formula with `pointSetCount`.
- **Point Set Count** (`PointSetCount`, builtin custom node 0x52) runs in the host Emission program: input 0 is a constant (set, domain); it reads `CustomNodeInvocation::pointSetCounts`, which `CpuParticleWorld::publishPointSets` fills (2 pick counts a set, ≤ 128 values) before the root starts and after every Point Set refresh. A set the engine has not sent yet counts 0. A child group publishes its own sets at its start time, before its first evaluation.
- **Point Sets in host graphs (#534):** Sample, Read, Read Attribute, Info and Sample Curve also work in the Effect Graph, a Graph Group, a Spawnable Group and an Emission. The converter (`HostPointSetLowering`) makes them the same runtime nodes as in Spawn and Update; Core has one implementation (`LbPointSetNodes`), so an effect and a particle that ask for the same place at the same step read the same bits.
  - **Order in a step:** a scope whose program reads a Point Set (`Program::readsPointSets`) refreshes its sets for the time of the step *before* it evaluates; the system tick that follows finds them ready and does not refresh again. A program without these nodes takes the old path. So births, a Matrix and a signal read the shape of the same step. Points made of particles, events or topologies are those of the last step, as in Spawn.
  - **Nothing there:** an empty set, a mesh or External Points that the engine has not sent yet, and GPU points before their read-back give an empty Location; every read of it is zero and the counts are 0, as in Spawn. No older memory is read.
  - **Random picks** follow the seed of the instance and the Random stream, once for the whole effect, and stay for the whole play. An Emission of a system with a seed source of its own follows that source.
  - **Not here:** Render Graphs, Custom Topology, Point Attributes and the preview's motion graph (`places`): they run apart from the step that makes the sets. **Curve uniform** picks need the particles and are refused in a host graph; Follow Curve moves a particle and stays in the stages.
  - Test: `--host-point-sets` compares each host value with the Update stage of a particle; `--node-places-export` puts every node into every place that it names and exports.
- **Bone Indices / Bone Weights** are Read columns 24/25 (GPU attributes 8/9 → runtime columns 24/25, `LiberaPointSetReadBones`): the point's four bones and weights; a primitive location uses the corner with the largest barycentric; unskinned sets read 0.
- `CpuPointSetMorph` and `GpuPointSetMorph` (samples until #368, now the test graphs of `Tests/MorphFixtures.cs`); test `--point-set-morph` (count = sphere points, particle i lands on torus point ⌊i × nB ÷ nA⌋, a weighted half counts and picks 175 points).

The GPU versions are Shader SDK modules (`Core/Shared/Shaders/PointSet/PointSet.lsl`), ops 57 Sample, 58 Read and 59 Count. They need no new engine binding: Core appends the scope's Point Sets to the World Field GPU block that every engine already uploads each frame (`point_set::packGpu`, located by header word 26):

    block + 0          set count
    block + 1 + 12*s   points, triangles, offsets of Position, Normal, Tangent, UV0, UV1, Color,
                       triangle indices, running area table, total area (float), flags (1: lines)
    columns            float, interleaved per point (3, 3, 4, 2, 2, 4 lanes)

Offsets are relative to the block. Surface sampling binary-searches the running area table; the three random values come from the particle seed and the stream, so Spawn and Update agree. A C# twin of the module in `Tests/PointSetGpuTests.cs` walks the same words.

## Package

- One Point Set table per scope (in the CPU package, after the World Field table; always present, possibly empty), in Attribute Graph order, shared by CPU systems and GPU programs; a flag says whether a GPU particle reads it, so Core packs it for upload. Each entry holds:
  - the source (procedural model reference, topology name, particle system, or engine mesh identity)
  - the declared attributes, with type, semantic and rate
  - groups
  - the baked static blobs
- Emitters, goals and readers refer to a set by index and to an attribute by name, resolved to a column at load.
- Formats are versioned as usual (prerelease: no readers for older formats).

## Editor

- **Attribute layer:** a fourth graph layer next to Effect, Field and Topology, with its own root card ("Point Sets"). Nodes there create Point Sets (Procedural Model, Engine Mesh, Topology, Particle System), add or convert attributes, and define groups. The Effect Graph refers to a Point Set by name, as Ribbon renderer refers to a topology.
- **Effect Graph nodes** (replacing the CPU mesh emitter nodes):
  - **Point Set Sample**, in Spawn: outputs a Location.
  - **Read Attribute**, in Spawn, Update or Render: takes a Location and an attribute name; the output is typed by the attribute.
  - **Point Set Info:** counts and bounds.

  The same nodes work in CPU and GPU particles; the GPU kernel graph gets the matching ops.
- **Spreadsheet panel:** selecting a Point Set node lists rows (elements of the chosen domain) and columns (attributes), with type and semantic in the column header.
- **3D view:** a light viewport, sharing the procedural preview renderer, draws points, the mesh and topology lines. Selecting rows highlights them in 3D, and clicking in 3D selects rows.
- **Card flow (#106, 2026-12-09):** the Attribute Graph is drawn like World Field and World Topology, as cards flowing from top to bottom (`Editor/Views/Graph/LayerFlowView.cs`, Attribute details in `LayerFlowView.Attributes.cs`). The flow is laid out from the wires, so node positions of older graphs are ignored (no conversion). Source cards show point and triangle counts (`Editor/Services/PointSets/PointSetCardStats.cs`: a Procedural Model evaluated at time 0, a Procedural Spline by Core, an Engine Mesh from the engine's preview, "waiting for the engine" until then); Engine Spline and External Points show their slot; the Output card shows its name, tags (a Tags… button) and a thumbnail (with a Point Set Weight, of the points it leaves: `WeightedPoints.cs`), and a double click opens the viewer. The root Attribute card lists each Point Set with its point count.
- **Point Attributes (#106):** a card between the source and the Output (one per Point Set, before or after Point Set Weight) that owns a value graph, like a Custom Topology. Its context nodes are **Point Set Point** (position, normal, color as Render Particle reads; index, count, fraction, u, v as custom slots) and **Point Noise** (the Procedural Field's FBM of the position, 0..1, as a custom slot). `PointAttributeCompilation` compiles it to "LFPA" (slot table + LFRG program, output `color`), written after the Point Set Weight record in the LFPS entry (u32 length, 0 = none). Core (`LbPointRule.cpp`) runs it with the Render Graph evaluator once per point whenever the set is (re)built — before weighting — and stores the result with `PointSet::setColors`, an override of the Color column that leaves the shared geometry alone (a skinned set's new pose keeps it through `shareColors`). The GPU block packs the override, so GPU particles read the same colours. The viewer runs the same rule through `libera_point_set_attributes_preview`. Verified in .NET (`--particle-samples`: preview and native CPU particles) and on the GPU of all three engines with `gpu-point-set-attributes.lfxp` (the CpuPointAttributes rule on the Sphere, `@Color = pointSetRead("Color", …)`: red = green in 0..1 and varying, blue = alpha = 1) — Unreal `Libera.Runtime.PointSetGpu`, Godot `point_set_gpu_smoke.gd`, Unity `LiberaPointSetGpuVerification`.
- **Point Attributes write Normal (#491):** the Render Output has an optional output `normal` (Float3). Nothing connected: the LFRG has no such output, so the rule and the package are the bytes of before. Connected: `LbPointRule.cpp` brings it to length 1 and keeps the point's own Normal where the result is zero (below 1e-12) or not finite; `PointSet::setNormals` stores it beside `setColors`, 12 bytes a point, in front of the shared geometry. Everything that reads the column gets it: points, blends on a triangle (at length 1 again; the face's own normal when the corners cancel), Point Set Weight, Sort Points, freeze, the GPU block. No shader and no plugin changed.
  - *Pose.* The rule reads the points at rest, without pose and morph weights, and writes a Normal of the rest pose; the skin then turns it on the CPU (`corner`) and in the shader. Before #491 a mesh that had its pose already gave the rule the posed points, although the manual says reference pose; that mattered little for Color and would have turned a Normal twice.
  - *Morphs.* Their normal deltas belong to the shape's own Normal. A written one leaves them out: on the CPU in `corner`, for the GPU as zeros in the packed deltas.
  - *Tangent and Binormal* stay those of the shape. A Tangent goes along the texture, which the card does not change; a reader that needs a full frame around the new direction makes one from it.
  - *Splines* make their Normal from the frame at every place on CPU and GPU, so a value at the knots would be read by nobody: the converter refuses it, and `setNormals` too.
  - *The drawn model* is made by another route and does not change. The card's help says so.
- **Engine meshes in the editor:** the editor has no engine geometry today. Two ways in, in order: the engine connection sends a mesh preview (positions, triangles, UVs) for the asset, and a glTF/FBX import for offline work. Until one arrives the spreadsheet shows the baked attribute names, with no 3D.

## Phases

1. **Core and editor, procedural source, CPU:** Point Set and Attribute in Core; the Attribute layer and root card; Point Set Sample, Read Attribute and Point Set Info replace the CPU mesh emitter nodes; package table; CpuMeshSurface and the docs regenerated. Unreal first, then Godot and Unity.
2. **GPU:** Shader SDK modules for Sample and Read; GPU particles emit from procedural Point Sets.
3. **Routes through Field and Topology:** To Field with carried attributes; To Topology; particle systems as sources. Done:
   - **Particle Points** (`PointSetParticles`): a CPU particle system's live particles, captured after each step.
   - **Carried colour:** each World Field source point carries an RGBA8 colour (a particle's colour, or a Point Set point's `Color`). The World Field output `color` (selector 23, Float4) is the nearest point's colour. The GPU block stores it in each packed point's fourth word; the CPU node is `CpuParticleWorldFieldColor` (op 0x75).
   - **A Point Set as a topology Source:** a Topology Source may name a Point Set. The ribbon render config gets `sourceKind "pointSet"`, and the engines read it as `field = kLbPointSetTopologySource (0x10000) + index` through the Field topology path.
   - **Topology Points** (`PointSetTopology`, table source kind 2): Core runs a topology rule over particles, a remembering Field or another Point Set after each step. Its strips (`libera_ribbon_topology_strips`) become a line set: every segment is a primitive stored as (a, b, b), weighted by length, and sampled at u along it (v = 0). GPU header word 11 bit 1 marks it. This closes Attribute → Topology → Emission and Attribute → Field → Topology → Emission.
   - Samples: CpuParticlePoints, CpuPointSetField, CpuPointSetTopology (#368: holds what CpuPointSetFieldTopology showed too).
4. **Static engine meshes:** export-time baking per engine; editor mesh preview over the engine connection. Done:
   - **Engine Mesh** (`PointSetEngineMesh`, table source kind 3): the package names an asset identity. After creating a host, each engine reads `pointSetMeshIdentities()` and calls `setPointSetMesh(identity, vertices, indices)` before the first step. The vertices are in mesh space, 18 floats each (the Procedural Model vertex). Core converts them with the host's coordinate basis. The C ABI is `libera_spawnable_host_point_set_mesh_identities` and `libera_spawnable_host_set_point_set_mesh`. A mesh nobody supplies stays empty: Core tells it once (the table has the names of the sets then, flag 4), and `takePointSetAssetsTurn` lets the engine try again twice a second (#581).
   - **Unreal:** the identity resolves through Asset Bindings, then as an asset path. In the editor the component reads the Static Mesh's MeshDescription and saves it in `PointSetMeshBakes`. A cooked build reads that bake, or the LOD 0 render data when `bAllowCPUAccess` is set. Bake Point Set Meshes (a Call In Editor button) refreshes the bake.
   - **Unity:** the identity resolves through the binding asset's render assets. In the editor the mesh is read even without Read/Write, and a non-readable mesh is baked onto the binding asset (`pointSetMeshBakes`). Players read readable meshes directly and use the bake for the rest.
   - **Godot:** `set_mesh_binding` meshes are read directly with `surface_get_arrays`. Only triangle surfaces count.
   - **Editor preview:** `asset_mesh {path}` → `asset_result` with operation `mesh`: `axes` and `unitsPerMetre` (the engine's coordinate basis), `sourceTriangles`, and base64 `positions` and `normals` (float32 xyz) and `indices` (uint32). At most 16384 vertices and 16384 triangles; a larger mesh sends every k-th triangle. The editor converts the mesh to effect space and caches it (`EngineMeshPreviews`). The Point Set viewer shows it, and the editor's native preview hosts supply it.
5. **Skeletal meshes (GPU):** baked weights and rest pose, per-frame bone matrices, GPU skinning of sampled locations; groups from bones; morph deltas. Done, with bone groups (Point Set Weight, above) and morphs:
   - **Skeletal Mesh** (`PointSetSkeletalMesh`, table source kind 4): an engine mesh identity whose set is skinned. The engine gives the reference pose (`setPointSetMesh`), then four bone indices and weights per vertex once (`setPointSetMeshSkin`), then the pose before every step (`setPointSetMeshPose`: one row-major 3x4 matrix per bone, reference pose to current pose, in host space, converted by the coordinate basis). `pointSetSkinnedMeshIdentities()` lists the identities that are skeletal. The C ABI is `…_point_set_skinned_mesh_identities`, `…_set_point_set_mesh_skin` and `…_set_point_set_mesh_pose`.
   - **Skinning at read:** `PointSet` shares its geometry between copies, so a new pose costs one copy of the matrices. `read` skins each corner it touches: Position as a point; Normal and Tangent as directions. Sampling by area uses the reference pose. The GPU block has 26 header words per set (12 bones, 13 weights, 14 pose, 15 bone count; flags bit 2 = skinned; 16/17 point weights; 18 morph deltas, 19 morph count, 20 morph weights; 21–23 curves, see `spline-point-sets.md`; 24 user column table, #107; 25 pick lists, #101). `PointSet.lsl` skins the same way. A pose-only change rewrites just the pose words (`patchGpuPoses`). CPU particles read skinned sets too: skinning happens per sample, so it costs no more than on the GPU.
   - **Unreal:** a skinned mesh component on the owner with that mesh (or the only one). Poseable Mesh works too. In the editor the component bakes LOD 0 of the imported model (soft vertices, section bone maps remapped to the reference skeleton, the four strongest influences) into `PointSetMeshBakes`. Each pose is `inverse reference * component-space transform`.
   - **Unity:** a Skinned Mesh Renderer with that mesh, on the effect's object or a child. `mesh.boneWeights` are baked onto the binding asset when the mesh is not readable. Each pose is `renderer.worldToLocal * bone.localToWorld * bindpose`.
   - **Godot:** the MeshInstance3D showing the bound mesh with a skeleton (`ARRAY_BONES` and `ARRAY_WEIGHTS`, first four). Each pose is `instance⁻¹ * skeleton * bone global pose * skin bind pose`.
   - **Morphs** (blend shapes / morph targets, ≤ 256 a mesh): `setPointSetMeshMorphs(identity, deltas, vertexCount, morphCount)` once (morph-major, 6 floats a vertex: position delta as a Vector, normal delta as a Direction, host space), then `setPointSetMeshMorphWeights` whenever they change (the engines send them with the pose, before every step). Reads add `sum(weight * delta)` to Position and Normal before skinning; sampling by area stays on the rest pose. A weight-only change rewrites just the weight words. C ABI `…_set_point_set_mesh_morphs` and `…_set_point_set_mesh_morph_weights`. Unreal bakes `GetMorphTargetDeltas(0)` (SourceIdx = soft vertex) into `Morphs`/`MorphCount` and sends `MorphTargetWeights`; Unity bakes each blend shape's last frame and sends `GetBlendShapeWeight / frame weight` (in-between frames are not followed); Godot reads `surface_get_blend_shape_arrays` (absolute in either mode: delta = shape - base) and sends `get_blend_shape_value`. Verified in Core, .NET, and the skeletal tests of all three engines (a +1 m morph on top of the 2 m bone lift). The editor previews a Skeletal Mesh in its reference pose: Unreal's `asset_mesh` reads LOD 0 of the imported model (test Libera.Editor.EngineMeshPreview with SkeletalCube); Unity and Godot already load any `Mesh`, skinned or not.
6. **Spreadsheet and 3D view.** These can start alongside phase 2, as soon as Core can produce a table for the editor. Done: double-click a Point Set Output.
7. **Samples and tutorial:** one sample per route and a five-minute tutorial (English and Japanese). Done: CpuMeshSurface (Attribute → Emission), CpuPointSetField, CpuPointSetTopology and CpuParticlePoints in `Editor/Assets/Samples`; the tutorial is `docs/site/point-sets.md` (and `ja/`), with screenshots from `--point-set-documentation`.

## Decisions (2026-12-09)

1. Point Sets live in their own **Attribute layer**, with a root card. They are shared across systems, the same way Topology is.
2. Attribute names are **plain names** (`Position`, `Normal`, `UV0`, …), matching the rest of LIBERA FX.
3. On CPU particles, the Location takes **four custom channels**. The CPU particle format stays unchanged.
4. The editor gets engine mesh previews over the **engine connection**. glTF/FBX import comes later, if at all. Phase 1 needs neither, because procedural sources come first.
