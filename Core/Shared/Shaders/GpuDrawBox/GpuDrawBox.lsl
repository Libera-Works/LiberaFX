// The box of the sprites or models that a draw drew, in the space of its Bounds (#413). Runs only while an editor's preview asks
// for it. Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

LIBERA_KERNELS

void MeasureMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(InstanceCount)) return;
    float4 rows[3];
    rows[0] = LIBERA_LOAD(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform0);
    rows[1] = LIBERA_LOAD(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform1);
    rows[2] = LIBERA_LOAD(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform2);
    float4 meshCentre = LIBERA_CONST(MeshCentre);
    float4 meshExtent = LIBERA_CONST(MeshExtent);
    float2 spans[3];
    // A particle that is not alive has no matrix, and one of size 0 is flat on an axis of its mesh: neither draws anything.
    float3 sides = abs(rows[0].xyz) + abs(rows[1].xyz) + abs(rows[2].xyz);
    if (sides.x + sides.y + sides.z == 0.0 || (meshExtent.x > 0.0 && sides.x == 0.0) || (meshExtent.y > 0.0 && sides.y == 0.0) ||
        (meshExtent.z > 0.0 && sides.z == 0.0)) return;
    bool finite = true;
    LIBERA_UNROLL for (uint r = 0u; r < 3u; ++r)
    {
        // The instance's matrix, taken into the box's space.
        float4 to = LIBERA_CONST(ToBox)[r];
        float4 row = to.x * rows[0] + to.y * rows[1] + to.z * rows[2] + float4(0.0, 0.0, 0.0, to.w);
        spans[r] = LiberaInstanceSpan(row, meshCentre.xyz, meshExtent.xyz);
        finite = finite && LiberaSpanFinite(spans[r].x) && LiberaSpanFinite(spans[r].y);
    }
    if (!finite) return;
    LIBERA_UNROLL for (uint axis = 0u; axis < 3u; ++axis) LiberaDrawnAdd(axis, spans[axis]);
}
