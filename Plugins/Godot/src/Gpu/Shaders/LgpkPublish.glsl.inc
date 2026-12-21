R"LGPK(
#version 450
layout(local_size_x = 64) in;
)LGPK"
#include "LgpkLayout.generated.glsl.inc"
R"LGPK(
layout(set = 0, binding = 0, std430) readonly buffer ParticleBuffer { LiberaParticle particles[]; };
layout(set = 0, binding = 1, rgba32f) uniform writeonly image2D particleOutput;
layout(set = 0, binding = 2, std430) readonly buffer CustomBuffer { uint customValues[]; };
// Render Graph output rows (renderer bindings v5), copied into render_state for the billboard.
layout(set = 0, binding = 5, std430) readonly buffer RenderOutputBuffer { float renderOutputs[]; };
layout(set = 0, binding = 6, rgba32f) uniform writeonly image2D renderOutput;
#ifdef LIBERA_GPU_SELECTED_IMAGE
layout(set = 0, binding = 3, std430) readonly buffer ReceiptBuffer { uint receipt[]; };
layout(set = 0, binding = 4, std430) readonly buffer SelectorBuffer { uint frameSelector[]; };
// Every uint is two EXACT 16-bit integers in float channels, never one float.
vec4 packHeader(uint a, uint b) {
    return vec4(float(a & 65535u), float(a >> 16u), float(b & 65535u), float(b >> 16u));
}
#endif
layout(push_constant, std430) uniform PublishParameters { uint count; uint customStride; uint columns; uint stride;
    uint renderStride; uint renderTexels; uint particleBase; uint pad1; } publish;
// A particle's random value: LiberaParticleRandom of Runtime/Shared/Shaders/GpuShared/Random.lsl (#213).
uint publishHash(uint x) {
    x ^= x >> 16u; x *= 0x7feb352du; x ^= x >> 15u; x *= 0x846ca68bu;
    return x ^ (x >> 16u);
}
float particleRandom(uint seed) {
    return float(publishHash(seed ^ publishHash(0xffffff03u + 0x9e3779b9u) ^ publishHash(0x85ebca6bu)) >> 8u) * (1.0 / 16777216.0);
}
// #278: particleBase = a pooled system's first particle in the pool chunk (0 for its own or drawn copy).
void main() {
    uint index = gl_GlobalInvocationID.x;
    if (index >= publish.count) return;
    ivec2 base = ivec2(int(index % publish.columns) * int(publish.stride), int(index / publish.columns));
    ivec2 renderBase = ivec2(int(index % publish.columns) * int(publish.renderTexels), int(index / publish.columns));
    for (uint texel = 0u; texel < publish.renderTexels; ++texel) {
        vec4 value = vec4(0.0);
        for (uint lane = 0u; lane < 4u; ++lane) {
            uint offset = texel * 4u + lane;
            if (offset < publish.renderStride) value[lane] = renderOutputs[index * publish.renderStride + offset];
        }
        imageStore(renderOutput, renderBase + ivec2(int(texel), 0), value);
    }
#ifdef LIBERA_GPU_SELECTED_IMAGE
    uint source = receipt[6];
    uint target = (((source >> 1u) + 1u) << 1u) | ((source & 1u) ^ 1u);
    bool ready = receipt[0] == 1u && (source >> 1u) != 0u &&
        (source >> 1u) != 0x7fffffffu && frameSelector[0] == target;
    if (index == 0u) {
        imageStore(particleOutput, ivec2(0, 0), ready ? packHeader(receipt[0], receipt[1]) : vec4(0.0));
        imageStore(particleOutput, ivec2(1, 0), ready ? packHeader(receipt[2], receipt[3]) : vec4(0.0));
        imageStore(particleOutput, ivec2(2, 0), ready ? packHeader(receipt[4], receipt[5]) : vec4(0.0));
        imageStore(particleOutput, ivec2(3, 0), ready ? packHeader(receipt[6], receipt[7]) : vec4(0.0));
        imageStore(particleOutput, ivec2(4, 0), ready ? packHeader(receipt[8], frameSelector[0]) : vec4(0.0));
    }
    base.y += 1;
    if (!ready) {
        for (uint block = 0u; block < publish.stride; ++block)
            imageStore(particleOutput, base + ivec2(int(block), 0), vec4(0.0));
        return;
    }
#endif
    LiberaParticle p = particles[publish.particleBase + index];
    imageStore(particleOutput, base, vec4(LiberaParticleGetPosition(p), LiberaParticleGetAge(p)));
    imageStore(particleOutput, base + ivec2(1,0), vec4(LiberaParticleGetVelocity(p), LiberaParticleGetLifetime(p)));
    imageStore(particleOutput, base + ivec2(2,0), LiberaParticleGetColor(p));
    imageStore(particleOutput, base + ivec2(3,0), vec4(LiberaParticleGetSize(p), LiberaParticleGetRotation(p), LiberaParticleGetCustom0(p)));
    imageStore(particleOutput, base + ivec2(4,0), vec4(particleRandom(LiberaParticleGetSeed(p)),
        LiberaParticleGetAlive(p) ? 1.0 : 0.0,LiberaParticleGetCustom1(p),LiberaParticleGetCustom2(p)));
    for(uint block=0u;block<(publish.customStride+1u)/2u;++block) {
        vec4 value=vec4(0.0);
        for(uint c=0u;c<2u;++c) if(block*2u+c<publish.customStride) {
            uint bits=customValues[(publish.particleBase+index)*publish.customStride+block*2u+c];
            value[c*2u]=float(bits&65535u); value[c*2u+1u]=float(bits>>16u);
        }
        imageStore(particleOutput,base+ivec2(5+int(block),0),value);
    }
}
)LGPK"
