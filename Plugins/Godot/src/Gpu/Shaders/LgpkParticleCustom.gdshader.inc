R"LGPK(
uniform sampler2D particle_state : filter_nearest, repeat_disable;
uniform int particle_state_columns=64;
uniform int particle_state_stride=5;
// #225: the words of a particle that hold named attributes; the state has only these. A channel is the word in the particle.
uniform int particle_named_first=0;
uniform int particle_named_words=0;
uint GpuParticleCustomBits(float index, uint word) {
    uint lane=word-uint(particle_named_first); // a word before the first one wraps past the last
    if(lane>=uint(particle_named_words)) return 0u;
    ivec2 base=ivec2((int(index)%particle_state_columns)*particle_state_stride,int(index)/particle_state_columns);
    vec4 packed=texelFetch(particle_state,base+ivec2(5+int(lane/2u),0),0);
    uint c=(lane%2u)*2u;
    uint bits=uint(packed[c])|(uint(packed[c+1u])<<16u);
    return bits;
}
#define LIBERA_PARTICLE_CUSTOM_READ(particle,channel,kind) ParticleCustomDecodeBits(GpuParticleCustomBits(particle.index,channel),kind)
)LGPK"
