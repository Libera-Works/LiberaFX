# Transform Between Points and Compose Vector2/3 (#205, #206)

**Transform Between Points** (`TwoPointTransform`) is an entrance to the Matrix pillar: two points become a plain
3x4 Matrix. Anything that takes a Matrix uses it unchanged: a Direct Draw's Draw Matrix (model, ribbon, sprite), a
particle Emitter Matrix, a Spawn Input (Matrix), Matrix Axes, Transform Point. **Compose Vector2 / Compose Vector3**
build a vector from Float lanes; they are the opposites of Break Vector2 / Break Vector3.

## Contract

Inputs: Start, End (FloatX3, metres), Up (FloatX3, default +Y), Width (Float, default 1). Settings: Length axis
(X, Y default, Z) and Pivot (Center default, Start). Outputs: Matrix (Matrix3x4), Length (Float), Direction (FloatX3).

- **Length** = |End − Start|. **Direction** = (End − Start) / Length, zero when Length is 0.
- **Translation**: the midpoint (Center, for meshes with a centre pivot) or Start (Start, for meshes whose pivot is at
  one end).
- **Length axis** points from Start to End and is scaled by Length: a mesh 1 m long along that axis reaches from Start
  to End.
- **Up rule**: the axis after the length axis (Y for X and Z, Z for Y) points as close to Up as it can (Up projected
  off the direction). The remaining axis completes a right-handed frame (X × Y = Z). Both are scaled by Width.
- **Up parallel to the direction** (cross length below 1e-4 for unit vectors): +Z is used as Up; if that is also
  parallel, +X.
- **Start = End** (Length below 1e-6 m): no rotation (the length axis keeps its own direction), Length 0, Direction 0.
  The matrix then collapses the length axis to 0, which draws nothing for a mesh 1 m along it.
- Width is not clamped; 0 collapses the cross section. The result is deterministic like every VM value (binary32).

## Implementation

Both nodes compile into existing nodes before anything else (`Services/Compilation/TwoPointTransformLowering.cs`,
called first in `GraphPolymorphism.LowerWithOutputs`, recursing into child graphs). Compose Vector2/3 become Compose
Vector4 + Vector4 to Vector2/3. Transform Between Points becomes Subtract/Length/Normalize/Cross/Lerp/Step/Multiply
Vector3 nodes and a Compose Matrix (3x4); the fallbacks are Step + Lerp selections, so there is no branch. No VM op,
shader or package field is new: the Effect Graph VM, CPU stages, CPU and GPU Render Graphs, Custom Topology and Point
Attributes and every engine run the result as they run those nodes. Lowered node ids are SHA-256 of
`LiberaFx.TwoPointTransform.v1:<authored id>:<role>` (`TwoPointTransformLowering.LoweredId`).

## Tests

- `.NET --two-point-transform [fixture dir]` (`Tests/TwoPointTransformTests.cs`): definitions and translations,
  authoring with undo/redo and save/load, the lowering leaves none of the three nodes and is idempotent, VM / CPU
  Render Graph / GPU Render Graph / CPU Update stage compile; an independent double-precision reference of the rule
  (right-handed frame, Up lean, fallbacks, Start = End) gives the expected rows for six cases. With a directory it
  writes `program.lfxp` and `checks.txt`.
- Native `liberafx_two_point_transform_tests` runs that fixture through the production VM
  (`liberafx_solar_system_matrix_tests`, tolerance 1e-5 for binary32) when `LIBERAFX_RUNTIME_FIXTURE_ROOT` holds
  `two-point/` (`regen-fixtures.sh`).
- `ReferenceBeam` places its Cylinders with the node, so the reference-effect checks in Unreal, Unity and Godot cover
  it in engines.
