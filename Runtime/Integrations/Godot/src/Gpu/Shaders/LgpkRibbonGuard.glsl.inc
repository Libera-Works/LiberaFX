R"GUARD(
#version 450
layout(local_size_x=1) in;
layout(set=0,binding=0,std430) readonly buffer B0 { uint MeshState[]; };
layout(set=0,binding=1,std430) readonly buffer B1 { uint ParticleReceipt[]; };
layout(set=0,binding=2,std430) readonly buffer B2 { uint ParticleSelector[]; };
layout(set=0,binding=3,std430) readonly buffer B3 { uint PreviousGuard[]; };
layout(set=0,binding=4,std430) readonly buffer B4 { uint PreviousReceipt[]; };
layout(set=0,binding=5,std430) buffer B5 { uint Guard[]; };
layout(set=0,binding=6,std430) readonly buffer B6 { uint PreviousMeshState[]; };
layout(push_constant,std430) uniform Input { uvec4 expectedScopeNonce; uvec4 counts; uvec4 modes; } data;
#define ExpectedScopeNonce data.expectedScopeNonce
#define Capacity data.counts.x
#define ExpectedSelector data.counts.y
#define Bootstrap data.counts.z
#define Planes data.counts.w
#define Profile data.modes.x
#define TrailPoints data.modes.y
bool indirect() { return Planes==2u || Profile!=0u || TrailPoints!=0u; }
bool ribbonCount(uint edges,uint vertices) {
    return edges<=(TrailPoints!=0u?Capacity*(TrailPoints-1u):Capacity-1u) &&
        vertices>=edges*6u*Planes && vertices<=edges*6u*Planes*(Profile!=0u?16u:1u) &&
        vertices%(6u*Planes)==0u;
}
uint target(uint source) { return (((source>>1u)+1u)<<1u)|((source&1u)^1u); }
void rejectGuard() { atomicOr(Guard[0],2u); }
void main() {
    if ((Planes!=1u && Planes!=2u) || Profile>1u ||
        (TrailPoints!=0u && (TrailPoints<2u || TrailPoints>8u || Capacity>64u)) ||
        uint(Guard.length())!=(indirect()?12u:8u)) return;
    if (Guard[0]==1u) return;
    if (atomicCompSwap(Guard[0],0u,4u)!=0u) { rejectGuard(); return; }
    if (any(notEqual(gl_WorkGroupID,uvec3(0))) || Capacity==0u || Capacity>256u || Bootstrap>1u ||
        (ExpectedScopeNonce.x|ExpectedScopeNonce.y)==0u || ExpectedScopeNonce.y>0x7fffffffu ||
        (ExpectedScopeNonce.z|ExpectedScopeNonce.w)==0u || ExpectedScopeNonce.w>0x7fffffffu ||
        MeshState.length()!=20 || ParticleReceipt.length()!=9 || ParticleSelector.length()!=1 ||
        uint(PreviousGuard.length())!=(indirect()?12u:8u) || PreviousReceipt.length()!=9 ||
        PreviousMeshState.length()!=20) { rejectGuard(); return; }
    if (MeshState[0]!=1u || ParticleReceipt[0]!=1u ||
        ParticleReceipt[1]!=ExpectedScopeNonce.x || ParticleReceipt[2]!=ExpectedScopeNonce.y ||
        ParticleReceipt[7]!=ExpectedScopeNonce.z || ParticleReceipt[8]!=ExpectedScopeNonce.w ||
        ParticleReceipt[4]>0x7fffffffu || ParticleReceipt[5]>Capacity ||
        (ParticleReceipt[6]>>1u)==0u || (ParticleReceipt[6]>>1u)==0x7fffffffu ||
        target(ParticleReceipt[6])!=ExpectedSelector || ParticleSelector[0]!=ExpectedSelector ||
        MeshState[10]!=ExpectedSelector || MeshState[11]>Capacity ||
        MeshState[12]!=ParticleReceipt[3] || MeshState[13]!=ParticleReceipt[4] ||
        ((MeshState[11]==0u)!=((MeshState[12]|MeshState[13])==0u)) ||
        !ribbonCount(MeshState[14],MeshState[15]) ||
        MeshState[16]!=(TrailPoints!=0u?2u:1u) || MeshState[17]!=Capacity ||
        MeshState[18]!=Planes-1u || MeshState[19]!=(Profile|(TrailPoints<<8u)))
    { rejectGuard(); return; }
    for (uint j=0u;j<9u;++j) if (MeshState[1u+j]!=ParticleReceipt[j]) { rejectGuard(); return; }
    if (Bootstrap!=0u) {
        if (ParticleReceipt[6]!=2u) { rejectGuard(); return; }
    } else {
        for (uint j=0u;j<9u;++j)
            if (PreviousMeshState[1u+j]!=PreviousReceipt[j]) { rejectGuard(); return; }
        if (indirect() && (PreviousMeshState[0]!=1u || PreviousMeshState[10]!=ParticleReceipt[6] ||
            !ribbonCount(PreviousMeshState[14],PreviousMeshState[15]) ||
            PreviousMeshState[16]!=(TrailPoints!=0u?2u:1u) || PreviousMeshState[17]!=Capacity ||
            PreviousMeshState[18]!=Planes-1u || PreviousMeshState[19]!=(Profile|(TrailPoints<<8u)) ||
            PreviousGuard[8]!=PreviousMeshState[15] || PreviousGuard[9]!=1u ||
            PreviousGuard[10]!=0u || PreviousGuard[11]!=0u)) { rejectGuard(); return; }
        if (PreviousGuard[0]!=1u || PreviousReceipt[0]!=1u ||
            PreviousGuard[1]!=ExpectedScopeNonce.x || PreviousGuard[2]!=ExpectedScopeNonce.y ||
            PreviousGuard[3]!=ParticleReceipt[6] || target(PreviousReceipt[6])!=ParticleReceipt[6] ||
            PreviousReceipt[1]!=PreviousGuard[1] || PreviousReceipt[2]!=PreviousGuard[2] ||
            PreviousGuard[4]!=PreviousReceipt[7] || PreviousGuard[5]!=PreviousReceipt[8] ||
            (PreviousGuard[4]==ExpectedScopeNonce.z && PreviousGuard[5]==ExpectedScopeNonce.w) ||
            PreviousGuard[6]!=Planes || PreviousGuard[7]!=Capacity) { rejectGuard(); return; }
    }
    Guard[1]=ExpectedScopeNonce.x; Guard[2]=ExpectedScopeNonce.y; Guard[3]=ExpectedSelector;
    Guard[4]=ExpectedScopeNonce.z; Guard[5]=ExpectedScopeNonce.w; Guard[6]=Planes; Guard[7]=Capacity;
    if (indirect()) { Guard[8]=MeshState[15]; Guard[9]=1u; Guard[10]=0u; Guard[11]=0u; }
    memoryBarrierBuffer();
    if (atomicCompSwap(Guard[0],4u,1u)!=4u) {
        if (indirect()) Guard[8]=0u;
        rejectGuard();
    }
}
)GUARD"
