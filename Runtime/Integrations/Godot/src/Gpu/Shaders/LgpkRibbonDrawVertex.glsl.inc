R"VERT(
#version 450
layout(set=0,binding=0,std430) readonly buffer B0 { vec4 RibbonVertices[]; };
layout(set=0,binding=1,std430) readonly buffer B1 { uint MeshState[]; };
layout(set=0,binding=2,std430) readonly buffer B2 { uint ParticleReceipt[]; };
layout(set=0,binding=3,std430) readonly buffer B3 { uint ParticleSelector[]; };
layout(set=0,binding=4,std430) readonly buffer B4 { uint Guard[]; };
layout(push_constant,std430) uniform Input { mat4 projection; uvec4 scopeNonce; uvec4 counts; uvec4 modes; } data;
layout(location=0) out vec4 color;
layout(location=1) flat out uint valid;
layout(location=2) out vec2 uv;
void main() {
    gl_Position=vec4(0,0,0,1); color=vec4(0); valid=0u; uv=vec2(0);
    uint planes=data.counts.z,profile=data.modes.x,points=data.modes.y;
    bool indirect=planes==2u || profile!=0u || points!=0u;
    if ((planes!=1u && planes!=2u) || profile>1u || (points!=0u &&
        (points<2u || points>8u || data.counts.y>64u))) return;
    if(uint(Guard.length())!=(indirect?12u:8u) || MeshState.length()!=20 || ParticleReceipt.length()!=9 ||
       ParticleSelector.length()!=1) return;
    uint capacity=data.counts.y,selector=data.counts.x;
    if((data.scopeNonce.x|data.scopeNonce.y)==0u || data.scopeNonce.y>0x7fffffffu ||
       (data.scopeNonce.z|data.scopeNonce.w)==0u || data.scopeNonce.w>0x7fffffffu) return;
    if(Guard[0]!=1u || Guard[1]!=data.scopeNonce.x || Guard[2]!=data.scopeNonce.y ||
       Guard[3]!=selector || Guard[4]!=data.scopeNonce.z || Guard[5]!=data.scopeNonce.w ||
       Guard[6]!=planes || Guard[7]!=capacity) return;
    if(MeshState[0]!=1u || ParticleReceipt[0]!=1u || ParticleSelector[0]!=Guard[3] ||
       MeshState[10]!=Guard[3] || capacity==0u || capacity>256u ||
       MeshState[14]>(points!=0u?capacity*(points-1u):capacity-1u) ||
       MeshState[15]<MeshState[14]*6u*planes || MeshState[15]>MeshState[14]*6u*planes*(profile!=0u?16u:1u) ||
       MeshState[15]%(6u*planes)!=0u || MeshState[16]!=(points!=0u?2u:1u) ||
       MeshState[17]!=capacity || MeshState[18]!=planes-1u || MeshState[19]!=(profile|(points<<8u)) ||
       MeshState[11]>capacity || MeshState[12]!=ParticleReceipt[3] || MeshState[13]!=ParticleReceipt[4] ||
       ((MeshState[11]==0u)!=((MeshState[12]|MeshState[13])==0u)) ||
       ParticleReceipt[4]>0x7fffffffu || ParticleReceipt[5]>capacity ||
       (ParticleReceipt[6]>>1u)==0u || (ParticleReceipt[6]>>1u)==0x7fffffffu ||
       selector!=((((ParticleReceipt[6]>>1u)+1u)<<1u)|((ParticleReceipt[6]&1u)^1u)) ||
       ParticleReceipt[1]!=Guard[1] || ParticleReceipt[2]!=Guard[2] ||
       ParticleReceipt[7]!=Guard[4] || ParticleReceipt[8]!=Guard[5]) return;
    for(uint j=0u;j<9u;++j) if(MeshState[1u+j]!=ParticleReceipt[j]) return;
    if(indirect && (Guard[8]!=MeshState[15] || Guard[9]!=1u || Guard[10]!=0u || Guard[11]!=0u)) return;
    uint id=uint(gl_VertexIndex);
    if(uint(RibbonVertices.length())!=capacity*(points!=0u?points-1u:1u)*18u*planes*(profile!=0u?16u:1u) ||
        id>=MeshState[15]) return;
    vec4 vertex=RibbonVertices[id*3u],rgba=RibbonVertices[id*3u+1u],extra=RibbonVertices[id*3u+2u];
    if(any(isnan(vertex)) || any(isinf(vertex)) || any(isnan(rgba)) || any(isinf(rgba)) ||
       any(isnan(extra)) || any(isinf(extra)) || vertex.w<0 || vertex.w>1 ||
       (extra.x!=0 && extra.x!=1)) return;
    vec4 projected=data.projection*vec4(vertex.xyz,1);
    if(any(isnan(projected)) || any(isinf(projected))) return;
    gl_Position=projected; color=rgba; valid=1u;
    uv=vec2(vertex.w,extra.x);
}
)VERT"
