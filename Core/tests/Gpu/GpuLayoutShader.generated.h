// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
// GpuLayout.generated.lsl for the native tests that compile shader modules as C++. Include it in the
// namespace that has float2, float3, float4, uint4 and asuint of a float4.
// The packet slot of a program's first named attribute word.
#define LIBERA_PARTICLE_NAMED_SLOT 12u
struct LiberaParticle
{
    float4 positionAge; // Position xyz, Age w
    float4 velocityLifetime; // Velocity xyz, Lifetime w
    float4 color; // Color xyzw
    float4 sizeRotation; // Size xy, Rotation z, Custom0 w
    uint4 seedAlive; // Seed x, Alive y, Custom1 z (float bits), Custom2 w (float bits)
};
// Every reader and writer of the record uses these functions; only they know its rows.
inline float3 LiberaParticleGetPosition(LiberaParticle p) { return p.positionAge.xyz; }
inline void LiberaParticleSetPosition(LiberaParticle& p, float3 value) { p.positionAge.xyz = value; }
inline float3 LiberaParticleGetVelocity(LiberaParticle p) { return p.velocityLifetime.xyz; }
inline void LiberaParticleSetVelocity(LiberaParticle& p, float3 value) { p.velocityLifetime.xyz = value; }
inline float4 LiberaParticleGetColor(LiberaParticle p) { return p.color; }
inline void LiberaParticleSetColor(LiberaParticle& p, float4 value) { p.color = value; }
inline float2 LiberaParticleGetSize(LiberaParticle p) { return p.sizeRotation.xy; }
inline void LiberaParticleSetSize(LiberaParticle& p, float2 value) { p.sizeRotation.xy = value; }
inline float LiberaParticleGetRotation(LiberaParticle p) { return p.sizeRotation.z; }
inline void LiberaParticleSetRotation(LiberaParticle& p, float value) { p.sizeRotation.z = value; }
inline float LiberaParticleGetAge(LiberaParticle p) { return p.positionAge.w; }
inline void LiberaParticleSetAge(LiberaParticle& p, float value) { p.positionAge.w = value; }
inline float LiberaParticleGetLifetime(LiberaParticle p) { return p.velocityLifetime.w; }
inline void LiberaParticleSetLifetime(LiberaParticle& p, float value) { p.velocityLifetime.w = value; }
inline bool LiberaParticleGetAlive(LiberaParticle p) { return p.seedAlive.y != 0u; }
inline void LiberaParticleSetAlive(LiberaParticle& p, bool value) { p.seedAlive.y = value ? 1u : 0u; }
// The stored word: anything above 1 is a damaged buffer.
inline uint LiberaParticleAliveWord(LiberaParticle p) { return p.seedAlive.y; }
// #347: in an event copy the word holds the names of its events, one bit for each; 0 is no event.
uint LiberaEventGetNames(LiberaParticle p) { return p.seedAlive.y; }
void LiberaEventSetNames(LiberaParticle& p, uint names) { p.seedAlive.y = names; }
inline uint LiberaParticleGetSeed(LiberaParticle p) { return p.seedAlive.x; }
inline void LiberaParticleSetSeed(LiberaParticle& p, uint value) { p.seedAlive.x = value; }
inline float LiberaParticleGetCustom0(LiberaParticle p) { return p.sizeRotation.w; }
inline void LiberaParticleSetCustom0(LiberaParticle& p, float value) { p.sizeRotation.w = value; }
inline float LiberaParticleGetCustom1(LiberaParticle p) { return asfloat(p.seedAlive.z); }
inline void LiberaParticleSetCustom1(LiberaParticle& p, float value) { p.seedAlive.z = asuint(value); }
inline float LiberaParticleGetCustom2(LiberaParticle p) { return asfloat(p.seedAlive.w); }
inline void LiberaParticleSetCustom2(LiberaParticle& p, float value) { p.seedAlive.w = asuint(value); }
// All bytes zero: no particle.
inline LiberaParticle LiberaParticleEmpty()
{
    LiberaParticle p;
    p.positionAge = float4(0.0, 0.0, 0.0, 0.0);
    p.velocityLifetime = float4(0.0, 0.0, 0.0, 0.0);
    p.color = float4(0.0, 0.0, 0.0, 0.0);
    p.sizeRotation = float4(0.0, 0.0, 0.0, 0.0);
    p.seedAlive = uint4(0u, 0u, 0u, 0u);
    return p;
}
// A fixed attribute by its slot in an LGPK packet, as the bits of its lanes (unused lanes zero).
inline uint4 LiberaParticleAttribute(LiberaParticle p, uint slot)
{
    if (slot == 0u) return asuint(float4(p.positionAge.xyz, 0.0));
    if (slot == 1u) return asuint(float4(p.velocityLifetime.xyz, 0.0));
    if (slot == 2u) return asuint(p.color);
    if (slot == 3u) return asuint(float4(p.sizeRotation.xy, 0.0, 0.0));
    if (slot == 4u) return asuint(float4(p.sizeRotation.z, 0.0, 0.0, 0.0));
    if (slot == 5u) return asuint(float4(p.positionAge.w, 0.0, 0.0, 0.0));
    if (slot == 6u) return asuint(float4(p.velocityLifetime.w, 0.0, 0.0, 0.0));
    if (slot == 7u) return uint4(p.seedAlive.y != 0u ? 1u : 0u, 0u, 0u, 0u);
    if (slot == 9u) return asuint(float4(p.sizeRotation.w, 0.0, 0.0, 0.0));
    if (slot == 10u) return uint4(p.seedAlive.z, 0u, 0u, 0u);
    if (slot == 11u) return uint4(p.seedAlive.w, 0u, 0u, 0u);
    return uint4(p.seedAlive.x, 0u, 0u, 0u);
}
