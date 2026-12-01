R"TOPOLOGY(
#version 450
// Test-only, spawn-only particle staging; define LIBRA_STAGE_INIT or SEAL.
layout(local_size_x = 1) in;
struct Particle {
    vec4 positionAge;
    vec4 velocityLifetime;
    vec4 color;
    vec4 sizeRotation;
    uvec4 seedAlive;
};
layout(set = 0, binding = 0, std430) readonly buffer ActiveParticlesBuffer { Particle activeParticles[]; };
layout(set = 0, binding = 1, std430) readonly buffer ActiveIdsBuffer { uvec2 activeIds[]; };
layout(set = 0, binding = 2, std430) readonly buffer CandidateIdsBuffer { uvec2 candidateIds[]; };
layout(set = 0, binding = 3, std430) readonly buffer EligibleBuffer { uint eligible[]; };
layout(set = 0, binding = 4, std430) readonly buffer PlannedBuffer { uvec2 planned[]; };
layout(set = 0, binding = 5, std430) readonly buffer IdentityBuffer { uint identity[]; };
layout(set = 0, binding = 6, std430) readonly buffer TicketBuffer { uint ticket[]; };
layout(set = 0, binding = 7, std430) buffer StagedBuffer { Particle staged[]; };
layout(set = 0, binding = 8, std430) buffer ReceiptBuffer { uint receipt[]; };
layout(push_constant, std430) uniform Range { uint capacity; uint start; uint count; uint padding; } range;
const uint IDLE = 0u, READY = 1u, FAILED = 2u, WRITING = 4u;
const uint MAX_CAPACITY = 4096u;
void fail() { atomicOr(receipt[0], FAILED); }
bool validBuffers() {
    return range.capacity != 0u && range.capacity <= MAX_CAPACITY &&
        range.start < range.capacity && range.count <= range.capacity &&
        uint(activeParticles.length()) >= range.capacity && uint(activeIds.length()) >= range.capacity &&
        uint(candidateIds.length()) >= range.capacity && uint(eligible.length()) >= range.count &&
        uint(planned.length()) >= range.count && identity.length() >= 9 && ticket.length() >= 7 &&
        uint(staged.length()) >= range.capacity;
}
bool validIdentity() {
    return identity[0] == READY && (identity[1] | identity[2]) != 0u &&
        identity[1] == ticket[1] && identity[2] == ticket[2] && identity[6] == ticket[0] &&
        identity[7] == ticket[5] && identity[8] == ticket[6] &&
        (ticket[5] | ticket[6]) != 0u && (ticket[0] >> 1u) != 0u &&
        (ticket[0] >> 1u) != 0x7fffffffu && ticket[4] <= 0x7fffffffu &&
        identity[4] <= 0x7fffffffu && identity[5] <= range.count;
}
uint slotAt(uint j) {
    uint tail = range.capacity - range.start;
    return j < tail ? range.start + j : j - tail;
}
bool equalParticle(Particle a, Particle b) {
    return all(equal(floatBitsToUint(a.positionAge), floatBitsToUint(b.positionAge))) &&
        all(equal(floatBitsToUint(a.velocityLifetime), floatBitsToUint(b.velocityLifetime))) &&
        all(equal(floatBitsToUint(a.color), floatBitsToUint(b.color))) &&
        all(equal(floatBitsToUint(a.sizeRotation), floatBitsToUint(b.sizeRotation))) &&
        all(equal(a.seedAlive, b.seedAlive));
}
bool finite4(vec4 v) { return all(notEqual(floatBitsToUint(v) & 0x7f800000u, uvec4(0x7f800000u))); }
bool live(Particle p) {
    return p.seedAlive.y == 1u && finite4(p.positionAge) && finite4(p.velocityLifetime) &&
        finite4(p.color) && finite4(p.sizeRotation) && p.positionAge.w >= 0.0 &&
        p.velocityLifetime.w > 0.0 && p.positionAge.w < p.velocityLifetime.w;
}
void main() {
    if (receipt.length() < 9) return;
    if (any(notEqual(gl_WorkGroupID, uvec3(0)))) { fail(); return; }
#if defined(LIBRA_STAGE_INIT)
    if (atomicCompSwap(receipt[0], IDLE, WRITING) != IDLE) { fail(); return; }
    if (!validBuffers()) { fail(); return; }
    if (!validIdentity()) { fail(); return; }
    for (uint slot = 0u; slot < range.capacity; ++slot) staged[slot] = activeParticles[slot];
    for (uint i = 1u; i < 9u; ++i) receipt[i] = identity[i];
#elif defined(LIBRA_STAGE_SEAL)
    if (atomicOr(receipt[0], 0u) != WRITING) { fail(); return; }
    if (!validBuffers()) { fail(); return; }
    if (!validIdentity()) { fail(); return; }
    for (uint i = 1u; i < 9u; ++i)
        if (receipt[i] != identity[i]) { fail(); return; }
    uvec2 next = uvec2(ticket[3], ticket[4]);
    uint births = 0u;
    for (uint j = 0u; j < range.count; ++j) {
        uint slot = slotAt(j);
        Particle old = activeParticles[slot];
        uint flag = old.seedAlive.y == 0u ? 1u : 0u;
        if (eligible[j] != flag) { fail(); return; }
        if (flag != 0u) {
            if (next.x == 0xffffffffu && next.y == 0x7fffffffu) { fail(); return; }
            ++next.x;
            if (next.x == 0u) ++next.y;
            ++births;
            if (any(notEqual(planned[j], next)) || any(notEqual(candidateIds[slot], next)) ||
                !live(staged[slot])) { fail(); return; }
        } else if (any(notEqual(planned[j], uvec2(0u))) ||
            any(notEqual(candidateIds[slot], activeIds[slot])) ||
            !equalParticle(old, staged[slot])) { fail(); return; }
    }
    if (births != identity[5] || any(notEqual(next, uvec2(identity[3], identity[4])))) { fail(); return; }
    for (uint slot = 0u; slot < range.capacity; ++slot) {
        uint j = slot >= range.start ? slot - range.start : range.capacity - range.start + slot;
        if (j >= range.count && (any(notEqual(candidateIds[slot], activeIds[slot])) ||
            !equalParticle(activeParticles[slot], staged[slot]))) { fail(); return; }
    }
    memoryBarrierBuffer();
    if (atomicCompSwap(receipt[0], WRITING, READY) != WRITING) fail();
#else
#error Select one particle stage pass.
#endif
}
)TOPOLOGY"
