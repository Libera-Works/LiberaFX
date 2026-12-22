# Units: one conversion per value (#162)

Status: done 2026-12-14. User docs: `docs/site/engine-differences.md#units` and `large-worlds.md` (EN/JA).

## Rule

Effects are authored and simulated in **metres** (1 unit = 1 m, X right, Y up, Z forward). Every value with a length
or a speed is converted **exactly once** between effect space and the engine, at the border, by the effect's
`CoordinateBasis {axes, unitsPerMetre}` (`Core/include/liberafx/engine/Math/LbCoordinateBasis.h`):

| Engine | Basis | Units per metre |
| --- | --- | --- |
| Unity | `{1, 2, 3}` | 1 |
| Unreal | `{2, 3, 1}` | 100 |
| Godot | `{1, 2, -3}` | 1 |

* `Position` and `Vector` values get the units; `Direction` and `Normal` do not.
* `Transform` converts by conjugation `B·M·B⁻¹`: the translation gets the units, a unitless linear part (scale,
  rotation) is unchanged. Use it for host matrices that move things (Owner Matrix, camera, engine mesh placement).
* `CanonicalDrawTransform` converts by `B·M`: its linear lengths get the units. Use it for a box whose columns are
  sizes in metres (CPU decals).
* **Actor scale is not a unit conversion.** An owner scale of 2 doubles positions, model sizes, Direct Draw sprites and
  metaballs, and the spacing of particles placed by the Draw Matrix; it never stands in for cm↔m (setting scale 100 on an Unreal actor makes the
  effect 100× bigger).
* The Render Graph is evaluated in **effect world** (metres) in every engine. In a particle system the
  Draw Matrix moves and turns the outputs; a sprite's Size and a metaball's Radius get only the renderer's Draw scale. So
  camera-distance fades, velocity-stretch and sizes read the same metres whatever the owner's scale.
* **A Direct Draw's size is its Draw Matrix's scale, at every value.** The matrix is the placement of its one item, so a
  sprite and a metaball follow it as a model does: Size × (length of the X column, length of the Y column), whichever
  way the sprite faces (Z has no effect); Radius × the longest of the three columns (a metaball has one radius). A
  length has no sign: a negative scale sizes and does not mirror. A scale of 0 is nothing drawn, reached without a jump.
  `DirectDrawSchema.ScaleByDrawMatrix` adds this to the renderer's Render Graph as ordinary nodes when a Direct Draw is
  lowered, after the authored Size or Radius, so the CPU and GPU paths of every engine share it.
* Inside Core and the GPU programs nothing is converted: gravity, drag, Fields, fluids, topology, XPBD, SDF distances,
  LOD/fade distances and the effect-space camera are metres.

## Inventory

"Core" = converted in the runtime library before the engine sees it; an engine column says where the engine converts
(or that it hands Core host values and Core converts). "—" = not converted, correctly (metres in, metres out).

| Value | Core | Unreal | Unity | Godot | Shaders |
| --- | --- | --- | --- | --- | --- |
| Owner Matrix (position, rotation, actor scale) | `setOwnerMatrix` (Transform, relative to the instance origin O, #144) | host matrix in | host matrix in | host matrix in | — |
| Camera view / projection | `renderViewFromHost` / `renderProjectionFromHost` | host camera in | host camera in | host camera in | — |
| Particle positions, velocity | CPU Render Graph outputs (`convertRenderOutputsToHost`, Position / Vector slots) | Draw Matrix only | Draw Matrix only | Draw Matrix only | GPU: `EffectToHost` matrix once per draw |
| Gravity, drag, accelerations, Field forces | — (metres inside) | — | — | — | — |
| Field shapes, radii, strengths (World / External Fields) | external shapes, queries, physics events (`LbEffectWorld.cpp`) | — | — | — | — |
| Fluid 2D / 3D cell size, SDF distances | — | — | — | — | — |
| Topology / Constraint distances, search radii, XPBD lengths | — | — | — | — | — |
| Sprite size, ribbon width, metaball radius | Length slots × units | — | — | — | GPU ribbon width × units |
| Model scale (Render Graph) | unitless | — | — | — | — |
| Engine meshes (CPU / GPU model) | — | `EffectToHost·M·HostToEffect` | same | same | same |
| Procedural meshes | — | built in host units/axes, basis in cache key | same (fixed 2026-12-14) | same (fixed 2026-12-14) | — |
| Decal size (metres) | — | `CanonicalDrawTransform` (fixed 2026-12-14) | box × units | box × units | — |
| Bounds (Fixed box, Auto padding) | padding × units in the placement | owner's effect space | owner's effect space | owner's effect space | — |
| Sort offset (1 mm per Draw Stack position) | `sortOffset = rank · 1 mm · units` | — | — | ribbons too (fixed 2026-12-14) | — |
| Teleport / camera-cut distances, LOD and fade distances | metres, host deltas converted | — | — | — | — |
| Game I/O spatial inputs, World Position | Set Game Spatial Property (Position / Vector / Direction) | — | — | — | — |
| Point Sets from engine meshes, skeletal poses | Core point-set intake | host data in | host data in | host data in | — |
| Scene depth / soft particles | metres | `ScreenPosition` depth → metres | depth → metres | see "Left" | shader |

## Fixed in #162

Earlier on main (a1648335 … eee0c156): procedural basis (Unreal, Godot), skeletal pose and spatial Game I/O, sprite
size = Draw scale only, GPU ribbon width × units, padding and sort offset × units, the shared-world basis warning.

2026-12-14 (each converted twice or never before):

* **Unreal CPU decals were 100× too small**: the decal box (sizes in metres) went through `Transform` (conjugation);
  now `CanonicalDrawTransform`.
* **Unreal CPU model / metaball / decal Size** was multiplied by the owner's scale ÷ units; now the renderer's Draw
  scale, as for sprites.
* **Unity CPU model** left out the basis inverse (`effectToWorld · local · pivot`): a mesh came out × units too large
  and turned at a non-default basis; now `effectToWorld · local · (hostLinear⁻¹ · pivot)`.
* **Unity procedural meshes** were never converted (GPU models shrank them by 1/units); vertices, normals, tangents,
  bounds and pivot now go through the basis, with winding flipped for a mirroring basis and the basis in the cache key.
* **Godot CPU model** read the engine mesh basis as `Direction` (× units too large); now `Vector`.
* **Godot procedural meshes** were always built at units 1; now with the effect's basis (and in the cache key).
* **Godot CPU ribbon sort offset** ignored the units.
* **Godot debug player** played with the Unity basis.
* **Godot CPU sprites / models / decals / metaballs** evaluated the Render Graph in draw space, so camera distance,
  velocity, decal size and metaball radius followed the owner's scale (unlike Unreal and Unity); now in effect world
  with the Draw Matrix applied once to the outputs.

2026-12-14, second pass (the rest of the first pass's "Left"):

* **Soft particles (all three engines)** read scene depth and camera distance in host units: Unreal multiplied by a
  fixed 0.01, Godot and Unity by 1. Each material now gets the effect's metres per unit (Unreal scalar parameter
  `MetresPerUnit`, Godot uniform `libera_metres_per_unit`, Unity `_LiberaMetresPerUnit`; Unity's procedural material
  cache key includes the units). The shipped `M_Procedural_*` materials are regenerated.
* **Unreal `ULiberaEffectComponent` GpuEffect slot** (`.lfxgpu`, documented in Engine integration) played without a
  basis. It now sets the component's basis: the emitter sits at the actor location converted to effect space, the
  unconnected draw transform is effect → host, and preview bounds go through it.
* **Godot GPU cull box** without fixed bounds was 1e5 host units; now 1e5 m in host units (`gpuDrawBounds`).
* **Unity shared world** started on the Unity basis until the first tick; the first effect queued (or played with
  the shared world in play mode) now sets it. `FieldComponents.cs` says host units/s².
* **Unity manual preview "3-frame trail"** was not a timing bug: with no camera rendering in a batch test the #135
  visibility skip stops uploading after 2 unseen frames and refreshes every 8, so the last upload was frame 57 of 60.
  `LiberaUnitsVerification` renders a camera after each step and checks centres to 1 mm.
* **Debug draw matrices** (Unreal `LiberaDebugDrawScope`, Unity `LiberaFxDebugDrawInstance`) were used as host world.
  Rule: debug draw shows where things are in the engine world, so the Matrix (effect space, relative to O) is
  converted like an engine mesh placement (conjugation, O added) and a text's size is metres. Godot has no debug draw
  scope.
* **Unreal Game I/O outputs** are effect space (metres, Y up, relative to O). `ConvertEffectToWorld` and
  `EffectLocationToWorld` on `ULiberaSpawnableComponent` and `ULiberaEffectComponent` give them in the Unreal world
  (Unity: `LiberaFxSpawnableComponent.ConvertEffectToWorld` / `EffectPositionToWorld`);
  Core `effectToWorld` (`LbCoordinateBasis.h`) converts once and adds O to positions and transforms.

## Tests

* Core `liberafx_units_basis_parity_tests` (`Core/tests/Math/UnitsBasisParityTests.cpp`): the same effect under the
  Unity, Unreal and Godot bases — Owner Matrix (CpuFountain-100), external Field (FieldActorSwarm), spatial Game I/O,
  placement, and a Render Graph frame (`hostFrame`: camera round trip, effect outputs equal across bases, host
  position / directions / size = the effect values × the basis).
* Engine fixture `CommentImageSmokeTests --units-fixtures DIR` (`Tests/WorldFieldTests.Units.cs`): units.lfxp — two
  Probe particles 1 and 2 m from an owner with scale 2 that moves +x at 1 m/s, reading a 1 m box Field (Distance,
  Nearest, Inside, Force), drawn as sprites sized `Size × camera distance × 0.05`. The writer plays it under the Unity
  and Unreal bases and requires equal readings; units.txt holds them.
  * Godot `units_smoke` (forward_plus): readings, draw box centre (x = 6 m), spacing and sprite size. The size check
    fails on the pre-#162 Godot CPU particles (half size: distance measured in the owner's scaled space).
  * Unity `LiberaUnitsVerification`: readings and each uploaded sprite's centre (5 and 7 m) and height, at 1 and 100
    units per metre.
  * Unreal `Libera.Runtime.Units` (`-LiberaUnitsFixtures`): readings, CPU sprite primitive box (cm → m).
  * Unreal `Libera.Runtime.DecalUnits` (not `Units.Decal`: Unreal would then treat `Libera.Runtime.Units` as a group and skip it): units-decal.lfxp (Reference Magic Circle) — the engine decal's half size is
    the Render Graph size in metres × 50 cm (`decal x y z` in units.txt); then `ConvertEffectToWorld` /
    `EffectLocationToWorld` for a position, vector and transform.
* Core `spatialGameIo` also checks `effectToWorld` (O added to positions and transforms only).
* Unreal `Libera.Editor.DebugDraw.WorldAndCleanup` and Unity `LiberaFxDebugDrawVerification`: a debug text at effect
  (17, 23, 31) m is at the converted host position, its size × units.
* Unreal `Libera.Runtime.Spawnable.RootGpuFixture`: the standalone GpuEffect's preview bounds go through the basis.

## The engine definition is the basis (#204) {#engine-definition}

Each engine's basis is written once, in its engine definition (`Editor/Assets/Engines/<engine>.json`, or
`<data root>/LiberaFx/Engines/<engine>.json` for an engine of your own):

```json
"coordinates": { "axes": [2, 3, 1], "unitsPerMetre": 100 }
```

`axes` names the engine axis that effect X, Y and Z become (1, 2 or 3 = the engine's X, Y, Z; a minus sign flips
it; each axis once); `unitsPerMetre` is how many engine units one metre is (1e-9 to 1e9, as Core accepts). The field
is required: the editor refuses a definition without it or with a broken basis. The editor works out the handedness
from the axes (the sign of the axis map; effect space is left-handed, so an odd count of flips and swaps makes a
right-handed engine, as Godot) and shows it with the up axis (`libera_target_engines`).

What reads it:

* **Editor.** The Engine Mesh preview and bake (`EngineMeshPreviews.ChooseBasis`): an `asset_mesh` reply may leave
  out `axes` / `unitsPerMetre`, and then the definition converts it, so an engine of its own needs nothing more than
  its JSON. When a reply names a basis that differs from the definition, the editor converts that mesh with the basis
  the reply names (the data is in it) and writes a warning to the editor log (an adapter that disagrees with its
  definition, or a game that changed the basis).
* **Engines.** The adapters keep their default in code (`CoordinateBasis::unity()/unreal()/godot()` in Core, Unity's
  `CoordinateBasis.Unity/Unreal/Godot`, Unreal's `EffectAxes` / `HostUnitsPerMetre`, Godot's player and its resource
  adapter). A game ships without the editor's files, so the runtime does not read the JSON; `--engine-resources`
  (`Tests/EngineCoordinateTests.cs`) reads those sources and fails when one differs from its definition.

Why not in the package: the basis belongs to the host and the game, not to the effect. One package plays in a game
that turned its basis (a Z-up game on Godot), and the package stays the same; carrying the basis in the package
would make a second source that the game's own setting then has to override.

**A game with its own space** changes the basis where the effect is played, in all three engines: Unity
`LiberaFxSpawnableComponent.CoordinateBasis` (Inspector or script, from the next Play), Unreal `EffectAxes` and
`HostUnitsPerMetre` on Libera Effect / Libera Spawnable (Details or Blueprint), Godot
`LiberaEffectPlayer.set_coordinate_basis()` before playing. A custom host calls `setCoordinateBasis` /
`libera_spawnable_host_set_coordinate_basis` with the values of its definition.

Tests (`--engine-resources`): the three definitions; the adapter defaults against them; validation (repeated, zero or
out-of-range axes, units 0, negative or past 1e9); the editor's handedness against the sign of Core's draw transform
for all 48 bases; the mesh basis choice (definition, same, different = warning, partial, none); an engine of its own
(Z up, left-handed, cm: `[1, 3, -2]`, 100) through Core: a cone tip at effect up lands at engine (0, 0, 100),
forward is -Y, normals are not scaled, points and model matrices round-trip, and the editor's Engine Mesh preview
brings its cone back to effect space.

## Engine-mesh Point Sets (#161)

Engine meshes, morphs, poses, splines and external points enter through Core's point-set intake
(`LbCpuParticleHostPointSets.cpp`) in host space and are converted once with the host's basis. Placement: the
points stay in the mesh's own space (relative to its pivot) turned into effect space; the level actor that shows
the mesh adds nothing (attach the effect to it, or wire Owner Matrix). Fixed 2026-12-14: a mirroring basis (Godot)
turned the binormal (normal × tangent × tangent.w) round; the tangent sign now flips with the basis.

Tests: Core `liberafx_point_set_basis_tests` (a 2 m tree, normals, tangents, binormal, morphs, pose, height weight,
a centred pivot and an Engine Spline's frame under all three bases); editor `--point-set-viewer`
(`EngineMeshPreviews` vs Core); engines — `engine-mesh-tip.lfxp` (`Tests/PointSetEngineMeshTip.cs`): 256 CPU
particles picked from mesh points at effect height ≥ 0.45 m, at rest. Unreal `Libera.Runtime.PointSetEngineMesh`
uses the real `/Engine/BasicShapes/Cone` (Z up, cm: 852 vertices, top 50 cm), Godot `point_set_engine_mesh_smoke`
a CylinderMesh cone, Unity `LiberaPointSetEngineMeshVerification` a built cone; every particle sits on the tip at
effect (0, 0.5, 0).

## Left

* The Godot `LgpkBillboard` diagnostic shader sizes sprites by the draw matrix (fixture path only).
* Godot has no "effect → world" call that adds O; `convert_coordinates` plus `get_effect_origin()` does it.
