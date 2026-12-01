R"TOPOLOGY(
#version 450
// Test-only selector transaction. Not connected to particle playback or draw.
layout(local_size_x = 1) in;
layout(set = 0, binding = 0, std430) readonly buffer DescriptorBuffer { uint descriptors[]; };
layout(set = 0, binding = 1, std430) readonly buffer IdentityBuffer { uint identity[]; };
layout(set = 0, binding = 2, std430) readonly buffer ParticleStateBuffer { uint particleState[]; };
layout(set = 0, binding = 3, std430) buffer SelectorBuffer { uint selector[]; };
layout(set = 0, binding = 4, std430) buffer ReportBuffer { uint report[]; };
void main() {
    if (any(notEqual(gl_WorkGroupID, uvec3(0)))) return;
    if (report.length() < 1) return;
    if (atomicCompSwap(report[0], 0u, 5u) != 0u) return;
    if (descriptors.length() < 16 || identity.length() < 9 ||
        particleState.length() < 9 || selector.length() < 1) {
        report[0] = 2u; return;
    }
    if (identity[0] != 1u || particleState[0] != 1u) { report[0] = 2u; return; }
    for (uint i = 1u; i < 9u; ++i)
        if (identity[i] != particleState[i]) { report[0] = 2u; return; }
    uint expected = identity[6];
    uint generation = expected >> 1u;
    if (generation == 0u || (identity[1] | identity[2]) == 0u ||
        (identity[7] | identity[8]) == 0u || identity[5] > 4096u) {
        report[0] = 2u; return;
    }
    if (generation == 0x7fffffffu) { report[0] = 4u; return; }
    uint target = ((generation + 1u) << 1u) | ((expected & 1u) ^ 1u);
    uint sourceOffset = (expected & 1u) * 8u;
    uint targetOffset = (target & 1u) * 8u;
    if (descriptors[sourceOffset] != expected ||
        descriptors[sourceOffset + 1u] != identity[1] ||
        descriptors[sourceOffset + 2u] != identity[2] ||
        descriptors[targetOffset] != target ||
        descriptors[targetOffset + 1u] != identity[1] ||
        descriptors[targetOffset + 2u] != identity[2] ||
        descriptors[targetOffset + 3u] != identity[3] ||
        descriptors[targetOffset + 4u] != identity[4] ||
        descriptors[targetOffset + 5u] != identity[7] ||
        descriptors[targetOffset + 6u] != identity[8] ||
        descriptors[targetOffset + 7u] != identity[5]) {
        report[0] = 2u; return;
    }
    uint oldLo = descriptors[sourceOffset + 3u], oldHi = descriptors[sourceOffset + 4u];
    uint nextLo = oldLo + identity[5];
    uint nextHi = oldHi + (nextLo < oldLo ? 1u : 0u);
    if (oldHi > 0x7fffffffu || nextHi > 0x7fffffffu ||
        identity[3] != nextLo || identity[4] != nextHi) {
        report[0] = 2u; return;
    }
    if (atomicCompSwap(selector[0], expected, target) != expected) { report[0] = 3u; return; }
    memoryBarrierBuffer();
    report[0] = 1u;
}
)TOPOLOGY"
