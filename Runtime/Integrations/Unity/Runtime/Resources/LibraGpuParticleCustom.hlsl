#ifndef LIBRA_GPU_PARTICLE_CUSTOM_INCLUDED
#define LIBRA_GPU_PARTICLE_CUSTOM_INCLUDED
StructuredBuffer<uint> LibraGpuCustomBuffer;
uint LibraGpuCustomStride;
uint LibraGpuParticleCustomRaw(float index, uint lane)
{
    return lane<LibraGpuCustomStride?LibraGpuCustomBuffer[uint(index)*LibraGpuCustomStride+lane]:0u;
}
#define LIBRA_PARTICLE_CUSTOM_READ(particle,channel,kind) ((channel)<3u?particle.custom0[channel]:ParticleCustomDecodeBits(LibraGpuParticleCustomRaw(particle.index,(channel)-3u),kind))
#endif
