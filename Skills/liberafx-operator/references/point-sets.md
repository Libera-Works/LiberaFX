# Point Sets (the Attribute graph)

- Sources of a Point Set: procedural shapes, procedural splines, engine meshes, skeletal meshes, engine splines,
  external points; each point has Position, Normal, Tangent, UV and Color. Point Attributes computes Color and your
  own named columns per point.
- Engine mesh points are in the mesh's own space (from its pivot), converted to metres Y up; the level actor's
  transform is not applied (attach the effect or wire Owner Matrix). Point Set Weight `low` / `high` on Position `y`
  are heights in metres from the pivot, not fractions; pick a tip with PointSetSample `domain` "vertex".

## Emit from points

- To emit from a shape: add a Point Set in the Attribute graph with a **Point Set Output** name, then read it with
  **Point Set Sample** in a particle's Spawn stage.
- A Point Set can also feed a World Field (tag its output) or a Topology Source. Engine and skeletal mesh Point Sets
  need a connected engine that supplies the mesh; procedural ones work anywhere.
- One particle per point / morph (#101): **Point Set Count** (`PointSetCount`, Emission graph, `pointSet`, `domain`
  vertex|surface) into the Initial Burst value; in Spawn, Particle ID → Point Set Sample `index` (`domain` vertex).
- For a second set of another size use `indexMode` = fit and `fitTo` = the first set (also wrap | clamp), Read
  Position → Particle Stage Output `target`, and Arrive in Update. On the GPU: `pointSetCount("Set:points")` and
  `floor(particleId * countB / countA)` by hand.
- Read Point Attributes has BoneIndices / BoneWeights (Skeletal Mesh; GPU `pointSetRead("BoneIndices", l)`).
- Part of a shape: **Point Set Weight** (`PointSetWeight`) `attribute` = a channel (with `lane`, `low`, `high`),
  `Bones` (Skeletal Mesh, `bones` = `"Hand_L*, Spine"`) or `Sections` (material slots of an Engine/Skeletal Mesh or
  Procedural Model, `sections` = `"Visor, Body*, #1"`). A weighted set counts and indexes only its selected part.

## Curves

- To emit along a curve: use a **Procedural Spline** as the Point Set's source (`knots` is a JSON list of
  `{"position":[x,y,z]}`, Catmull-Rom by default; `closed` loops it). Surface sampling spreads particles evenly by
  length; reading the location gives the point (Position), its direction (Tangent), a non-twisting Normal, UV0.x = how
  far along the whole curve, and (advanced) Binormal and Scale. Point Set Sample's `domain` also takes `curve` (Index
  = global u 0..1), `sweep` (u = effect time / `duration` seconds) and `uniform` (one step's spawns spread evenly).
- **Sample Curve** (`PointSetCurveSample`) reads any `u` and outputs the frame and a Curve Matrix; **Follow Curve**
  (`PointSetCurveFollow`, a signal node for the Update chain) sets the position from u = start + speed × age, circling
  at `radius` / `angularSpeed` (deg/s), `end` = loop | clamp | kill; do not also wire Position into Attributes Output.
- GPU DSL for curves: `pointSetSample("Set:curve", u)`, `pointSetSample("Set:sweep:2", 0)`,
  `pointSetSample("Set:uniform", 0)` (a second input is the number of the curve in a set of several),
  `pointSetRead("Binormal" | "Scale", location)`.
- **Engine Spline** (`PointSetEngineSpline`, params `slot`, `count` = most splines 1..16) reads game splines by slot;
  extra splines are named `Name#1`, `Name#2` …; empty until the game sends them (UE Spline Component, Unity Spline
  Container, Godot Path3D).
- **External Points** (`PointSetExternalPoints`, param `slot`) is a point list the game sends (no triangles: pick
  `vertex`). Neither has a preview in the editor.

## Files and text

- To emit from a model or a scan in a file (#115): add a **Point File** node (`PointSetFile`) to the Attribute Graph,
  wire it to a Point Set Output and call `libera_point_file` (nodeId, file, up, front, metresPerUnit). OBJ and PLY do
  not say their axes or unit: ask the user. glTF (.glb, .gltf) and binary FBX do: leave them out. Check `sizeInMetres`
  in the answer (a person of 180 m means centimetres). The points stay in the project; after the file changed call the
  tool with the nodeId only. Change its settings with the tool too. Sample CpuPointFile: one particle for each point.
  For one particle on each point of a model pass `pointsFrom` "surface" and `count`: evenly spread points in place of
  the vertices (points only; to emit anywhere on the faces keep the vertices and pick Surface). `values` in the answer
  lists the other numbers of the file (intensity, flow): pass those you want as `values` ("intensity", or
  "Glow=intensity" for another name) and read them with Read Point Attribute (`PointSetReadAttribute`).
- **Join Lines** (`PointSetJoinLines`): inputs `lines1` to `lines8`, output `points`; one Point Set with the lines of Procedural Splines, Texts
  with `points` `curves`, Branches or other Join Lines, in the order of the inputs. A ring and its hole for one Fill, or a few strokes for one Sweep.
- Lines that branch (#657): a **Branches** node (`PointSetBranches`) between a Procedural Spline, a Text with `points` curves or another Branches
  and the Point Set Output: lightning, cracks, roots, trees, veins. `levels`, `count`, `from`, `to`, `angle`, `around` sides|turn|random,
  `plane` upright|ground, `length`, `lengthCurve`, `width`, `kinks`, `kinkSize`, `smooth`, `pull`, `random`, `seed`, `variants`. Each line has
  `Level`, `Width`, `Begin`, `Span`, `Variant`, `Random` (Read Point Attribute, no wire on `location`). Skin: a Sweep along the set with
  `radius` = `Width * 0.05`, `end` = `(Grow - Begin) / Span`; one of the variants: `- abs(Variant - Chosen) * 1000` on `end`. In a picture:
  Distance to Lines from the Point Set. Lines are made at export. A model with such pins has 16,384 vertices at most: few `segments` and `sides`.
- Points in rows and columns (#358): **Point Grid** (`PointSetGrid`) as the Point Set's source, for a cloth, a floor of
  lights, a wall or a block. Never make a grid from Particle ID with divide, floor and modulo. `columns`, `rows`,
  `layers`, `spacing` in metres, `stands` floor|wall; centred on the origin, at most 65,536 points, no triangles. Point
  index = column, then row, then layer, and particle i takes point i: Point Set Sample on vertices with Births before
  (Particle ID - 1). Read Point Attribute gives `Column`, `Row`, `Layer` (Float, from 0).
- Words of particles (#116): a **Text** node (`PointSetText`) as the Point Set's source in the Attribute Graph; start
  from `CpuTextBurst`. Set `text`, `font` (a family name, a font file, "" = the editor's Inter), `secondFont` (for the
  letters that the first one lacks) and `weight` like any parameter: the card takes the letters from the font at once,
  and never needs it again. `pairs` true lets AV stand closer (false when you add the node; set it for a new text); `vertical` true writes
  lines that go down and from right to left: Latin words are turned, full-width letters stand. `points` outline|fill|both, `spacing` in metres (at most 65,536 points), `size`,
  `letterSpacing`, `lineSpacing`, `align`. `points` = curves gives the outlines as closed curves, several in one set,
  with the attributes below except `Outline` and `Along`: connect Particle ID to `curve` of Sample Curve or Follow Curve. Read Point Attribute gives
  `Letter`, `Line`, `Outline`, `Along` (Float), `LetterPlace` (Float2), `LetterCenter` (Float3): Letter × 0.2 s as a
  delay = letter by letter; Position − LetterCenter = out of the letter. Do not claim that a font may be used: say
  that the user checks its licence.

## Particles and events as points

- Particles as points: **Particle Points** (`PointSetParticles`, `system` = a CPU or GPU particle system's name) and
  **Topology Points** (`PointSetTopology`, `topology` = a ◆ name, CPU or GPU particles) in the Attribute graph.
  Readers see the previous frame. A GPU source is written on the GPU: GPU readers read it directly, CPU readers (CPU
  particles, Point Set Count, tags, topologies from it) get a readback 2-3 frames late; at most 65536 points; no Point
  Set Weight or Point Attributes on a GPU source; source and readers in the same scope.
- Events as points (#152): **Event Points** (`PointSetEvents`, `system` = a CPU particle system's name, `events`
  death|emitted|all) holds the particles that died (Life ran out or set to 0) or passed an **Emit Event** node
  (`CpuParticleEmitEvent`, Signal in Spawn/Update) in the previous frame, as Particle Points vertices; at most 4096 a
  system a frame (the rest dropped and counted).
- K particles per event (#347): `BurstPerEvent` (`pointSet`, `perEvent` whole 1-1024) added into the Requested total of the
  reader's Emission, and `EventOfParticle` (same `pointSet`) in its Spawn: `location` into Read Point Attributes, `event`,
  `place` and `part` (0 to 1) of its burst. One Burst per Event in a Particle; a rate or another burst beside it gets the
  last event's location, so give it its own Particle. Not for a CPU particle that reads GPU events.
- The same by hand: in the reader's Emission graph, Point Set Count `domain` = `events` (cumulative) × K added
  into the Requested total; in Spawn, Point Set Sample `domain` vertex with Index = Floor(**Spawn Index**
  (`CpuParticleSpawnIndex`) ÷ K). Samples: `CpuPointSetFireworks` (a round burst whose sparks have Goals on a Point
  Set outline, so it turns into a star), `CpuCollideRain`.
- GPU sources of events (#175): `system` may name a GPU program; deaths record by themselves, Emit Event is the GPU op
  `emitEvent(condition)` (> 0.5 records the particle as at the step's start); GPU readers see the previous frame, CPU
  readers get a 2-3 frame late readback that can skip a frame; for a CPU reader Point Set Count `events` is rejected
  on a GPU source (use `points`); in a GPU reader's Emission, `events` × K (whole, 1-1024) into the Requested total
  spawns K children per event on the GPU with no readback (#212, sample `GpuFireworks`; GPU Spawn input `spawnIndex`;
  not with Constraints; children first, capped at the capacity); at most the capacity (≤ 65536) points, Emit Events
  before deaths. Spawn from GPU hits: `let fired = emitEvent(collideShape("plane:hit", ...)); @Lifetime = @Lifetime *
  (1 - hit);` (sample `GpuCollideDebris` fires events for its hard hits and keeps the particles).

## Values and colours per point

- **Point Attributes** (`PointSetAttributes`) owns a value graph run once per point when the set is built; enter it
  with `libera_graph_enter`. Inside, **Point Set Point** (`PointSetPoint`: position, normal, color, u, v, index,
  count, fraction) and **Point Noise** (`PointSetNoise`: `frequency`, `octaves` 1..8, `seed`; value 0..1) feed the
  Render Output's `color`. It replaces each point's Color; a Point Set Weight reads the new colours. The viewer shows
  them. Sample: `CpuPointAttributes`.
- **Another direction** (#491): wire a Float3 into the Render Output's `normal` and every reader of the points gets it at length 1, so particles
  that fly along the Normal go another way from the same shape. Not connected, zero or not finite: the point's own Normal. The drawn model,
  Tangent and Binormal do not change; a skin turns it, morphs leave it; refused on a spline. Sample: `CpuPointNormals`.
- **User attribute columns** (#107): set the Render Output's `pointAttributes` text (`"Glow:Float, Drift:Float3"`,
  types Float..Float4, max 16, not a built-in name); each adds a pin `attr_<Name>` to wire per point. Read on CPU
  particles with **Read Point Attribute** (`PointSetReadAttribute`: input `location`, params `attribute` = the name,
  `type` = Float..Float4, output `value`); on GPU with `pointSetRead("Glow:Float", location)`. Names are shared across
  the scope's sets (same type everywhere); a set that does not declare one reads 0.

## Shape to shape

- Texture colour per point (#102): inside a Point Attributes graph, **Point Texture** (`PointSetTexture`; a Procedural
  Texture wired into its `proceduralTexture` pin, or an engine texture identity in `texture`, not both; `uvSet`
  uv0|uv1, `address` wrap|clamp) outputs the linear colour at the point's UV, read once when the set is built; wire it
  into Color. An engine texture reads (0,0,0,0) until the engine sends it. It is a simulation input, never a renderer
  texture (renderers take textures only through materials).
- Logo-to-logo colour morph: `CpuLogoMorph` (Point Texture → Point Set Weight on Color alpha; Spawn reads Color from
  logo A and Target / Target Color from logo B; Arrive's Color).
- Endless shape after shape: `CpuDroneShowBreak` (Life 1e9; in Update one Lerp per shape moves the goal, Spring →
  Target flies there; the last shape is the first).
- One after the other: the module **One by One** (Time and Number in, Delay and Duration as settings, Amount 0-1 out,
  then Ease and Lerp), sample `CpuOneByOne`; letters that stand up in turn, drift away as dust and come back, from one
  number: `CpuTextReveal`.
- Avoid, break, fall: the sample `CpuDroneShowBreak` (World Field push added to the Spring; attribute `Broken for` =
  seconds since the hit; broken = gravity + Collide Plane, no Spring).
