// #250 fixed-step render interpolation: each slot drawn between its previous step and its last step by Alpha. A slot
// that holds another particle than before (dead then, dead now, another seed, or younger: the slot was reused) draws
// its last step as it is; with an Alpha of 1 all do, word for word, so that it is a copy. Position, age, colour, size and rotation are mixed; velocity, lifetime,
// the seed / alive words and the named attributes are the last step's. Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

float LiberaBlend1(float from, float to, float alpha) { return from + (to - from) * alpha; }
float2 LiberaBlend2(float2 from, float2 to, float alpha) { return from + (to - from) * alpha; }
float3 LiberaBlend3(float3 from, float3 to, float alpha) { return from + (to - from) * alpha; }
float4 LiberaBlend4(float4 from, float4 to, float alpha) { return from + (to - from) * alpha; }

LIBERA_KERNELS

void BlendMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    LiberaParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + i);
    LiberaParticle q = LIBERA_LOAD(Previous, i);
    if (LIBERA_CONST(Alpha) < 1.0 && LiberaParticleGetAlive(p) && LiberaParticleGetAlive(q) && LiberaParticleGetSeed(q) == LiberaParticleGetSeed(p) &&
        LiberaParticleGetAge(q) <= LiberaParticleGetAge(p))
    {
        float alpha = LIBERA_CONST(Alpha);
        LiberaParticleSetPosition(p, LiberaBlend3(LiberaParticleGetPosition(q), LiberaParticleGetPosition(p), alpha));
        LiberaParticleSetAge(p, LiberaBlend1(LiberaParticleGetAge(q), LiberaParticleGetAge(p), alpha));
        LiberaParticleSetColor(p, LiberaBlend4(LiberaParticleGetColor(q), LiberaParticleGetColor(p), alpha));
        LiberaParticleSetSize(p, LiberaBlend2(LiberaParticleGetSize(q), LiberaParticleGetSize(p), alpha));
        LiberaParticleSetRotation(p, LiberaBlend1(LiberaParticleGetRotation(q), LiberaParticleGetRotation(p), alpha));
    }
    LIBERA_STORE(Drawn, i, p);
    uint shape = LIBERA_CONST(ParticleLayout);
    LIBERA_LOOP for (uint row = LiberaParticle_FIXED_ROWS(shape); row < LiberaParticle_ROWS(shape); ++row)
        LIBERA_STORE_ROW(Drawn, i, row, LIBERA_LOAD_ROW(Particles, LIBERA_CONST(ParticleBase) + i, row));
}
