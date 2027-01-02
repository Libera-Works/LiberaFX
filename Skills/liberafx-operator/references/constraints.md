# Constraints: ropes, chains and cloth

## CPU particles

- Ropes, chains and cloth (CPU particles): put a **Constraint Solver** (`CpuParticleConstraintSolver`, one per card)
  into a Constraint card of the particle's Connect: `libera_graph_particle_connect` action `add`, kind `constraint`
  (it brings its solver and takes the nearest ◆ above), or `libera_graph_enter` with nodeId `"constraint"` for the
  first one. Any number of Constraints; each runs once a step in its place for all particles, and a lower one wins. To
  keep every particle out of a floor, give all of them the same shapes: a lower Constraint without the floor can push
  a particle through it. Nothing is wired to a Constraint from Update, and its graph holds no math.
- The solver builds no links: `stretchTopology` names a ◆ of a Topology card ABOVE it in the same Connect (Source →
  Chain / Custom Topology (Link To) / Spatial … → Topology Output; Merge combines rules; Trail and Radial are refused)
  and every pair it joins is a link; optional `bendTopology` names a second, softer one (`bendCompliance`).
  Optional `tetherTopology` names pairs that only may not go farther apart than `tetherLength` (1) times the distance
  they were joined at: Custom Topology with Link To = 0 ties a rope to its pinned first particle, so it does not
  stretch at few iterations. The
  Topologies above a Constraint join the particles at the places where the step began (or where the Constraint above
  left them); ribbons draw every ◆ at the final places, so drawing needs no second Topology below. Problems
  `NoTopology` and `Below` have a way out: action `repair`.
- Settings of the solver: `iterations` 1–32, `substeps` 1–8, `compliance` (0 = rigid), `damping` 0–1, `breakStretch`
  (0 = never, else > 1).
- **Constraint Shape** nodes (`CpuParticleConstraintShape`, `shape` plane/sphere/box, at most 8) go above it,
  connected from card to card down to the solver (`shapes` pin). They hold linked particles inside the iterations; the
  solver's `collideRadius` and `collideFriction` count for all of them (Point Sets: `PointSetConstraintShape` in the
  Constrain Points chain).
- Rest lengths are captured the first step a link is used, so lay the particles out in Spawn (Burst = count, Rate 0).
  Pin with the advanced **InvMass** pin of Particle Stage Output (default 1, 0 = pinned; e.g. `min(k, 1)` with k =
  Particle ID − 1); a pinned particle still runs Update, so multiply forces by Particle Stage Input's InvMass. The
  advanced **RestScale** pin beside it (default 1, negative = 0) scales the rest length of the particle's links (the
  mean of both ends). Particle Stage Input's **Tension** reads the stretch of a particle's links.
- Samples: `CpuConstraintRope`, `CpuConstraintCloth`, `CpuConstraintClothOnBall` (shapes).

## GPU particles

- Ropes and cloth on GPU (see `gpu_describe` → `constraints`): the same cards as on a CPU Particle. Build the links in
  a Topology card of the particle's Connect (rope: Source → Chain with `maxSegment` → Topology Output; cloth: Custom
  Topology rules to the row neighbour and the row below), then add a Constraint card below it
  (`libera_graph_particle_connect`, `add`, `constraint`) and set its Constraint Solver. The first Constraint declares
  the attribute `InvMass`: write `@InvMass = 0` in Spawn to pin a particle, and scale forces by `@InvMass`. Optional
  Float `RestScale` and `Tension` work as on CPU. At most 8 links a particle and Constraint (lowest partner ids kept)
  and 8 Ribbon / Topology Points / link topologies (one a merged branch) a system. Attributes starting with
  `__Constraint` are reserved.

## Points without particles

- Constraints without particles: put **Constrain Points** (`PointSetConstrain`) between a Point Set's source and its
  Point Set Output in the Attribute graph (`stretchTopology`/`bendTopology`/`tetherTopology` name ◆ topologies whose Source is that
  Point Set, e.g. closed Point Order; `gravity` vector3 plus the solver settings; `field` names a ◇ Field whose Force
  times `fieldStrength` is added to gravity). The Constraint then owns the points and publishes the constrained set
  under the set's name. Point Attributes Float columns `InvMass` (0 pins), `RestScale` and `Tension` (written) are
  used when declared. Not for splines, Skeletal Meshes or Topology Points. Sample: `DirectRubberBand`.
- On shared points every publisher is one chain in the order of its points and takes it away when it goes; register
  `InvMass` as an attribute of the shared name to pin the hook. Sample: `DirectSharedChains` (one effect, every
  chandelier's chain, World Field wind).

## Broken links

- Where links broke: **Event Points** (`PointSetEvents`) with `events` = `broken`, `system` = a CPU particle system
  with a Constraint Solver or a constrained Point Set, `breakStretch` above 1. One point a link, one frame later:
  Position the middle, Normal the direction, UV0 (stretch, random), UV1.x rest length, Float attributes `PointA` /
  `PointB` its two ends.
- A CPU ribbon over the Stretch or Bend topology of such a Constraint tears at the broken links by itself; there is no
  setting. GPU ribbons do not yet.
