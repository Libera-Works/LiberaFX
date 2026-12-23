// The size of a drawn instance, once for every kernel that measures drawn instances (gpu-instance-reach, gpu-draw-box); Core's
// cpuSpriteGpuReach (Core/Source/Renderer/Sprite/LbCpuSpriteGpu.cpp) has the same formula. Portable Libera shader source.

// By the bits, so that a compiler that assumes finite numbers cannot drop the test.
bool LiberaSpanFinite(float value)
{
    return (asuint(value) & 0x7F800000u) != 0x7F800000u;
}

// The lowest and the highest place, on one axis, of the mesh box meshCentre +- meshExtent that an instance places. row: that
// axis' row of the instance's matrix (translation in w).
float2 LiberaInstanceSpan(float4 row, float3 meshCentre, float3 meshExtent)
{
    float centre = row.w + dot(row.xyz, meshCentre);
    float extent = dot(abs(row.xyz), meshExtent);
    return float2(centre - extent, centre + extent);
}
