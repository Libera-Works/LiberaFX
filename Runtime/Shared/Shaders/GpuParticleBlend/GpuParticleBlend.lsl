// #250 fixed-step render interpolation: each slot drawn between its previous step and its last step by Alpha. A slot
// that holds another particle than before (dead then, dead now, another seed, or younger: the slot was reused) draws
// its last step as it is. Position, age, colour, size and rotation are mixed; velocity, lifetime, Custom0 (size.w) and
// the seed / alive words are the last step's. Portable Libera shader source: see docs/design/shader-sdk.md.
struct LiberaBlendParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBERA_DECLARATIONS

LIBERA_KERNELS

void BlendMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    LiberaBlendParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + i);
    LiberaBlendParticle q = LIBERA_LOAD(Previous, i);
    if (p.seedAlive.y != 0u && q.seedAlive.y != 0u && q.seedAlive.x == p.seedAlive.x &&
        q.positionAge.w <= p.positionAge.w)
    {
        float alpha = LIBERA_CONST(Alpha);
        p.positionAge = q.positionAge + (p.positionAge - q.positionAge) * alpha;
        p.color = q.color + (p.color - q.color) * alpha;
        p.sizeRotation.xyz = q.sizeRotation.xyz + (p.sizeRotation.xyz - q.sizeRotation.xyz) * alpha;
    }
    LIBERA_STORE(Drawn, i, p);
}
