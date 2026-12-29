R"LGPK(
#version 450
layout(local_size_x = 64) in;
)LGPK"
#include "LgpkLayout.generated.glsl.inc"
R"LGPK(
layout(set = 0, binding = 0, std430) readonly buffer ParticleBuffer { uvec4 particles[]; }; // rows of 16 bytes
layout(set = 0, binding = 1, rgba32f) uniform writeonly image2D particleOutput;
// Render Graph output rows (renderer bindings v5), copied into render_state for the billboard.
layout(set = 0, binding = 5, std430) readonly buffer RenderOutputBuffer { float renderOutputs[]; };
layout(set = 0, binding = 6, rgba32f) uniform writeonly image2D renderOutput;
layout(push_constant, std430) uniform PublishParameters { uint count; uint reserved; uint columns; uint stride;
    uint renderStride; uint renderTexels; uint particleBase; uint particleLayout; } publish;
LiberaParticle loadParticle(uint index) { LiberaParticle_LOAD(particles, index, publish.particleLayout); }
// A particle's random value: LiberaParticleRandom of Core/Shared/Shaders/GpuShared/Random.lsl (#213).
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
    LiberaParticle p = loadParticle(publish.particleBase + index);
    imageStore(particleOutput, base, vec4(LiberaParticleGetPosition(p), LiberaParticleGetAge(p)));
    imageStore(particleOutput, base + ivec2(1,0), vec4(LiberaParticleGetVelocity(p), LiberaParticleGetLifetime(p)));
    imageStore(particleOutput, base + ivec2(2,0), LiberaParticleGetColor(p));
    imageStore(particleOutput, base + ivec2(3,0), vec4(LiberaParticleGetSize(p), LiberaParticleGetRotation(p), 0.0));
    imageStore(particleOutput, base + ivec2(4,0), vec4(particleRandom(LiberaParticleGetSeed(p)),
        LiberaParticleGetAlive(p) ? 1.0 : 0.0, 0.0, 0.0));
    // The rows of the named attributes, two words a texel as 16-bit integers.
    uint rows = LiberaParticle_ROWS(publish.particleLayout);
    uint fixedRows = LiberaParticle_FIXED_ROWS(publish.particleLayout);
    for (uint row = fixedRows; row < rows; ++row) {
        uvec4 bits = particles[(publish.particleBase + index) * rows + row];
        int texel = 5 + int(row - fixedRows) * 2;
        imageStore(particleOutput, base + ivec2(texel, 0), vec4(bits.x & 65535u, bits.x >> 16u, bits.y & 65535u, bits.y >> 16u));
        imageStore(particleOutput, base + ivec2(texel + 1, 0), vec4(bits.z & 65535u, bits.z >> 16u, bits.w & 65535u, bits.w >> 16u));
    }
}
)LGPK"
