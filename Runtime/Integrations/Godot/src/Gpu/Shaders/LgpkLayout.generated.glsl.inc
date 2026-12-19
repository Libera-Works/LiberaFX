// Generated from Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
R"LGPK(
struct LiberaParticle
{
    vec4 positionAge; // Position xyz, Age w
    vec4 velocityLifetime; // Velocity xyz, Lifetime w
    vec4 color; // Color xyzw
    vec4 sizeRotation; // Size xy, Rotation z, Custom0 w
    uvec4 seedAlive; // Seed x, Alive y, Custom1 z (float bits), Custom2 w (float bits)
};
)LGPK"
