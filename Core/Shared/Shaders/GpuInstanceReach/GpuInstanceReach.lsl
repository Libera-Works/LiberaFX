// Core's cpuSpriteGpuReach on the GPU (Core/Source/Renderer/Sprite/LbCpuSpriteGpu.cpp): the largest distance along any axis
// by which a drawn instance's mesh box passes the box of the particles' positions. Keep the two in step.
// Portable Libera shader source: see docs/design/shader-sdk.md.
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
    float4 low = LIBERA_CONST(BoxMin);
    float4 high = LIBERA_CONST(BoxMax);
    float4 meshCentre = LIBERA_CONST(MeshCentre);
    float4 meshExtent = LIBERA_CONST(MeshExtent);
    float3 boxMin = low.xyz;
    float3 boxMax = high.xyz;
    bool drawn = false;
    bool finite = true;
    float reach = 0.0;
    LIBERA_UNROLL for (uint r = 0u; r < 3u; ++r)
    {
        float4 row = rows[r];
        drawn = drawn || row.x != 0.0 || row.y != 0.0 || row.z != 0.0 || row.w != 0.0;
        float2 span = LiberaInstanceSpan(row, meshCentre.xyz, meshExtent.xyz);
        finite = finite && LiberaSpanFinite(span.x) && LiberaSpanFinite(span.y);
        float lowest = r == 0u ? boxMin.x : (r == 1u ? boxMin.y : boxMin.z);
        float highest = r == 0u ? boxMax.x : (r == 1u ? boxMax.y : boxMax.z);
        reach = max(reach, max(lowest - span.x, span.y - highest));
    }
    // Hidden instances (all-zero rows) reach nothing. A reach is never negative, so its bits sort as it does.
    if (!drawn || !finite) return;
    LIBERA_ATOMIC_MAX(Reach, 0u, (asuint(reach) & 0x7FFFFFFFu) + 1u);
}

// Core's MaterialParameters::reach: how far a material can move a vertex when it uses at most the whole World Offset.
void MeasureWorldMain(uint3 id)
{
    if (id.x >= LIBERA_CONST(InstanceCount)) return;
    uint at = id.x * LIBERA_CONST(OutputStride) + LIBERA_CONST(OffsetSlot);
    float3 offset = float3(LIBERA_LOAD(Outputs, at), LIBERA_LOAD(Outputs, at + 1u), LIBERA_LOAD(Outputs, at + 2u));
    float reach = length(offset) * LIBERA_CONST(Units);
    if (!LiberaSpanFinite(reach)) return;
    LIBERA_ATOMIC_MAX(Reach, 1u, asuint(reach) & 0x7FFFFFFFu);
}
