// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
#ifndef LIBERA_GPU_LAYOUT_INCLUDED_TYPES
#define LIBERA_GPU_LAYOUT_INCLUDED_TYPES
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
// A particle buffer has rows of 16 bytes as its elements. Shaders load and store whole particles with these.
#define LiberaParticle_ROWS 5u
LiberaParticle LiberaParticleFromRows(uint4 row0, uint4 row1, uint4 row2, uint4 row3, uint4 row4)
{
    LiberaParticle p;
    p.positionAge = asfloat(row0);
    p.velocityLifetime = asfloat(row1);
    p.color = asfloat(row2);
    p.sizeRotation = asfloat(row3);
    p.seedAlive = row4;
    return p;
}
#define LiberaParticle_LOAD(rows, index) LiberaParticleFromRows(rows[(index) * LiberaParticle_ROWS + 0u], rows[(index) * LiberaParticle_ROWS + 1u], rows[(index) * LiberaParticle_ROWS + 2u], rows[(index) * LiberaParticle_ROWS + 3u], rows[(index) * LiberaParticle_ROWS + 4u])
#define LiberaParticle_STORE(rows, index, value) rows[(index) * LiberaParticle_ROWS + 0u] = asuint((value).positionAge); rows[(index) * LiberaParticle_ROWS + 1u] = asuint((value).velocityLifetime); rows[(index) * LiberaParticle_ROWS + 2u] = asuint((value).color); rows[(index) * LiberaParticle_ROWS + 3u] = asuint((value).sizeRotation); rows[(index) * LiberaParticle_ROWS + 4u] = (value).seedAlive
// A CPU particle is uploaded with the rows its draw reads (Layout.json, upload); the layout word names them, 0 is the full
// record. A row that is absent reads its default.
LiberaParticle LiberaParticleFromUpload(uint4 row0, uint4 row1, uint4 row2, uint4 row3)
{
    LiberaParticle p;
    p.positionAge = asfloat(uint4(row0.x, row0.y, row0.z, row0.w));
    p.velocityLifetime = asfloat(uint4(row2.x, row2.y, row2.z, row1.x));
    p.color = asfloat(uint4(row3.x, row3.y, row3.z, row3.w));
    p.sizeRotation = asfloat(uint4(row1.z, row1.w, row2.w, 0u));
    p.seedAlive = uint4(row1.y, 1u, 0u, 0u);
    return p;
}
#define LiberaParticle_RETURN_LAYOUT(rows, index, shape) if ((shape) == 0u) return LiberaParticle_LOAD(rows, index); uint at = (index) * ((shape) & 15u); uint4 row2 = uint4(0u, 0u, 0u, 0u); if (((shape) & 16u) != 0u) row2 = rows[at + 2u]; uint4 row3 = uint4(0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u); if (((shape) & 32u) != 0u) row3 = rows[at + 2u + (((shape) & 16u) != 0u ? 1u : 0u)]; return LiberaParticleFromUpload(rows[at + 0u], rows[at + 1u], row2, row3)
#endif
#ifndef LIBERA_GPU_LAYOUT_INCLUDED
#define LIBERA_GPU_LAYOUT_INCLUDED
// Every reader and writer of the record uses these functions; only they know its rows.
float3 LiberaParticleGetPosition(LiberaParticle p) { return p.positionAge.xyz; }
void LiberaParticleSetPosition(inout LiberaParticle p, float3 value) { p.positionAge.xyz = value; }
float3 LiberaParticleGetVelocity(LiberaParticle p) { return p.velocityLifetime.xyz; }
void LiberaParticleSetVelocity(inout LiberaParticle p, float3 value) { p.velocityLifetime.xyz = value; }
float4 LiberaParticleGetColor(LiberaParticle p) { return p.color; }
void LiberaParticleSetColor(inout LiberaParticle p, float4 value) { p.color = value; }
float2 LiberaParticleGetSize(LiberaParticle p) { return p.sizeRotation.xy; }
void LiberaParticleSetSize(inout LiberaParticle p, float2 value) { p.sizeRotation.xy = value; }
float LiberaParticleGetRotation(LiberaParticle p) { return p.sizeRotation.z; }
void LiberaParticleSetRotation(inout LiberaParticle p, float value) { p.sizeRotation.z = value; }
float LiberaParticleGetAge(LiberaParticle p) { return p.positionAge.w; }
void LiberaParticleSetAge(inout LiberaParticle p, float value) { p.positionAge.w = value; }
float LiberaParticleGetLifetime(LiberaParticle p) { return p.velocityLifetime.w; }
void LiberaParticleSetLifetime(inout LiberaParticle p, float value) { p.velocityLifetime.w = value; }
bool LiberaParticleGetAlive(LiberaParticle p) { return p.seedAlive.y != 0u; }
void LiberaParticleSetAlive(inout LiberaParticle p, bool value) { p.seedAlive.y = value ? 1u : 0u; }
// The stored word: anything above 1 is a damaged buffer.
uint LiberaParticleAliveWord(LiberaParticle p) { return p.seedAlive.y; }
// #347: in an event copy the word holds the names of its events, one bit for each; 0 is no event.
uint LiberaEventGetNames(LiberaParticle p) { return p.seedAlive.y; }
void LiberaEventSetNames(inout LiberaParticle p, uint names) { p.seedAlive.y = names; }
uint LiberaParticleGetSeed(LiberaParticle p) { return p.seedAlive.x; }
void LiberaParticleSetSeed(inout LiberaParticle p, uint value) { p.seedAlive.x = value; }
float LiberaParticleGetCustom0(LiberaParticle p) { return p.sizeRotation.w; }
void LiberaParticleSetCustom0(inout LiberaParticle p, float value) { p.sizeRotation.w = value; }
float LiberaParticleGetCustom1(LiberaParticle p) { return asfloat(p.seedAlive.z); }
void LiberaParticleSetCustom1(inout LiberaParticle p, float value) { p.seedAlive.z = asuint(value); }
float LiberaParticleGetCustom2(LiberaParticle p) { return asfloat(p.seedAlive.w); }
void LiberaParticleSetCustom2(inout LiberaParticle p, float value) { p.seedAlive.w = asuint(value); }
// All bytes zero: no particle.
LiberaParticle LiberaParticleEmpty()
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
uint4 LiberaParticleAttribute(LiberaParticle p, uint slot)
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
void LiberaParticleSetAttribute(inout LiberaParticle p, uint slot, uint4 bits)
{
    float4 v = asfloat(bits);
    if (slot == 0u) p.positionAge.xyz = v.xyz;
    else if (slot == 1u) p.velocityLifetime.xyz = v.xyz;
    else if (slot == 2u) p.color = v;
    else if (slot == 3u) p.sizeRotation.xy = v.xy;
    else if (slot == 4u) p.sizeRotation.z = v.x;
    else if (slot == 5u) p.positionAge.w = v.x;
    else if (slot == 6u) p.velocityLifetime.w = v.x;
    else if (slot == 7u) p.seedAlive.y = bits.x != 0u ? 1u : 0u;
    else if (slot == 9u) p.sizeRotation.w = v.x;
    else if (slot == 10u) p.seedAlive.z = bits.x;
    else if (slot == 11u) p.seedAlive.w = bits.x;
    else p.seedAlive.x = bits.x;
}
#endif
