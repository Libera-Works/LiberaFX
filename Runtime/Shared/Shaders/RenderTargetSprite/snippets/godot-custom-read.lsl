// Custom attributes past channel 15 (CPU particles with material links): the Extra texture packs ProgramInfo.z
// scalars per particle, ProgramInfo.w texels per row (as the Godot sprite materials' particle_extra_values).
float ParticleExtraRaw(float index, uint lane)
{
    uint4 program = LIBERA_CONST(ProgramInfo);
    if (lane >= program.z || program.w == 0u) return 0.0;
    uint scalar = uint(index) * program.z + lane;
    uint texel = scalar / 4u;
    return LIBERA_LOAD(Extra, int2(int(texel % program.w), int(texel / program.w)))[scalar % 4u];
}
#define LIBERA_PARTICLE_CUSTOM_READ(particle,channel,kind) ((channel)<16u?ParticleMaterialBuiltinCustom(particle,channel):ParticleCustomDecode(ParticleExtraRaw(particle.index,(channel)-16u),kind))
