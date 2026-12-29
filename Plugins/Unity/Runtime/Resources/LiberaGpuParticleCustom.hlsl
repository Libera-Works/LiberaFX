#ifndef LIBERA_GPU_PARTICLE_CUSTOM_INCLUDED
#define LIBERA_GPU_PARTICLE_CUSTOM_INCLUDED
// #225: the drawn particles, rows of 16 bytes, and which rows they have (LiberaGpuLayout). A named attribute is a word of its particle.
StructuredBuffer<uint4> _LiberaParticleRows;
uint _LiberaParticleLayout;
// #278: a pooled GPU system's first particle in the shared pool chunk (0 for buffers of its own).
uint _LiberaParticleBase;
// Past the last word: an attribute that nothing writes.
uint LiberaGpuParticleCustomRaw(float index, uint word)
{
    uint rows=_LiberaParticleLayout&63u;
    return word/4u<rows?_LiberaParticleRows[(_LiberaParticleBase+uint(index))*rows+word/4u][word%4u]:0u;
}
#define LIBERA_PARTICLE_CUSTOM_READ(particle,channel,kind) ParticleCustomDecodeBits(LiberaGpuParticleCustomRaw(particle.index,channel),kind)
#endif
