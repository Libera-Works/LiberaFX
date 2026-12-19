// Generated from Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
#ifndef LIBERA_GPU_LAYOUT_INCLUDED
#define LIBERA_GPU_LAYOUT_INCLUDED
struct LiberaParticle
{
    float4 positionAge; // Position xyz, Age w
    float4 velocityLifetime; // Velocity xyz, Lifetime w
    float4 color; // Color xyzw
    float4 sizeRotation; // Size xy, Rotation z, Custom0 w
    uint4 seedAlive; // Seed x, Alive y, Custom1 z (float bits), Custom2 w (float bits)
};
#endif
