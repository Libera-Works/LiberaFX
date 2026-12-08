// GPU Model Renderer instances. The Render Graph gives, in effect world space, a position, three
// model axes and a per-axis scale (M = [x*sx, y*sy, z*sz, position]). The host instance transform
// is EffectToHost * M * BasisInverse: the effect transform conjugated into host coordinates, as the
// CPU Model Renderer converts its instances. Portable Libera shader source: see docs/design/shader-sdk.md.
struct LiberaModelParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBERA_DECLARATIONS

float3 LiberaGpuModelOutput3(uint row, uint slot)
{
    return float3(LIBERA_LOAD(Outputs, row + slot), LIBERA_LOAD(Outputs, row + slot + 1u), LIBERA_LOAD(Outputs, row + slot + 2u));
}

bool LiberaGpuModelFinite(float4 v)
{
    return (asuint(v.x) & 0x7f800000u) != 0x7f800000u && (asuint(v.y) & 0x7f800000u) != 0x7f800000u &&
        (asuint(v.z) & 0x7f800000u) != 0x7f800000u && (asuint(v.w) & 0x7f800000u) != 0x7f800000u;
}

LIBERA_KERNELS

void InstancesMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    float4 zero = float4(0.0, 0.0, 0.0, 0.0);
    LiberaModelParticle p = LIBERA_LOAD(Particles, i);
    if (p.seedAlive.y == 0u)
    {
        LIBERA_STORE(Instances, i * 4u, zero); LIBERA_STORE(Instances, i * 4u + 1u, zero);
        LIBERA_STORE(Instances, i * 4u + 2u, zero); LIBERA_STORE(Instances, i * 4u + 3u, zero);
        return;
    }
    uint row = i * LIBERA_CONST(OutputStride);
    uint4 slots = LIBERA_CONST(Slots);
    uint4 more = LIBERA_CONST(MoreSlots);
    float3 position = LiberaGpuModelOutput3(row, slots.x);
    float3 scale = LiberaGpuModelOutput3(row, more.x);
    // Effect-space model columns.
    float3 c0 = LiberaGpuModelOutput3(row, slots.y) * scale.x;
    float3 c1 = LiberaGpuModelOutput3(row, slots.z) * scale.y;
    float3 c2 = LiberaGpuModelOutput3(row, slots.w) * scale.z;
    float4 color = float4(LIBERA_LOAD(Outputs, row + more.y), LIBERA_LOAD(Outputs, row + more.y + 1u),
        LIBERA_LOAD(Outputs, row + more.y + 2u), LIBERA_LOAD(Outputs, row + more.y + 3u));
    float4 rows[3];
    LIBERA_UNROLL for (uint r = 0u; r < 3u; ++r)
    {
        // Row r of EffectToHost * M (a 3x4 affine).
        float4 e = LIBERA_CONST(Rows)[r];
        float3 linearRow = float3(e.x * c0.x + e.y * c0.y + e.z * c0.z, e.x * c1.x + e.y * c1.y + e.z * c1.z,
            e.x * c2.x + e.y * c2.y + e.z * c2.z);
        float translation = dot(e.xyz, position) + e.w;
        // Times BasisInverse (linear): column k of the result is linearRow . BasisInverse column k.
        float4 b0 = LIBERA_CONST(Rows)[3];
        float4 b1 = LIBERA_CONST(Rows)[4];
        float4 b2 = LIBERA_CONST(Rows)[5];
        rows[r] = float4(dot(linearRow, float3(b0.x, b1.x, b2.x)), dot(linearRow, float3(b0.y, b1.y, b2.y)),
            dot(linearRow, float3(b0.z, b1.z, b2.z)), translation);
    }
    bool valid = LiberaGpuModelFinite(rows[0]) && LiberaGpuModelFinite(rows[1]) && LiberaGpuModelFinite(rows[2]) &&
        LiberaGpuModelFinite(color);
    LIBERA_STORE(Instances, i * 4u, valid ? rows[0] : zero);
    LIBERA_STORE(Instances, i * 4u + 1u, valid ? rows[1] : zero);
    LIBERA_STORE(Instances, i * 4u + 2u, valid ? rows[2] : zero);
    LIBERA_STORE(Instances, i * 4u + 3u, valid ? color : zero);
}
