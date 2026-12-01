R"TOPOLOGY(
#version 450
// Test-only, unconnected identity snapshot candidate; not a spawn commit.
layout(local_size_x = 1) in;
struct Particle {
    vec4 positionAge;
    vec4 velocityLifetime;
    vec4 color;
    vec4 sizeRotation;
    uvec4 seedAlive;
};
layout(set = 0, binding = 0, std430) readonly buffer ParticleBuffer { Particle particles[]; };
layout(set = 0, binding = 1, std430) readonly buffer EligibleBuffer { uint eligible[]; };
layout(set = 0, binding = 2, std430) readonly buffer PlannedBuffer { uvec2 planned[]; };
layout(set = 0, binding = 3, std430) readonly buffer PrepareBuffer { uint prep[]; };
layout(set = 0, binding = 4, std430) readonly buffer ActiveBuffer { uvec2 activeIds[]; };
layout(set = 0, binding = 5, std430) buffer CandidateBuffer { uvec2 candidate[]; };
layout(set = 0, binding = 6, std430) buffer CandidateStateBuffer { uint state[]; };
layout(set = 0, binding = 7, std430) readonly buffer SourceTicketBuffer { uint ticket[]; };
layout(push_constant, std430) uniform Range { uint capacity; uint start; uint count; uint padding; } range;
const uint IDLE = 0u, READY = 1u, FAILED = 2u, WRITING = 4u;
const uint MAX_COUNT = 4194240u;
const uint MAX_CANDIDATE_CAPACITY = 4096u;
void fail() { atomicOr(state[0], FAILED); }
bool lessOrEqual(uvec2 a, uvec2 b) {
    return a.y < b.y || (a.y == b.y && a.x <= b.x);
}
uint slotAt(uint j) {
    uint tail = range.capacity - range.start;
    return j < tail ? range.start + j : j - tail;
}
void main() {
    if (state.length() < 9) return; // Host admission is mandatory.
    if (any(notEqual(gl_WorkGroupID, uvec3(0)))) { fail(); return; }
    if (atomicCompSwap(state[0], IDLE, WRITING) != IDLE) { fail(); return; }
    if (range.capacity == 0u || range.capacity > MAX_CANDIDATE_CAPACITY || range.start >= range.capacity ||
        range.count > range.capacity || range.count > MAX_COUNT ||
        uint(particles.length()) < range.capacity || uint(eligible.length()) < range.count ||
        uint(planned.length()) < range.count || prep.length() < 8 ||
        uint(activeIds.length()) < range.capacity || uint(candidate.length()) < range.capacity ||
        ticket.length() < 7) {
        fail(); return;
    }
    uvec2 scope = uvec2(prep[1], prep[2]);
    uvec2 last = uvec2(prep[3], prep[4]);
    uvec2 proposed = uvec2(prep[5], prep[6]);
    if (prep[0] != READY || (scope.x | scope.y) == 0u ||
        last.y > 0x7fffffffu || proposed.y > 0x7fffffffu || prep[7] > range.count ||
        (ticket[0] >> 1u) == 0u || (ticket[0] >> 1u) == 0x7fffffffu ||
        ticket[1] != scope.x || ticket[2] != scope.y ||
        ticket[3] != last.x || ticket[4] != last.y || (ticket[5] | ticket[6]) == 0u) {
        fail(); return;
    }
    for (uint slot = 0u; slot < range.capacity; ++slot) {
        uvec2 id = activeIds[slot];
        if (particles[slot].seedAlive.y != 0u &&
            ((id.x | id.y) == 0u || !lessOrEqual(id, last))) {
            fail(); return;
        }
    }
    uvec2 next = last;
    uint births = 0u;
    for (uint j = 0u; j < range.count; ++j) {
        uint flag = particles[slotAt(j)].seedAlive.y == 0u ? 1u : 0u;
        uvec2 id = planned[j];
        if (eligible[j] != flag) { fail(); return; }
        if (flag != 0u) {
            if (next.x == 0xffffffffu && next.y == 0x7fffffffu) { fail(); return; }
            ++next.x;
            if (next.x == 0u) ++next.y;
            ++births;
            if (any(notEqual(id, next))) { fail(); return; }
        } else if (any(notEqual(id, uvec2(0u)))) { fail(); return; }
    }
    if (births != prep[7] || any(notEqual(next, proposed))) { fail(); return; }
    for (uint slot = 0u; slot < range.capacity; ++slot) candidate[slot] = activeIds[slot];
    for (uint j = 0u; j < range.count; ++j)
        if (eligible[j] != 0u) candidate[slotAt(j)] = planned[j];
    state[1] = scope.x;
    state[2] = scope.y;
    state[3] = next.x;
    state[4] = next.y;
    state[5] = births;
    state[6] = ticket[0];
    state[7] = ticket[5];
    state[8] = ticket[6];
    memoryBarrierBuffer();
    if (atomicCompSwap(state[0], WRITING, READY) != WRITING) fail();
}
)TOPOLOGY"
