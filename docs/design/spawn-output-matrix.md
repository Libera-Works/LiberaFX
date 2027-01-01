# Group Output (Matrix): a child's Instance Matrix from its sibling (#273)

#262 gave every Spawnable Group an Instance Matrix pin, but a sibling could hand over only Float…Vector4 values on its
Destroy → Spawn route, so a firework burst could not be anchored at the point the launch reached. This adds a
**Group Output (Matrix)** node.

## Authoring

- `Editor/Assets/Nodes/SpawnOutputMatrix.json`: Group Output (Matrix), usable in a Spawnable Group; input `a` (Matrix,
  unconnected = identity). The group gets a Matrix output pin like the other Group Outputs.
- Its pin may be wired, on the existing Destroy → Spawn route, into the sibling's **Instance Matrix** pin or a
  **Spawn Input (Matrix)** pin. The value is the source instance's matrix when it ends (captured, like every Destroy
  capture); the target's Live binding does not apply to it (same rule as the vector outputs).

## Compilation (no runtime or format change)

Spawn values carry at most four lanes, so the matrix travels as four rows, mirroring `SpawnInputMatrixLowering`:

- Inside the source group, each Group Output (Matrix) becomes a Matrix Break into four Group Output (Vector4) rows with
  derived ids (`RowId(output, k)`).
- `InstanceMatrixLowering` first moves the edge into the target's Instance Matrix pin onto its hidden Spawn Input
  (Matrix). `SpawnInputMatrixLowering` then sees an edge from a group's Matrix output and wires row k of the output to
  row k of the input directly (no Break / FloatX4 pass on the root side), so `CreateRoutes` captures four width-4
  values from the expiring instance, as it already does for a Vector4.
- Package, Core and the engines are unchanged: the target's instance matrix is four captured rows, which #262 already
  reads for LOD, sort and bounds.

## Samples

- Fireworks (the sample and the test graph LaunchAndBurst): the Launch outputs its end point as a Group Output (Matrix) into the
  Burst's Instance Matrix; the Burst reads its centre from the Instance Matrix node, so the drawing and the anchor
  are one value. The Particle sample's launch end point follows the owner (Owner Matrix × the 9.5 m rise) instead of
  a fixed world point.
- Other samples were checked for the same offset: ElementHits (anchored at the signal's position), FieldParentExplosion
  and the game effect templates (instances stay at the owner), AfterimageGate (drawn at the effect origin) are right.

## Tests

- .NET: lowering (rows, edges, ids), route captures of 16 lanes, package round trip, native: the burst's
  `instancePosition` equals the launch end point; UI: the pin appears and wires to the Instance Matrix pin.
- Engines: the `instance-lod` fixture gains a launched instance whose end point anchors a sibling (LOD, bounds centre)
  in Godot, Unreal and Unity.
