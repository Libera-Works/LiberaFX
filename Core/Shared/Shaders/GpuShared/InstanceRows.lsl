// Shared by the GPU model and sprite instance kernels: the host instance transform of effect-space
// model columns c0..c2 at position, EffectToHost * M * BasisInverse, as three affine rows (column
// vectors, translation in w). The including module declares the constant Rows (0-2 effect world to
// host world, 3-5 host model space to effect model space). Portable Libera shader source.

float4 LiberaInstanceRow(uint r, float3 position, float3 c0, float3 c1, float3 c2)
{
    float4 e = LIBERA_CONST(Rows)[r];
    float3 linearRow = float3(e.x * c0.x + e.y * c0.y + e.z * c0.z, e.x * c1.x + e.y * c1.y + e.z * c1.z,
        e.x * c2.x + e.y * c2.y + e.z * c2.z);
    float translation = dot(e.xyz, position) + e.w;
    float4 b0 = LIBERA_CONST(Rows)[3];
    float4 b1 = LIBERA_CONST(Rows)[4];
    float4 b2 = LIBERA_CONST(Rows)[5];
    return float4(dot(linearRow, float3(b0.x, b1.x, b2.x)), dot(linearRow, float3(b0.y, b1.y, b2.y)),
        dot(linearRow, float3(b0.z, b1.z, b2.z)), translation);
}

bool LiberaInstanceFinite(float4 v)
{
    return (asuint(v.x) & 0x7f800000u) != 0x7f800000u && (asuint(v.y) & 0x7f800000u) != 0x7f800000u &&
        (asuint(v.z) & 0x7f800000u) != 0x7f800000u && (asuint(v.w) & 0x7f800000u) != 0x7f800000u;
}
