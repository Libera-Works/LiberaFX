R"LGPK(
uniform sampler2D particle_state : filter_nearest, repeat_disable;
uniform int particle_state_columns=64;
uniform int particle_state_stride=5;
uniform int particle_custom_stride=0;
uint GpuParticleCustomBits(float index, uint lane) {
    if(lane>=uint(particle_custom_stride)) return 0u;
    ivec2 base=ivec2((int(index)%particle_state_columns)*particle_state_stride,int(index)/particle_state_columns);
#ifdef LIBERA_GPU_SELECTED_IMAGE
    base.y += 1;
#endif
    vec4 packed=texelFetch(particle_state,base+ivec2(5+int(lane/2u),0),0);
    uint c=(lane%2u)*2u;
    uint bits=uint(packed[c])|(uint(packed[c+1u])<<16u);
    return bits;
}
#define LIBERA_PARTICLE_CUSTOM_READ(particle,channel,kind) ((channel)<3u?particle.custom0[channel]:ParticleCustomDecodeBits(GpuParticleCustomBits(particle.index,(channel)-3u),kind))
)LGPK"
