# Fields and fluids

## World Field

- Tags are dotted names such as `Ki.Blue`. They are the `liberafxTags` parameter of a node or of the Field layer
  container (effect tags).
- Field kinds (Primitive, Composite, Procedural, Derived, Line Velocity, Simulation, Particle) are nodes here when the
  installed editor has them; check `libera_graph_list_node_types`.
- At the root, the cards appear as layer container nodes (kinds `FieldLayer`, `TopologyLayer`, `AttributeLayer`).
  Enter one with `libera_graph_enter` and return with `libera_graph_up`, as with a group.
- To make particles react to other effects: tag the source system, turn on its Write to World Field, add a collecting
  node in the World Field graph with a Field name, then read that name with a **World Field** node in the receiving
  particle's Spawn or Update. An effect played alone sees only itself unless **Exclude this effect** is turned off.
- Read several outputs of one Field with **one** World Field node: it searches once for all of them, two nodes search twice.
  `position` reads at another place; `enabled` off makes no search (outputs as with nothing near, Distance = Radius).

## Local Field

- **Local Fields** (such as Fluid 2D velocity or a Flow Map Field) are read only inside the same effect: a scope sees
  its own and its ancestors' Local Fields, never a sibling's.
- Each scope (root, Spawnable Group) can also have a **Local Field graph** (hidden `LocalFieldLayer` container; enter
  it with `libera_graph_enter` and nodeId `"localField"` from the scope's graph, created when missing). It holds the
  World Field kinds Primitive, Procedural, Composite, SDF (with SDF Shape), Derived, Line Velocity and Particle,
  without tags (Physics and Linger are build errors there), and the scope's **Fluid 2D, Fluid 3D and Flow Map Field**
  nodes: they can be added only in a Local Field graph, placed by an Owner Matrix / Transform / Matrix Compose /
  Matrix Multiply wired into their Draw Matrix in the same graph.
- CPU particles (World Field node) and GPU particles (`worldField`) read a Local Field by its Field name. Field names
  are unique in the effect across World and Local. Reading a sibling's or child's Local Field is a build error.
- A Derived Local Field reads particles as of the frame start (one frame late).
- A Local Field **Collect Libera Particles** (#202) collects only this effect's own tagged Point Set Outputs and
  tagged particle systems (same tags, never other effects') and pulls toward them; with Remember on it keeps the
  points for a Local Topology Source.

## Kinds of Fields

- A Derived Field with `source` 2 (Curve) reads a curve Point Set (`pointSet`): pull (`strength`), `flow` along the
  line, `swirl` around it.
- A Line Velocity Field (`WorldFieldLineVelocity`: `topology`, `radius`, `strength`) gives the Velocity of the nearest
  place on moving lines, and Force = Velocity × `strength`. It does not fade: wire it into A and a Derived Field of
  the same topology into B of a Composite Field with `operation` 1 (Multiply). The lines must be made by CPU
  particles.
- A Particle Field (`WorldFieldGather`, World or Local Field graph) gathers one CPU or GPU particle system of its
  scope (`system` = its name) into a grid (`extent`, `cell`; at most 64 cells an axis, 32768 in all, 65536 particles):
  `channel` 0 Density (Force pushes away from crowds), 1 Velocity (Force = mean velocity × `strength`), 2 Attribute
  (`attribute` = the name of a custom attribute); Influence = particles ÷ `fullDensity`. A CPU system is read 1 frame
  late; a GPU system is read back 2–3 frames late (the node shows ~KB/frame). Samples FieldParticleVortex,
  FieldParentExplosion.
- Collect External Shapes (`WorldFieldCollectExternal`) reads the shapes a game's Libera Field Source registers (Actor
  Field): `push` 0 Out (negative `strength` pulls in) or 1 Around (turns around the shape's up axis); each shape
  multiplies `strength` by its own Strength. The World Field node's **Channels** output (Float4, GPU
  `worldField("Name:channels", p)`) is the four values the game set on the nearest shape. Bones, ignored effects and
  Enabled are set on the engine component, not in the graph. A Local Field graph cannot collect external shapes.
  Sample FieldActorSwarm (with Spring to Home).

## Numbers of a Field during play

- Every number of a Field card that is a pin (`libera_graph_describe_node_ports` lists them: `radius`, `strength`, `delay`, `growth`, `offset` …) takes a wire
  or a formula in the Field graph, like a pin anywhere else. Value nodes (maths, Effect Age, `InputProperty`) go into the
  Field graph itself; signals and particle values do not.
- A value of the graph around is read by name: a `NamedRerouteDeclaration` there, a `NamedRerouteUsage` with the same
  `name` in the Field graph. A name that the Field graph declares itself wins.
- A Field has the numbers of the last finished step. `delay` counts until the Field has begun, a Burst pushes once,
  `growth` adds up. A number out of range is brought to the nearest allowed one and told once (note FieldNumber).
- Without a pin: grid `extent` and `cell`, `offset` of a Particle Field, `maxSources`, `thickness` of Scene Depth and the
  settings of bakes. The refused wire says why. An SDF bake refuses wired shapes and a wired `radius`.

## Fluids

- The source of a fluid, 2D and 3D: with `sourceSetsSpeed` true (preset) what is inside it moves at `sourceVelocityX/Y(/Z)` in m/s, at any radius; 0
  holds the flow still there. False: it only pours, and the flow carries that away (rising by heat alone, rain on a pond). A push without a set
  speed is the force kind `SourcePush` (m/s², acts inside the source while it is on). Water is never faster than `maximumWaterSpeed`.
- Fluid 2D only: `sourceRing` > 0 makes the source a ring of this radius (m), `sourceRadius` to both sides of the line; a `sourceRadius` much larger than the
  domain pours everywhere. `drainStrength` > 0 (1/s) with `drainX/Y` (0..1) and `drainRadius` (m) takes fluid away there and draws the flow in. A Pull-in
  Field or a force towards a point does not: use the drain.
- **Shape of a smoke** (Fluid 3D, smoke only): wire an SDF Field to the pin `filledBy`, or write its name in the parameter `filledBy`. The Field's `radius` is the
  soft edge; `fillAmount` is the density inside, `fillErosion` 0..1 with `fillErosionSize` (m) eats from the edge. `still: true` for a cloud or mist that does not
  move: no simulation, made again only when the shape changes, and no Field or particle reads it.
- To let a fluid carry particles: tag a Fluid 2D / 3D, turn on its Write to World Field, collect it with **Collect
  Libera Fluids** (`WorldFieldCollectFluids`) and add that Field's Force to the particles' Velocity. The engine reads
  the fluid back from the GPU 2 to 3 frames late; the editor preview shows no fluid flow in the Field, so verify it in
  a connected engine (sample `FieldFluidCarry`).
- Fluid grids belong to each playing fluid and are sized by its grid resolution (about 144 bytes per cell). Games
  prewarm packages that contain fluids during loading and reuse grids from a size-keyed pool; a fluid that would
  exceed the profile's `fluidMemoryMiB` does not start (dropped and counted, the rest of the effect runs). When asked
  about first-play hitches or fluid memory, point to "Preallocate fluid grids" in docs/site/engine-integration.md
  instead of lowering the resolution.
- Spray of water (#399): `libera_add_spray` with the node id of a Fluid 3D with water (outside Spawnable Groups) adds
  Event Points (`events` = spray) and a GPU Particle whose drops end in the water by the module **End in Water**.
  Change Amount and From speed on the Event Points; sample `Fluid3DSpray`.
  `foam: true` adds foam in its place (`events` = foam, From speed 0.3): patches that lie on the water by the module
  **Stay on Water**. Call the tool twice for both.

## Bake

- A Simulation Field can be baked: `libera_field_bake` (node id) runs the effect for the node's `bakeSeconds`, stores
  the grid (`bakedData`) and sets `playBaked`; `clear=true` removes it. Something must read the field while baking;
  re-bake after editing the source (the status says "out of date").
- On a Flow Map Field node (`bakeField` = a World Field name, `bakeTime`, `bakeHeight`, `bakeResolution`) the same
  tool writes `Baked/<node>.png` next to the saved project and sets `scale`; the user imports the PNG into the engine
  (linear) and sets `assetPath`.
- On an SDF Field node (`WorldFieldSdf`, shapes = a chain of `WorldFieldSdfShape` through `previous` into `shapes`) it
  bakes the shapes or `bakeMesh` (OBJ, PLY, glTF, FBX; placed by `bakeMeshUp`, `bakeMeshFront`, `bakeMeshUnit`,
  `bakeMeshMirror`) into a distance grid and sets `source` = 1; GPU `collide("<sdf>:position", …)` also works on SDF
  Fields.
- A Point Set can be a shape itself, without a bake: `WorldFieldSdfShape` with `primitive` = 5 and `pointSet` = its name (Procedural Model, Point File,
  curve). `thickness` is for sheets and lines, `cells` = 0 chooses the grid. `center` and `rotation` stay live. A set that changes its shape while
  playing, an engine mesh and external points are refused.
- On a Point Set Output (Attribute graph) it freezes the set as built at 0 s into `frozenData` and sets `useFrozen`;
  the package then carries the points instead of the source. Curves and engine-fed sets cannot be frozen.
