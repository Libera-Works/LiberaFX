// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
// GpuLayout.generated.lsl for the native tests that compile shader modules as C++. Include it in the
// namespace that has float2, float3, float4, uint4 and asuint of a float4.
// The packet slot of the first word of a particle: a named attribute has this one + its word.
#define LIBERA_PARTICLE_NAMED_SLOT 9u
struct LiberaParticle
{
    float4 positionAge; // Position xyz, Age w
    float4 velocityLifetime; // Velocity xyz, Lifetime w
    float4 color; // Color xyzw
    float4 sizeRotation; // Size xy, Rotation z
    uint4 seedAlive; // Seed x, Alive y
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
// #347: an event copy holds its names in the place of its Lifetime, one bit for each (0: no event), and the part of its life
// that has gone in the place of its Age. The names are a number and not bits, which a GPU may take for 0.
uint LiberaEventGetNames(LiberaParticle p) { return uint(LiberaParticleGetLifetime(p)); }
LiberaParticle LiberaEventCopy(LiberaParticle p, uint names)
{
    float life = LiberaParticleGetLifetime(p);
    LiberaParticleSetAge(p, life > 0.0 ? clamp(LiberaParticleGetAge(p) / life, 0.0, 1.0) : 0.0);
    LiberaParticleSetLifetime(p, float(names));
    LiberaParticleSetAlive(p, names != 0u);
    return p;
}
inline uint LiberaParticleGetSeed(LiberaParticle p) { return p.seedAlive.x; }
inline void LiberaParticleSetSeed(LiberaParticle& p, uint value) { p.seedAlive.x = value; }
// A named attribute has word = slot - LIBERA_PARTICLE_NAMED_SLOT, counted from the start of its particle: row word / 4, lane word % 4.
// No value crosses a row. type is that of the packet (4 to 6: two to four lanes; 3: 0 or 1).
inline uint4 LiberaParticleNamedGet(uint4 row, uint lane, uint type)
{
    uint width = type >= 4u ? type - 2u : 1u;
    uint4 v = row;
    if (lane == 1u) v = uint4(row.y, row.z, row.w, 0u);
    else if (lane == 2u) v = uint4(row.z, row.w, 0u, 0u);
    else if (lane == 3u) v = uint4(row.w, 0u, 0u, 0u);
    if (type == 3u) return uint4(v.x != 0u ? 1u : 0u, 0u, 0u, 0u);
    return uint4(v.x, width > 1u ? v.y : 0u, width > 2u ? v.z : 0u, width > 3u ? v.w : 0u);
}
// The row with the value in it; its other lanes stay.
inline uint4 LiberaParticleNamedSet(uint4 row, uint lane, uint type, uint4 bits)
{
    uint end = lane + (type >= 4u ? type - 2u : 1u);
    uint x = type == 3u ? (bits.x != 0u ? 1u : 0u) : bits.x;
    return uint4(lane == 0u ? x : row.x,
        lane <= 1u && end > 1u ? (lane == 0u ? bits.y : x) : row.y,
        lane <= 2u && end > 2u ? (lane == 0u ? bits.z : lane == 1u ? bits.y : x) : row.z,
        end > 3u ? (lane == 0u ? bits.w : lane == 1u ? bits.z : lane == 2u ? bits.y : x) : row.w);
}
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
    return uint4(p.seedAlive.x, 0u, 0u, 0u);
}
