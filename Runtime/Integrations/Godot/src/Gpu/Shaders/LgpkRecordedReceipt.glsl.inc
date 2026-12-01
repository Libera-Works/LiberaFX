R"RECEIPT(
#version 450
// Real adapter receipt and descriptor-local target, not a global draw capability.
layout(local_size_x = 1) in;
struct Particle { uvec4 a; uvec4 b; uvec4 c; uvec4 d; uvec4 e; };
layout(set=0,binding=0,std430) readonly buffer Source { Particle sourceParticles[]; };
layout(set=0,binding=1,std430) readonly buffer Candidate { Particle candidateParticles[]; };
layout(set=0,binding=2,std430) readonly buffer SourceIds { uvec2 sourceIds[]; };
layout(set=0,binding=3,std430) readonly buffer SourceState { uint sourceReceipt[]; };
layout(set=0,binding=4,std430) readonly buffer Trace { uvec2 trace[]; };
layout(set=0,binding=5,std430) buffer Ids { uvec2 ids[]; };
layout(set=0,binding=6,std430) buffer Plan { uint plan[]; };
layout(set=0,binding=7,std430) buffer State { uint receipt[]; };
layout(set=0,binding=8,std430) buffer FrameSelector { uint frameSelector[]; };
layout(push_constant,std430) uniform Inputs { uvec4 counts; uvec4 source; uvec4 identity; uvec4 ancestor; } inputData;
#define CAP inputData.counts.x
#define START inputData.counts.y
#define COUNT inputData.counts.z
#define PASSES inputData.counts.w
#define BOOTSTRAP inputData.source.x
#define SELECTOR inputData.source.y
#define PHASE inputData.source.z
#define SCOPE inputData.identity.xy
#define NONCE inputData.identity.zw
bool idLe(uvec2 a, uvec2 b) { return a.y < b.y || (a.y == b.y && a.x <= b.x); }
void failReceipt() { if (PHASE != 2u) atomicOr(receipt[0], 2u); }
void main() {
    if (receipt.length() != 9 || frameSelector.length() != 1) return;
    // Same frozen-descriptor rule as the Unity/UE HLSL implementation.
    if (frameSelector[0] != 0u) return;
    if (any(notEqual(gl_WorkGroupID, uvec3(0u)))) { failReceipt(); return; }
    if (CAP == 0u || CAP > 4096u || START >= CAP || COUNT > CAP || PASSES == 0u ||
        (SCOPE.x | SCOPE.y) == 0u || (NONCE.x | NONCE.y) == 0u ||
        (SELECTOR >> 1u) == 0u || (SELECTOR >> 1u) == 0x7fffffffu ||
        (BOOTSTRAP != 0u && SELECTOR != 2u) ||
        uint(sourceParticles.length()) != CAP || uint(candidateParticles.length()) != CAP ||
        uint(ids.length()) != CAP || uint(plan.length()) != CAP || uint(trace.length()) != CAP + 1u ||
        sourceReceipt.length() != 9 || uint(sourceIds.length()) != (BOOTSTRAP != 0u ? 1u : CAP)) {
        failReceipt(); return;
    }
    // Descriptor-local target only. Never revoke the previously selected draw
    // before the CPU has acknowledged the whole frame. Do not alter the receipt.
    if (PHASE == 2u) {
        if (receipt[0] != 1u || receipt[1] != SCOPE.x || receipt[2] != SCOPE.y ||
            receipt[6] != SELECTOR || receipt[7] != NONCE.x || receipt[8] != NONCE.y) return;
        uint next = (((SELECTOR >> 1u) + 1u) << 1u) | ((SELECTOR & 1u) ^ 1u);
        memoryBarrierBuffer();
        atomicCompSwap(frameSelector[0], 0u, next);
        return;
    }
    if (PHASE == 0u) {
        if (atomicCompSwap(receipt[0], 0u, 4u) != 0u) { failReceipt(); return; }
        uvec2 last = uvec2(0u);
        if (BOOTSTRAP == 0u) {
            uint parent = sourceReceipt[6];
            uint selected = (((parent >> 1u) + 1u) << 1u) | ((parent & 1u) ^ 1u);
            if (sourceReceipt[0] != 1u || any(notEqual(uvec2(sourceReceipt[1], sourceReceipt[2]), SCOPE)) ||
                (parent >> 1u) == 0u || selected != SELECTOR || (sourceReceipt[7] | sourceReceipt[8]) == 0u ||
                any(notEqual(uvec2(sourceReceipt[7],sourceReceipt[8]),inputData.ancestor.xy)) ||
                all(equal(uvec2(sourceReceipt[7],sourceReceipt[8]),NONCE))) {
                failReceipt(); return;
            }
            last = uvec2(sourceReceipt[3], sourceReceipt[4]);
        }
        if (last.y > 0x7fffffffu) { failReceipt(); return; }
        for (uint i=0u; i<CAP; ++i) {
            uint alive = sourceParticles[i].e.y;
            uvec2 id = uvec2(0u);
            if (BOOTSTRAP == 0u) id = sourceIds[i];
            if (alive > 1u || (BOOTSTRAP != 0u && alive != 0u) || !idLe(id,last) ||
                (alive != 0u && (id.x | id.y) == 0u)) { failReceipt(); return; }
            ids[i] = id;
            plan[i] = 0u;
        }
        uint births=0u;
        for (uint j=0u; j<COUNT; ++j) {
            uint i=(START+j)%CAP;
            if (sourceParticles[i].e.y != 0u) continue;
            if (last.x == 0xffffffffu && last.y == 0x7fffffffu) { failReceipt(); return; }
            ++last.x;
            if (last.x == 0u) ++last.y;
            ids[i]=last;
            plan[i]=1u;
            ++births;
        }
        receipt[1]=SCOPE.x; receipt[2]=SCOPE.y;
        receipt[3]=last.x; receipt[4]=last.y; receipt[5]=births;
        receipt[6]=SELECTOR; receipt[7]=NONCE.x; receipt[8]=NONCE.y;
        memoryBarrierBuffer();
        if (atomicCompSwap(receipt[0],4u,8u) != 4u) failReceipt();
        return;
    }
    if (PHASE != 1u || receipt[0] != 8u || receipt[1] != SCOPE.x || receipt[2] != SCOPE.y ||
        receipt[6] != SELECTOR || receipt[7] != NONCE.x || receipt[8] != NONCE.y ||
        any(notEqual(trace[CAP],uvec2(0u)))) { failReceipt(); return; }
    uint births=0u;
    uvec2 last=uvec2(receipt[3],receipt[4]);
    for (uint i=0u; i<CAP; ++i) {
        uint alive=candidateParticles[i].e.y;
        uint expected=((i+CAP-START)%CAP < COUNT && sourceParticles[i].e.y == 0u) ? 1u : 0u;
        uvec2 inherited=uvec2(0u);
        if (BOOTSTRAP == 0u) inherited=sourceIds[i];
        if (plan[i]>1u || trace[i].x != PASSES || trace[i].y != plan[i] ||
            sourceParticles[i].e.y>1u || (BOOTSTRAP != 0u && sourceParticles[i].e.y != 0u) ||
            plan[i] != expected || (plan[i] == 0u && any(notEqual(ids[i],inherited))) ||
            alive>1u || !idLe(ids[i],last) || (alive != 0u && (ids[i].x | ids[i].y)==0u)) {
            failReceipt(); return;
        }
        births+=plan[i]; // Stillborn admissions consume their identity too.
    }
    if (births != receipt[5]) { failReceipt(); return; }
    uvec2 next=uvec2(0u);
    if (BOOTSTRAP == 0u) {
        if (sourceReceipt[0] != 1u) { failReceipt(); return; }
        next=uvec2(sourceReceipt[3],sourceReceipt[4]);
    }
    for (uint j=0u; j<COUNT; ++j) {
        uint i=(START+j)%CAP;
        if (plan[i]==0u) continue;
        if (next.x==0xffffffffu && next.y==0x7fffffffu) { failReceipt(); return; }
        ++next.x;
        if (next.x==0u) ++next.y;
        if (any(notEqual(ids[i],next))) { failReceipt(); return; }
    }
    if (any(notEqual(next,last))) { failReceipt(); return; }
    memoryBarrierBuffer();
    if (atomicCompSwap(receipt[0],8u,1u) != 8u) failReceipt();
}
)RECEIPT"
