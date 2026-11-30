#ifndef LIBRA_PARTICLE_CUSTOM_INCLUDED
#define LIBRA_PARTICLE_CUSTOM_INCLUDED
Texture2D<float4> _ParticleExtraValues;
uint _ParticleExtraCount, _ParticleExtraWidth;
float LibraParticleExtraRaw(float index, uint lane)
{
    if(lane>=_ParticleExtraCount || _ParticleExtraWidth==0u) return 0.0;
    uint scalar=uint(index)*_ParticleExtraCount+lane;
    uint texel=scalar/4u;
    return _ParticleExtraValues.Load(int3(texel%_ParticleExtraWidth,texel/_ParticleExtraWidth,0))[scalar%4u];
}
#define LIBRA_PARTICLE_CUSTOM_READ(particle,channel,kind) ((channel)<16u?ParticleMaterialBuiltinCustom(particle,channel):ParticleCustomDecode(LibraParticleExtraRaw(particle.index,(channel)-16u),kind))
#endif
