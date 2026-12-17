#ifndef LIBERA_GPU_PARTICLE_CUSTOM_INCLUDED
#define LIBERA_GPU_PARTICLE_CUSTOM_INCLUDED
StructuredBuffer<uint> LiberaGpuCustomBuffer;
uint LiberaGpuCustomStride;
// #278: a pooled GPU system's first particle in the shared pool chunk (0 for buffers of its own); the custom data of
// particle i is at (base + i) × stride.
uint _LiberaParticleBase;
uint LiberaGpuParticleCustomRaw(float index, uint lane)
{
    return lane<LiberaGpuCustomStride?LiberaGpuCustomBuffer[(_LiberaParticleBase+uint(index))*LiberaGpuCustomStride+lane]:0u;
}
#define LIBERA_PARTICLE_CUSTOM_READ(particle,channel,kind) ((channel)<3u?particle.custom0[channel]:ParticleCustomDecodeBits(LiberaGpuParticleCustomRaw(particle.index,(channel)-3u),kind))
#endif
