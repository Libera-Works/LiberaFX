#ifndef LIBERA_GPU_PARTICLE_CUSTOM_INCLUDED
#define LIBERA_GPU_PARTICLE_CUSTOM_INCLUDED
StructuredBuffer<uint> LiberaGpuCustomBuffer;
uint LiberaGpuCustomStride;
uint LiberaGpuParticleCustomRaw(float index, uint lane)
{
    return lane<LiberaGpuCustomStride?LiberaGpuCustomBuffer[uint(index)*LiberaGpuCustomStride+lane]:0u;
}
#define LIBERA_PARTICLE_CUSTOM_READ(particle,channel,kind) ((channel)<3u?particle.custom0[channel]:ParticleCustomDecodeBits(LiberaGpuParticleCustomRaw(particle.index,(channel)-3u),kind))
#endif
