uniform sampler2D particle_extra_values : filter_nearest,repeat_disable;
uniform int particle_extra_count=0;
uniform int particle_extra_width=1;
float ParticleExtraRaw(float index, uint lane)
{
    if(lane>=uint(particle_extra_count)) return 0.0;
    uint scalar=uint(index)*uint(particle_extra_count)+lane;
    uint texel=scalar/4u;
    return texelFetch(particle_extra_values,ivec2(int(texel%uint(particle_extra_width)),int(texel/uint(particle_extra_width))),0)[scalar%4u];
}
#ifndef LIBERA_PARTICLE_CUSTOM_READ
#define LIBERA_PARTICLE_CUSTOM_READ(particle,channel,kind) ((channel)<16u?ParticleMaterialBuiltinCustom(particle,channel):ParticleCustomDecode(ParticleExtraRaw(particle.index,(channel)-16u),kind))
#endif
