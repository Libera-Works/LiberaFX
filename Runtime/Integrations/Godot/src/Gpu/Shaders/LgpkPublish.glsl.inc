R"LGPK(
#version 450
layout(local_size_x = 64) in;
struct Particle {
    vec4 positionAge;
    vec4 velocityLifetime;
    vec4 color;
    vec4 sizeRotation;
    uvec4 seedAlive;
};
layout(set = 0, binding = 0, std430) readonly buffer ParticleBuffer { Particle particles[]; };
layout(set = 0, binding = 1, rgba32f) uniform writeonly image2D particleOutput;
layout(set = 0, binding = 2, std430) readonly buffer CustomBuffer { uint customValues[]; };
layout(push_constant, std430) uniform PublishParameters { uint count; uint customStride; uint columns; uint stride; } publish;
void main() {
    uint index = gl_GlobalInvocationID.x;
    if (index >= publish.count) return;
    ivec2 base = ivec2(int(index % publish.columns) * int(publish.stride), int(index / publish.columns));
    Particle p = particles[index];
    imageStore(particleOutput, base, p.positionAge);
    imageStore(particleOutput, base + ivec2(1,0), p.velocityLifetime);
    imageStore(particleOutput, base + ivec2(2,0), p.color);
    imageStore(particleOutput, base + ivec2(3,0), p.sizeRotation);
    imageStore(particleOutput, base + ivec2(4,0), vec4(float(p.seedAlive.x>>8)/16777215.0,float(p.seedAlive.y),uintBitsToFloat(p.seedAlive.z),uintBitsToFloat(p.seedAlive.w)));
    for(uint block=0u;block<(publish.customStride+1u)/2u;++block) {
        vec4 value=vec4(0.0);
        for(uint c=0u;c<2u;++c) if(block*2u+c<publish.customStride) {
            uint bits=customValues[index*publish.customStride+block*2u+c];
            value[c*2u]=float(bits&65535u); value[c*2u+1u]=float(bits>>16u);
        }
        imageStore(particleOutput,base+ivec2(5+int(block),0),value);
    }
}
)LGPK"
