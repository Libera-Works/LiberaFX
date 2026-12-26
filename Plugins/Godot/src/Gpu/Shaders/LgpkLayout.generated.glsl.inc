// Generated from Editor/Assets/Gpu/Layout.json by Tools/Write-GpuLayout.py. DO NOT EDIT.
R"LGPK(
struct LiberaParticle
{
    vec4 positionAge; // Position xyz, Age w
    vec4 velocityLifetime; // Velocity xyz, Lifetime w
    vec4 color; // Color xyzw
    vec4 sizeRotation; // Size xy, Rotation z, Custom0 w
    uvec4 seedAlive; // Seed x, Alive y, Custom1 z (float bits), Custom2 w (float bits)
};
// Every reader and writer of the record uses these functions; only they know its rows.
vec3 LiberaParticleGetPosition(LiberaParticle p) { return p.positionAge.xyz; }
void LiberaParticleSetPosition(inout LiberaParticle p, vec3 value) { p.positionAge.xyz = value; }
vec3 LiberaParticleGetVelocity(LiberaParticle p) { return p.velocityLifetime.xyz; }
void LiberaParticleSetVelocity(inout LiberaParticle p, vec3 value) { p.velocityLifetime.xyz = value; }
vec4 LiberaParticleGetColor(LiberaParticle p) { return p.color; }
void LiberaParticleSetColor(inout LiberaParticle p, vec4 value) { p.color = value; }
vec2 LiberaParticleGetSize(LiberaParticle p) { return p.sizeRotation.xy; }
void LiberaParticleSetSize(inout LiberaParticle p, vec2 value) { p.sizeRotation.xy = value; }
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
float LiberaParticleGetCustom1(LiberaParticle p) { return uintBitsToFloat(p.seedAlive.z); }
void LiberaParticleSetCustom1(inout LiberaParticle p, float value) { p.seedAlive.z = floatBitsToUint(value); }
float LiberaParticleGetCustom2(LiberaParticle p) { return uintBitsToFloat(p.seedAlive.w); }
void LiberaParticleSetCustom2(inout LiberaParticle p, float value) { p.seedAlive.w = floatBitsToUint(value); }
// All bytes zero: no particle.
LiberaParticle LiberaParticleEmpty()
{
    LiberaParticle p;
    p.positionAge = vec4(0.0, 0.0, 0.0, 0.0);
    p.velocityLifetime = vec4(0.0, 0.0, 0.0, 0.0);
    p.color = vec4(0.0, 0.0, 0.0, 0.0);
    p.sizeRotation = vec4(0.0, 0.0, 0.0, 0.0);
    p.seedAlive = uvec4(0u, 0u, 0u, 0u);
    return p;
}
// A fixed attribute by its slot in an LGPK packet, as the bits of its lanes (unused lanes zero).
uvec4 LiberaParticleAttribute(LiberaParticle p, uint slot)
{
    if (slot == 0u) return floatBitsToUint(vec4(p.positionAge.xyz, 0.0));
    if (slot == 1u) return floatBitsToUint(vec4(p.velocityLifetime.xyz, 0.0));
    if (slot == 2u) return floatBitsToUint(p.color);
    if (slot == 3u) return floatBitsToUint(vec4(p.sizeRotation.xy, 0.0, 0.0));
    if (slot == 4u) return floatBitsToUint(vec4(p.sizeRotation.z, 0.0, 0.0, 0.0));
    if (slot == 5u) return floatBitsToUint(vec4(p.positionAge.w, 0.0, 0.0, 0.0));
    if (slot == 6u) return floatBitsToUint(vec4(p.velocityLifetime.w, 0.0, 0.0, 0.0));
    if (slot == 7u) return uvec4(p.seedAlive.y != 0u ? 1u : 0u, 0u, 0u, 0u);
    if (slot == 9u) return floatBitsToUint(vec4(p.sizeRotation.w, 0.0, 0.0, 0.0));
    if (slot == 10u) return uvec4(p.seedAlive.z, 0u, 0u, 0u);
    if (slot == 11u) return uvec4(p.seedAlive.w, 0u, 0u, 0u);
    return uvec4(p.seedAlive.x, 0u, 0u, 0u);
}
void LiberaParticleSetAttribute(inout LiberaParticle p, uint slot, uvec4 bits)
{
    vec4 v = uintBitsToFloat(bits);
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
)LGPK"
