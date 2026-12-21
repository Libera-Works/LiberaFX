# Instance Matrix (#262)

Every Spawnable Group instance has its own transform, its **Instance Matrix**. Decided by the user on 2026-12-16:

- Every Spawnable Group has a built-in **Instance Matrix** pin (Matrix). The author does not add a Spawn Input
  (Matrix) for it; on the parent side the pin takes a Signal's value (position / Matrix) or any matrix directly.
- **Unconnected = identity**, like every other Matrix in LIBERA FX (#92). There are no automatic values anywhere:
  inside the group an unconnected Emitter / Draw Matrix stays identity, and the author wires the group's
  **Instance Matrix** node (readable anywhere inside the group, like Owner Matrix) where it is wanted.
- The **LOD distance**, the **draw-order sort point** and the **bounds centre** of each instance come from its
  Instance Matrix, also when it is identity (the effect origin). There is no fallback to the owner: what you see and
  where the instance "is" always agree.
- The simulation is unchanged (the matrix is an ordinary captured Spawn Input), so results stay bit-identical.
  Prerelease: the package format version stays 1, no old-format reader. The budget (#233) stays per effect.

## Authoring and compilation

- `Editor/Assets/Nodes/SpawnableGroup.json`: input port `instanceMatrix` (Matrix) and the parameter
  `instanceMatrixBinding` (Capture at spawn = 0, the default / Live = 1), like a Spawn Input's binding mode.
- `Editor/Assets/Nodes/InstanceMatrix.json`: the read node, usable inside a Spawnable Group only, any number of times.
- `InstanceMatrixLowering` (runs inside `OwnerMatrixLowering.Lower`, before `SpawnInputMatrixLowering`): every
  Spawnable Group whose pin is connected or that holds an Instance Matrix node gets one hidden Spawn Input (Matrix) with
  a derived id; the edge into the group's `instanceMatrix` port moves to that input's port, and every Instance Matrix
  node inside is replaced by it. A group with neither gets no input (no lanes spent; the runtime answers identity). `SpawnInputMatrixLowering`
  then splits it into four Vector4 rows (identity when unconnected), so the runtime sees four ordinary captured (or
  live) inputs.
- An Effect node's copy (#180) already has a Matrix input that is the copied effect's Owner Matrix; that input is also
  the copy's Instance Matrix (no second pin).

## Package and Core

- Header flag `kLbPackageHeaderInstanceMatrix` (256): one `u16` per template, the index in the template's `inputs` of
  the instance matrix's row 0 (rows 0..3 are consecutive inputs of width 4), or `kLbNoInstanceMatrix` (0xFFFF). It
  follows the cost weight block, before the asset identity.
- `SpawnableHost::instanceMatrix(container, instance, double[16])`: the instance's current matrix in effect space
  (row-major), read from the captured / live values of those four inputs, with the instance origin O added back to
  the translation. A template without the input answers identity (the effect's world origin); an unknown instance
  answers `NotFound`.
- `SpawnableHost::instancePosition(container, instance, double[3])`: that translation in host coordinates (the
  coordinate basis applied), the anchor every engine uses.
- C ABI: `libera_spawnable_host_instance_matrix(host, container, instanceId, out[16])` and
  `libera_spawnable_host_instance_position(host, container, instanceId, out[3])`.

## Engines

The anchor of a Spawnable instance scope is `effectToWorld × (translation of its Instance Matrix)`; the effect root
keeps the owner's position. Each engine computes the anchor in one place and uses it for:

- the LOD distance per (instance, view) — `ViewBandTracker` keys already exist per instance where the engine keeps
  instance scopes; Unreal moves its LOD scope from the template definition to the instance;
- the sort point (`sort-order.md`: draws sit at the anchor with their geometry shifted);
- the bounds centre (`Anchored(anchor, box)`); a Fixed box sits at the anchor with the owner's rotation and scale.

Per engine: Godot reads the anchor per child scope (`scopeAnchor`) for CPU draws, ribbons and GPU emitters; Unreal
gives every instance its own LOD scope and an `FLiberaInstanceAnchor` shared by its placements, refreshed each
frame; Unity moves the instance scope's object (parent of its renderers and GPU runtimes) to the anchor, so LOD keys,
build skips, sort and bounds follow it.

## Tests

- .NET: lowering (pin, identity when unconnected, Instance Matrix nodes, Effect node copies), package round trip.
- Native (through the C ABI in `--instance-matrix`): a wired instance answers its matrix and host position; an
  unconnected one answers identity.
- Engines: `instance-lod.lfxp` (DrawOrderTests.InstanceMatrix.cs): the owner stands far away; "Here" (pin
  unconnected) and "There" (pin = effect (3, 0, 30)) draw only nearer than 20 m. A camera 5 m from the origin sees Here
  and not There; one 5 m from There sees There. Godot `instance_lod_smoke`, Unreal `Libera.Runtime.InstanceMatrix`
  (also: one proxy's bounds centred at each anchor, none at the owner), Unity `LiberaInstanceMatrixVerification`.

## Samples

Bundled samples wire the pin explicitly: `SampleOwnerWiring` wires the scope's Owner Matrix into every Spawnable Group
pin still unconnected (FieldParentExplosion's Debris group, Fireworks' Launch, the game effect templates); ElementHits
anchors each hit at the signal's world position, and both Fireworks samples anchor the Burst at the centre the Launch
hands over. AfterimageGate draws at the effect origin, so identity is already right.
