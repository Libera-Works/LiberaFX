R"TOPOLOGY(
#version 450
// Internal, unconnected preparation only. Define exactly one pass:
// LIBRA_TOPOLOGY_CLEAR, LIBRA_TOPOLOGY_SCAN, LIBRA_TOPOLOGY_RESERVE or
// LIBRA_TOPOLOGY_PLAN or LIBRA_TOPOLOGY_SEAL. Host validation, exact
// dispatch dimensions, fresh Idle state and barriers before/after EVERY pass
// are mandatory; see USAGE.txt. No particle or committed counter is written.
#if defined(LIBRA_TOPOLOGY_SCAN) || defined(LIBRA_TOPOLOGY_PLAN)
layout(local_size_x = 64) in;
#else
layout(local_size_x = 1) in;
#endif

struct Particle {
    vec4 positionAge;
    vec4 velocityLifetime;
    vec4 color;
    vec4 sizeRotation;
    uvec4 seedAlive;
};
layout(set = 0, binding = 0, std430) readonly buffer ParticleBuffer { Particle particles[]; };
layout(set = 0, binding = 1, std430) buffer EligibleBuffer { uint eligible[]; };
layout(set = 0, binding = 2, std430) buffer PrefixBuffer { uint prefix[]; };
layout(set = 0, binding = 3, std430) buffer GroupBuffer { uint groups[]; };
layout(set = 0, binding = 4, std430) buffer PlannedBuffer { uvec2 planned[]; };
// status, scope low/high, committed low/high, proposed low/high, total
layout(set = 0, binding = 5, std430) buffer StateBuffer { uint state[]; };
layout(push_constant, std430) uniform Range { uint capacity; uint start; uint count; uint padding; } range;
shared uint scanValues[64];
shared uint stage;
shared uint groupOffset;
const uint IDLE = 0u, READY = 1u, FAILED = 2u, SCANNING = 4u, PLANNING = 8u;
const uint MAX_COUNT = 4194240u;
void fail() { atomicOr(state[0], FAILED); }

uint groupCount() {
    return range.count / 64u + (range.count % 64u != 0u ? 1u : 0u);
}
bool hasState() { return state.length() >= 8; }
bool validBuffers() {
    return range.capacity != 0u && range.start < range.capacity &&
        range.count <= range.capacity && range.count <= MAX_COUNT &&
        uint(particles.length()) >= range.capacity &&
        uint(eligible.length()) >= range.count && uint(prefix.length()) >= range.count &&
        uint(groups.length()) >= groupCount() && uint(planned.length()) >= range.count;
}
uint slotAt(uint j) {
    uint tail = range.capacity - range.start;
    return j < tail ? range.start + j : j - tail;
}

void main() {
    if (!hasState()) return; // Host must validate status-buffer admission.
    if (!validBuffers()) {
        fail();
        return;
    }
#if defined(LIBRA_TOPOLOGY_CLEAR)
    if (any(notEqual(gl_WorkGroupID, uvec3(0)))) { fail(); return; }
    if (atomicCompSwap(state[0], IDLE, SCANNING) != IDLE) { fail(); return; }
    for (uint group = 0u; group < groupCount(); ++group) groups[group] = 0xffffffffu;
#elif defined(LIBRA_TOPOLOGY_SCAN)
    if (gl_WorkGroupID.x >= groupCount() || gl_WorkGroupID.y != 0u || gl_WorkGroupID.z != 0u) {
        fail();
        return;
    }
    if (gl_LocalInvocationIndex == 0u) stage = atomicOr(state[0], 0u);
    memoryBarrierShared(); barrier();
    if (stage != SCANNING) { if (gl_LocalInvocationIndex == 0u) fail(); return; }
    uint j = gl_GlobalInvocationID.x;
    uint lane = gl_LocalInvocationIndex;
    uint flag = 0u;
    if (j < range.count) {
        flag = particles[slotAt(j)].seedAlive.y == 0u ? 1u : 0u;
        eligible[j] = flag;
    }
    scanValues[lane] = flag;
    memoryBarrierShared(); barrier();
    for (uint step = 1u; step < 64u; step *= 2u) {
        uint add = 0u;
        if (lane >= step) add = scanValues[lane - step];
        memoryBarrierShared(); barrier();
        scanValues[lane] += add;
        memoryBarrierShared(); barrier();
    }
    if (j < range.count) prefix[j] = scanValues[lane] - flag;
    if (lane == 63u) groups[gl_WorkGroupID.x] = scanValues[lane];
#elif defined(LIBRA_TOPOLOGY_RESERVE)
    if (any(notEqual(gl_WorkGroupID, uvec3(0)))) { fail(); return; }
    if (atomicOr(state[0], 0u) != SCANNING) { fail(); return; }
    uint scopeLo = state[1], scopeHi = state[2];
    uint lastLo = state[3], lastHi = state[4];
    if ((scopeLo | scopeHi) == 0u || lastHi > 0x7fffffffu) {
        fail();
        return;
    }
    uint total = 0u;
    for (uint group = 0u; group < groupCount(); ++group) {
        uint size = min(64u, range.count - group * 64u);
        uint count = groups[group];
        if (count > size || count > range.count - total) {
            fail();
            return;
        }
        groups[group] = total;
        total += count;
    }
    uint nextLo = lastLo + total;
    uint nextHi = lastHi + (nextLo < lastLo ? 1u : 0u);
    if (nextHi > 0x7fffffffu) {
        fail();
        return;
    }
    state[5] = nextLo;
    state[6] = nextHi;
    state[7] = total;
    if (atomicCompSwap(state[0], SCANNING, PLANNING) != SCANNING) fail();
#elif defined(LIBRA_TOPOLOGY_PLAN)
    if (gl_WorkGroupID.x >= groupCount() || gl_WorkGroupID.y != 0u || gl_WorkGroupID.z != 0u) {
        fail();
        return;
    }
    if (gl_LocalInvocationIndex == 0u) {
        stage = atomicOr(state[0], 0u);
        groupOffset = groups[gl_WorkGroupID.x];
    }
    memoryBarrierShared(); barrier();
    if (stage != PLANNING || groupOffset == 0xffffffffu || groupOffset > range.count) {
        if (gl_LocalInvocationIndex == 0u) fail();
        return;
    }
    uint j = gl_GlobalInvocationID.x;
    if (j < range.count) {
        if (eligible[j] == 0u) planned[j] = uvec2(0u, 0u);
        else {
            uint offset = groupOffset + prefix[j] + 1u;
            uint lastLo = state[3], lastHi = state[4];
            uint low = lastLo + offset;
            planned[j] = uvec2(low, lastHi + (low < lastLo ? 1u : 0u));
        }
    }
    memoryBarrierBuffer(); barrier();
    if (gl_LocalInvocationIndex == 0u) groups[gl_WorkGroupID.x] = 0xffffffffu;
#elif defined(LIBRA_TOPOLOGY_SEAL)
    if (any(notEqual(gl_WorkGroupID, uvec3(0)))) { fail(); return; }
    if (atomicOr(state[0], 0u) != PLANNING) { fail(); return; }
    for (uint group = 0u; group < groupCount(); ++group)
        if (groups[group] != 0xffffffffu) { fail(); return; }
    if (atomicCompSwap(state[0], PLANNING, READY) != PLANNING) fail();
#else
#error Select one topology preparation pass.
#endif
}
)TOPOLOGY"
