// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
#ifndef LIBERA_GPU_LAYOUT_INCLUDED_TYPES
#define LIBERA_GPU_LAYOUT_INCLUDED_TYPES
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
// A particle buffer has rows of 16 bytes as its elements. The layout word says which rows a particle has: their number in the
// lowest bits, then a bit for each row that can be absent, then the one of uploaded CPU particles, which all live. An absent row
// reads its defaults. Alive has no lane: a dead particle is stored with a Lifetime of 0. The rows of the named attributes come
// last; loading and storing a LiberaParticle leaves them alone (LIBERA_LOAD_ROW, LIBERA_STORE_ROW).
#define LiberaParticle_ROWS(shape) ((shape) & 63u)
#define LiberaParticle_FIXED_ROWS(shape) (2u + (((shape) & 64u) != 0u ? 1u : 0u) + (((shape) & 128u) != 0u ? 1u : 0u))
// Every row: an event copy.
#define LiberaParticle_FULL_LAYOUT 196u
LiberaParticle LiberaParticleFromRows(uint4 row0, uint4 row1, uint4 row2, uint4 row3, uint shape)
{
    LiberaParticle p;
    p.positionAge = asfloat(uint4(row0.x, row0.y, row0.z, row0.w));
    p.velocityLifetime = asfloat(uint4(row2.x, row2.y, row2.z, row1.x));
    p.color = asfloat(uint4(row3.x, row3.y, row3.z, row3.w));
    p.sizeRotation = asfloat(uint4(row1.z, row1.w, row2.w, 0u));
    p.seedAlive = uint4(row1.y, ((shape & 256u) != 0u || asfloat(row1.x) > 0.0) ? 1u : 0u, 0u, 0u);
    return p;
}
// The bodies of the functions that load and store a particle of a buffer.
#define LiberaParticle_LOAD(rows, index, shape) uint at = (index) * LiberaParticle_ROWS(shape); uint4 row2 = uint4(0u, 0u, 0u, 0u); if (((shape) & 64u) != 0u) row2 = rows[at + 2u]; uint4 row3 = uint4(0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u); if (((shape) & 128u) != 0u) row3 = rows[at + 2u + (((shape) & 64u) != 0u ? 1u : 0u)]; return LiberaParticleFromRows(rows[at + 0u], rows[at + 1u], row2, row3, shape)
#define LiberaParticle_STORE(rows, index, value, shape) uint at = (index) * LiberaParticle_ROWS(shape); rows[at + 0u] = uint4(asuint((value).positionAge.x), asuint((value).positionAge.y), asuint((value).positionAge.z), asuint((value).positionAge.w)); rows[at + 1u] = uint4(((value).seedAlive.y != 0u ? asuint((value).velocityLifetime.w) : 0u), (value).seedAlive.x, asuint((value).sizeRotation.x), asuint((value).sizeRotation.y)); if (((shape) & 64u) != 0u) rows[at + 2u] = uint4(asuint((value).velocityLifetime.x), asuint((value).velocityLifetime.y), asuint((value).velocityLifetime.z), asuint((value).sizeRotation.z)); if (((shape) & 128u) != 0u) rows[at + 2u + (((shape) & 64u) != 0u ? 1u : 0u)] = uint4(asuint((value).color.x), asuint((value).color.y), asuint((value).color.z), asuint((value).color.w))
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
uint LiberaParticleGetSeed(LiberaParticle p) { return p.seedAlive.x; }
void LiberaParticleSetSeed(inout LiberaParticle p, uint value) { p.seedAlive.x = value; }
// A named attribute has word = slot - LIBERA_PARTICLE_NAMED_SLOT, counted from the start of its particle: row word / 4, lane word % 4.
// No value crosses a row. type is that of the packet (4 to 6: two to four lanes; 3: 0 or 1).
uint4 LiberaParticleNamedGet(uint4 row, uint lane, uint type)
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
uint4 LiberaParticleNamedSet(uint4 row, uint lane, uint type, uint4 bits)
{
    uint end = lane + (type >= 4u ? type - 2u : 1u);
    uint x = type == 3u ? (bits.x != 0u ? 1u : 0u) : bits.x;
    return uint4(lane == 0u ? x : row.x,
        lane <= 1u && end > 1u ? (lane == 0u ? bits.y : x) : row.y,
        lane <= 2u && end > 2u ? (lane == 0u ? bits.z : lane == 1u ? bits.y : x) : row.z,
        end > 3u ? (lane == 0u ? bits.w : lane == 1u ? bits.z : lane == 2u ? bits.y : x) : row.w);
}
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
    else p.seedAlive.x = bits.x;
}
#endif
