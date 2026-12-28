// GPU Model Renderer instances. The Render Graph gives, in effect world space, a position, three
// model axes and a per-axis scale (M = [x*sx, y*sy, z*sz, position]). The host instance transform
// is EffectToHost * M * BasisInverse: the effect transform conjugated into host coordinates, as the
// CPU Model Renderer converts its instances. Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

float3 LiberaGpuModelOutput3(uint row, uint slot)
{
    return float3(LIBERA_LOAD(Outputs, row + slot), LIBERA_LOAD(Outputs, row + slot + 1u), LIBERA_LOAD(Outputs, row + slot + 2u));
}

LIBERA_KERNELS

void InstancesMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    uint4 more = LIBERA_CONST(MoreSlots);
    // #168: instance i is the rank-th in draw order; with a Sort Mode the sorted table names its slot.
    uint slot = more.z != 0u ? LIBERA_LOAD(Order, i).y : i;
    LiberaParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + slot);
    if (!LiberaParticleGetAlive(p))
    {
        LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform0, zero);
        LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform1, zero);
        LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform2, zero);
        LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Color, zero);
        return;
    }
    uint row = slot * LIBERA_CONST(OutputStride);
    uint4 slots = LIBERA_CONST(Slots);
    float3 position = LiberaGpuModelOutput3(row, slots.x);
    float3 scale = LiberaGpuModelOutput3(row, more.x);
    // Effect-space model columns.
    float3 c0 = LiberaGpuModelOutput3(row, slots.y) * scale.x;
    float3 c1 = LiberaGpuModelOutput3(row, slots.z) * scale.y;
    float3 c2 = LiberaGpuModelOutput3(row, slots.w) * scale.z;
    float4 color = float4(LIBERA_LOAD(Outputs, row + more.y), LIBERA_LOAD(Outputs, row + more.y + 1u),
        LIBERA_LOAD(Outputs, row + more.y + 2u), LIBERA_LOAD(Outputs, row + more.y + 3u));
    float4 rows[3];
    LIBERA_UNROLL for (uint r = 0u; r < 3u; ++r) rows[r] = LiberaInstanceRow(r, position, c0, c1, c2);
    bool valid = LiberaInstanceFinite(rows[0]) && LiberaInstanceFinite(rows[1]) && LiberaInstanceFinite(rows[2]) &&
        LiberaInstanceFinite(color);
    LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform0, valid ? rows[0] : zero);
    LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform1, valid ? rows[1] : zero);
    LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Transform2, valid ? rows[2] : zero);
    LIBERA_STORE(Instances, i * LiberaInstance_ROWS + LiberaInstance_Color, valid ? color : zero);
}
