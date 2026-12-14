# Units: one conversion per value (#162)

Status: done 2026-12-14. User docs: `docs/site/engine-differences.md#units` and `large-worlds.md` (EN/JA).

## Rule

Effects are authored and simulated in **metres** (1 unit = 1 m, X right, Y up, Z forward). Every value with a length
or a speed is converted **exactly once** between effect space and the engine, at the border, by the effect's
`CoordinateBasis {axes, unitsPerMetre}` (`Runtime/include/liberafx/LbCoordinateBasis.h`):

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
* **Actor scale is not a unit conversion.** An owner scale of 2 doubles positions, model sizes and the spacing of
  particles placed by the Draw Matrix; it never stands in for cm↔m (setting scale 100 on an Unreal actor makes the
  effect 100× bigger).
* The Render Graph is evaluated in **effect world** (metres) in every engine. The Draw Matrix moves and turns the
  outputs; Size gets only the renderer's Draw scale. So camera-distance fades, velocity-stretch and sizes read the
  same metres whatever the owner's scale.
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

## Tests

* Core `liberafx_units_basis_parity_tests` (`Runtime/tests/UnitsBasisParityTests.cpp`): the same effect under the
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

## Left

* Godot soft-particle Depth / Camera Fade read Godot units as metres (`LiberaProceduralMaterialShader.cpp`); correct
  at Godot's default 1 unit per metre only. Needs a `libera_metres_per_unit` uniform on the material sites.
* The Unreal procedural material hard-codes `* 0.01` for cm → m (`LiberaProceduralMaterial.cpp`); correct at 100 only.
* Debug draw matrices are used as host world without the basis (Unreal `LiberaDebugDrawScope.cpp`, Unity); design
  question (debug overlays are authored in world space today).
* Unreal Game I/O outputs and root values are returned in effect space; there is no Blueprint helper to convert them.
* The old Unreal `ULiberaEffectComponent` GPU path never sets the basis.
* Godot GPU cull extent is a fixed 1e5 host units (`LiberaFxGodotGpuDrawOrder.cpp`, `LiberaFxGodotGpuMetaball.cpp`).
* The Godot `LgpkBillboard` diagnostic shader sizes sprites by the draw matrix (fixture path only).
* Unity: a shared world starts on the Unity basis until the first tick; `FieldComponents.cs` says m/s² where the value
  is host units/s².
* Unity, manual preview time (`AdvancePreview`): the uploaded CPU sprites trail the owner by 0.05 m (3 frames at
  1 m/s) while the simulation and Field readings use the current owner; the same at 1 and 100 units per metre, so a
  presentation-timing question, not units. `LiberaUnitsVerification` checks spacing exactly and centres to 0.06 m.
* Engine-mesh Point Set coordinates are #161's.
