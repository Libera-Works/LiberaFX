R"RIBBON(
#version 450
// PRIVATE policy 1, same ordered/death/fixed-up/stretch rules as HLSL.
layout(local_size_x=1) in;
struct RibbonParticle { vec4 positionAge,velocityLifetime,color,sizeRotation; uvec4 seedAlive; };
layout(set=0,binding=0,std430) readonly buffer B0 { RibbonParticle SourceParticles[]; };
layout(set=0,binding=1,std430) readonly buffer B1 { RibbonParticle Particles[]; };
layout(set=0,binding=2,std430) readonly buffer B2 { uvec2 SourceIds[]; };
layout(set=0,binding=3,std430) readonly buffer B3 { uvec2 Ids[]; };
layout(set=0,binding=4,std430) readonly buffer B4 { uint Births[]; };
layout(set=0,binding=5,std430) readonly buffer B5 { uint ParticleReceipt[]; };
layout(set=0,binding=6,std430) readonly buffer B6 { uint ParticleSelector[]; };
layout(set=0,binding=7,std430) readonly buffer B7 { uint PreviousReceipt[]; };
layout(set=0,binding=8,std430) readonly buffer B8 { uvec4 PreviousLinks[]; };
layout(set=0,binding=9,std430) readonly buffer B9 { uint PreviousState[]; };
layout(set=0,binding=10,std430) buffer B10 { uvec4 Links[]; };
layout(set=0,binding=11,std430) buffer B11 { vec4 Metrics[]; };
layout(set=0,binding=12,std430) buffer B12 { vec4 Vertices[]; };
layout(set=0,binding=13,std430) buffer B13 { uint State[]; };
layout(set=0,binding=14,std430) readonly buffer B14 { vec4 WidthKeys[]; };
layout(push_constant,std430) uniform Input { uvec4 counts; uvec4 modes; vec4 scalar; vec4 wave; } inputData;
#define Capacity inputData.counts.x
#define Start inputData.counts.y
#define Count inputData.counts.z
#define Bootstrap inputData.counts.w
#define Planes inputData.modes.x
#define Profile inputData.modes.y
#define WidthKeyCount inputData.modes.w
#define WidthScale inputData.scalar.x
#define WidthTime inputData.scalar.y
#define WidthWaveEnabled uint(inputData.scalar.w)
#define WidthWave inputData.wave
bool eq2(uvec2 a,uvec2 b) { return all(equal(a,b)); }
bool lessId(uvec2 a,uvec2 b) { return a.y<b.y || (a.y==b.y && a.x<b.x); }
bool finite4(vec4 a) { return !any(isnan(a)) && !any(isinf(a)); }
// LIBRA_WIDTH_EVALUATION
void failRibbon() { atomicOr(State[0],2u); }
uint selected(uint parent) { return (((parent>>1u)+1u)<<1u)|((parent&1u)^1u); }
vec3 unitVector(vec3 a) { float n=length(a); return n<=1e-12 ? vec3(0) : a/n; }
bool shapes() {
    return State.length()==20 && uint(SourceParticles.length())==Capacity && uint(Particles.length())==Capacity &&
        uint(Ids.length())==Capacity && uint(SourceIds.length())==(Bootstrap!=0u?1u:Capacity) &&
        uint(Births.length())==Capacity && ParticleReceipt.length()==9 && PreviousReceipt.length()==9 &&
        ParticleSelector.length()==1 && uint(PreviousLinks.length())==(Bootstrap!=0u?1u:Capacity) &&
        PreviousState.length()==20 && uint(Links.length())==Capacity &&
        uint(Metrics.length())==Capacity*(Planes+Profile) &&
        uint(Vertices.length())==Capacity*18u*Planes*(Profile!=0u?16u:1u);
}
void writeVertex(uint index,uint slot,float signValue,float v,uint plane) {
    vec4 metric=Metrics[slot];
    vec3 side=Metrics[plane*Capacity+slot].xyz;
    vec3 p=Particles[slot].positionAge.xyz+side*(Particles[slot].sizeRotation.x*0.5*signValue);
    Vertices[index*3u]=vec4(p,metric.w);
    Vertices[index*3u+1u]=Particles[slot].color;
    Vertices[index*3u+2u]=vec4(v,0,0,0);
}
vec3 widthSide(vec3 tangent) {
    vec3 side=unitVector(cross(tangent,vec3(0,1,0)));
    if (length(side)<=1e-12) {
        vec3 a=abs(tangent);
        vec3 axis=a.x<=a.y && a.x<=a.z?vec3(1,0,0):a.y<=a.z?vec3(0,1,0):vec3(0,0,1);
        side=unitVector(cross(tangent,axis));
    }
    return side;
}
struct WidthPoint { vec3 center,side,secondary; vec4 color; float width,u; };
bool widthPoint(uint a,uint b,uint j,uint pieces,vec3 side,vec3 secondary,out WidthPoint p) {
    float t=float(j)/float(pieces);
    p.center=j==0u?Particles[a].positionAge.xyz:j==pieces?Particles[b].positionAge.xyz:
        Particles[a].positionAge.xyz+(Particles[b].positionAge.xyz-Particles[a].positionAge.xyz)*t;
    p.color=j==0u?Particles[a].color:j==pieces?Particles[b].color:
        Particles[a].color+(Particles[b].color-Particles[a].color)*t;
    vec4 arcA=Metrics[Planes*Capacity+a],arcB=Metrics[Planes*Capacity+b];
    p.u=j==0u?Metrics[a].w:j==pieces?Metrics[b].w:(arcA.x+arcB.z*t)/arcB.y;
    float baseWidth=j==0u?Particles[a].sizeRotation.x:j==pieces?Particles[b].sizeRotation.x:
        mix(Particles[a].sizeRotation.x,Particles[b].sizeRotation.x,t);
    p.side=j==0u?Metrics[a].xyz:j==pieces?Metrics[b].xyz:side;
    p.secondary=Planes==2u?(j==0u?Metrics[Capacity+a].xyz:j==pieces?Metrics[Capacity+b].xyz:secondary):vec3(0);
    if (!profiledWidth(baseWidth,p.u,p.width) || !finite4(p.color) || !finite4(vec4(p.center,p.u)) ||
        p.u<0 || p.u>1 || !finite4(vec4(p.side,0)) ||
        !finite4(vec4(p.center+p.side*(p.width*.5),0)) ||
        !finite4(vec4(p.center-p.side*(p.width*.5),0))) return false;
    return Planes==1u || (finite4(vec4(p.secondary,0)) &&
        finite4(vec4(p.center+p.secondary*(p.width*.5),0)) &&
        finite4(vec4(p.center-p.secondary*(p.width*.5),0)));
}
void writeWidthVertex(uint index,WidthPoint p,float signValue,float v,uint plane) {
    vec3 side=plane==0u?p.side:p.secondary;
    Vertices[index*3u]=vec4(p.center+side*(p.width*.5*signValue),p.u);
    Vertices[index*3u+1u]=p.color; Vertices[index*3u+2u]=vec4(v,0,0,0);
}
void main() {
    if (State.length()!=20) return;
    if (State[0]==1u) return;
    if (any(notEqual(gl_WorkGroupID,uvec3(0))) || Capacity==0u || Capacity>256u ||
        Start>=Capacity || Count>Capacity || Bootstrap>1u || (Planes!=1u && Planes!=2u) ||
        !validWidthInput() || !shapes()) { failRibbon(); return; }
    if (atomicCompSwap(State[0],0u,4u)!=0u) { failRibbon(); return; }
    if (ParticleReceipt[0]!=1u || ParticleReceipt[2]>0x7fffffffu ||
        (ParticleReceipt[1]|ParticleReceipt[2])==0u || ParticleReceipt[4]>0x7fffffffu ||
        ParticleReceipt[8]>0x7fffffffu || (ParticleReceipt[7]|ParticleReceipt[8])==0u ||
        (ParticleReceipt[6]>>1u)==0u || (ParticleReceipt[6]>>1u)==0x7fffffffu ||
        ParticleSelector[0]!=selected(ParticleReceipt[6])) { failRibbon(); return; }
    uint tail=0u; uvec2 tailId=uvec2(0),last=uvec2(0);
    if (Bootstrap!=0u) {
        if (ParticleReceipt[6]!=2u) { failRibbon(); return; }
    } else {
        if (PreviousState[0]!=1u || PreviousState[10]!=ParticleReceipt[6] ||
            PreviousState[16]!=1u || PreviousState[17]!=Capacity || PreviousState[18]!=Planes-1u || PreviousState[19]!=Profile ||
            PreviousReceipt[0]!=1u || PreviousReceipt[1]!=ParticleReceipt[1] ||
            PreviousReceipt[2]!=ParticleReceipt[2] || selected(PreviousReceipt[6])!=ParticleReceipt[6] ||
            eq2(uvec2(PreviousReceipt[7],PreviousReceipt[8]),uvec2(ParticleReceipt[7],ParticleReceipt[8]))) {
            failRibbon(); return;
        }
        for (uint j=0u;j<9u;++j) if (PreviousState[1u+j]!=PreviousReceipt[j]) { failRibbon(); return; }
        tail=PreviousState[11]; tailId=uvec2(PreviousState[12],PreviousState[13]);
        last=uvec2(PreviousReceipt[3],PreviousReceipt[4]);
        if (tail>Capacity || !eq2(tailId,last) || ((tail==0u)!=((last.x|last.y)==0u))) { failRibbon(); return; }
        if (tail!=0u) if (!eq2(SourceIds[tail-1u],tailId)) { failRibbon(); return; }
    }
    bool tailAvailable=false;
    if (tail!=0u) tailAvailable=SourceParticles[tail-1u].seedAlive.y==1u;
    uint sourceEdges=0u;
    for (uint i=0u;i<Capacity;++i) {
        uint before=SourceParticles[i].seedAlive.y,alive=Particles[i].seedAlive.y;
        uint expected=before==0u && (i+Capacity-Start)%Capacity<Count ? 1u : 0u;
        uvec2 inherited=uvec2(0); uvec4 link=uvec4(0);
        if (Bootstrap==0u) { inherited=SourceIds[i]; link=PreviousLinks[i]; }
        if (before>1u || alive>1u || (Bootstrap!=0u && before!=0u) || Births[i]!=expected ||
            (expected==0u && !eq2(Ids[i],inherited)) || (alive!=0u && (Ids[i].x|Ids[i].y)==0u) ||
            (before==0u && expected==0u && alive!=0u) || link.x>Capacity || link.w>Capacity) { failRibbon(); return; }
        if (before==0u && any(notEqual(link,uvec4(0)))) { failRibbon(); return; }
        if (link.x==0u && (link.y|link.z)!=0u) { failRibbon(); return; }
        if (link.x!=0u) {
            uint p=link.x-1u;
            if (SourceParticles[p].seedAlive.y!=1u || !eq2(SourceIds[p],link.yz) ||
                !lessId(link.yz,inherited) || PreviousLinks[p].w!=i+1u) { failRibbon(); return; }
            ++sourceEdges;
        }
        if (link.w!=0u) {
            uint child=link.w-1u;
            if (SourceParticles[child].seedAlive.y!=1u || PreviousLinks[child].x!=i+1u ||
                !eq2(PreviousLinks[child].yz,inherited)) { failRibbon(); return; }
        }
        Links[i]=uvec4(link.xyz,0u);
    }
    if (Bootstrap==0u)
        if (sourceEdges!=PreviousState[14] || PreviousState[15]<sourceEdges*6u*Planes ||
            PreviousState[15]>sourceEdges*6u*Planes*(Profile!=0u?16u:1u) ||
            PreviousState[15]%(6u*Planes)!=0u) { failRibbon(); return; }
    uint births=0u;
    for (uint offset=0u;offset<Count;++offset) {
        uint i=(Start+offset)%Capacity;
        if (Births[i]==0u) continue;
        if (last.x==0xffffffffu && last.y==0x7fffffffu) { failRibbon(); return; }
        ++last.x; if (last.x==0u) ++last.y;
        if (!eq2(Ids[i],last)) { failRibbon(); return; }
        Links[i]=tailAvailable ? uvec4(tail,tailId,0u) : uvec4(0);
        tail=i+1u; tailId=last; tailAvailable=true; ++births;
    }
    if (births!=ParticleReceipt[5] || !eq2(last,uvec2(ParticleReceipt[3],ParticleReceipt[4]))) { failRibbon(); return; }
    for (uint i=0u;i<Capacity;++i) {
        uvec4 link=Links[i];
        if (Particles[i].seedAlive.y==0u) { Links[i]=uvec4(0); continue; }
        if (!finite4(Particles[i].positionAge) || !finite4(Particles[i].color) ||
            !finite4(Particles[i].sizeRotation) || Particles[i].sizeRotation.x<0) { failRibbon(); return; }
        if (link.x!=0u && Particles[link.x-1u].seedAlive.y==0u) link=uvec4(0);
        Links[i]=link;
    }
    uint edges=0u;
    for (uint i=0u;i<Capacity;++i) {
        uvec4 link=Links[i]; if (link.x==0u) continue;
        uint p=link.x-1u;
        if (!eq2(Ids[p],link.yz) || !lessId(link.yz,Ids[i]) || Links[p].w!=0u ||
            !(length(Particles[i].positionAge.xyz-Particles[p].positionAge.xyz)>1e-6)) { failRibbon(); return; }
        uvec4 parent=Links[p]; parent.w=i+1u; Links[p]=parent; ++edges;
    }
    for (uint i=0u;i<Capacity;++i) {
        uvec4 link=Links[i]; vec3 p=Particles[i].positionAge.xyz;
        if (Particles[i].seedAlive.y==0u || (link.x|link.w)==0u) continue;
        uint before=link.x==0u?i:link.x-1u,after=link.w==0u?i:link.w-1u;
        vec3 direction=after!=i ? Particles[after].positionAge.xyz-p : p-Particles[before].positionAge.xyz;
        if (before!=i && after!=i) {
            vec3 smooth=Particles[after].positionAge.xyz-Particles[before].positionAge.xyz;
            if (length(smooth)>1e-12) direction=smooth;
        }
        vec3 tangent=unitVector(direction),side=unitVector(cross(tangent,vec3(0,1,0)));
        if (length(side)<=1e-12) {
            vec3 a=abs(tangent);
            vec3 axis=a.x<=a.y && a.x<=a.z ? vec3(1,0,0) : a.y<=a.z ? vec3(0,1,0) : vec3(0,0,1);
            side=unitVector(cross(tangent,axis));
        }
        vec4 metric=vec4(side,0);
        if (!finite4(metric) ||
            !finite4(vec4(p+side*(Particles[i].sizeRotation.x*0.5),0)) ||
            !finite4(vec4(p-side*(Particles[i].sizeRotation.x*0.5),0))) { failRibbon(); return; }
        Metrics[i]=metric;
        if (Planes==2u) {
            vec3 secondary=unitVector(cross(tangent,side));
            if (!finite4(vec4(secondary,0)) ||
                !finite4(vec4(p+secondary*(Particles[i].sizeRotation.x*.5),0)) ||
                !finite4(vec4(p-secondary*(Particles[i].sizeRotation.x*.5),0))) { failRibbon(); return; }
            Metrics[Capacity+i]=vec4(secondary,0);
        }
    }
    // Each validated component is walked twice, not once per point.
    // Metrics.w remains unpublished prefix scratch until the State CAS.
    for (uint root=0u;root<Capacity;++root) {
        if (Links[root].x!=0u || Links[root].w==0u) continue;
        uint cursor=root,steps=0u;
        float total=0;
        for (;;) {
            vec4 metric=Metrics[cursor]; metric.w=total; Metrics[cursor]=metric;
            if (Profile!=0u) {
                uint parent=Links[cursor].x;
                float incoming=parent==0u?0:length(Particles[cursor].positionAge.xyz-Particles[parent-1u].positionAge.xyz);
                Metrics[Planes*Capacity+cursor]=vec4(total,0,incoming,0);
            }
            uint next=Links[cursor].w;
            if (next==0u) break;
            uint child=next-1u;
            total+=length(Particles[child].positionAge.xyz-Particles[cursor].positionAge.xyz);
            cursor=child;
            if (++steps>=Capacity) { failRibbon(); return; }
        }
        if (!(total>1e-6) || isnan(total) || isinf(total)) { failRibbon(); return; }
        cursor=root; steps=0u;
        for (;;) {
            vec4 metric=Metrics[cursor]; metric.w/=total;
            if (!finite4(metric)) { failRibbon(); return; }
            Metrics[cursor]=metric;
            if (Profile!=0u) {
                vec4 arc=Metrics[Planes*Capacity+cursor]; arc.y=total; Metrics[Planes*Capacity+cursor]=arc;
            }
            uint next=Links[cursor].w;
            if (next==0u) break;
            cursor=next-1u;
            if (++steps>=Capacity) { failRibbon(); return; }
        }
    }
    uint vertex=0u;
    for (uint i=0u;i<Capacity;++i) {
        if (Links[i].x==0u) continue;
        uint p=Links[i].x-1u;
        if (Profile==0u) {
            for (uint plane=0u;plane<Planes;++plane) {
                writeVertex(vertex++,p,-1,0,plane); writeVertex(vertex++,p,1,1,plane); writeVertex(vertex++,i,-1,0,plane);
                writeVertex(vertex++,i,-1,0,plane); writeVertex(vertex++,p,1,1,plane); writeVertex(vertex++,i,1,1,plane);
            }
        } else {
            vec4 arc=Metrics[Planes*Capacity+i]; float ratio=arc.z/arc.y;
            if (!finite1(ratio) || ratio<=0 || ratio>1) { failRibbon(); return; }
            uint pieces=uint(max(1.0,ceil(ratio*16)));
            if (pieces>16u || vertex+pieces*6u*Planes>Capacity*6u*Planes*16u) { failRibbon(); return; }
            vec3 tangent=unitVector(Particles[i].positionAge.xyz-Particles[p].positionAge.xyz);
            vec3 side=widthSide(tangent),secondary=unitVector(cross(tangent,side));
            WidthPoint a,b;
            if (!widthPoint(p,i,0u,pieces,side,secondary,a)) { failRibbon(); return; }
            for (uint j=1u;j<=pieces;++j) {
                if (!widthPoint(p,i,j,pieces,side,secondary,b) || !(length(b.center-a.center)>1e-6) ||
                    !(b.u>a.u)) { failRibbon(); return; }
                for (uint plane=0u;plane<Planes;++plane) {
                    writeWidthVertex(vertex++,a,-1,0,plane); writeWidthVertex(vertex++,a,1,1,plane); writeWidthVertex(vertex++,b,-1,0,plane);
                    writeWidthVertex(vertex++,b,-1,0,plane); writeWidthVertex(vertex++,a,1,1,plane); writeWidthVertex(vertex++,b,1,1,plane);
                }
                a=b;
            }
        }
    }
    for (uint j=0u;j<9u;++j) State[1u+j]=ParticleReceipt[j];
    State[10]=ParticleSelector[0]; State[11]=tail; State[12]=tailId.x; State[13]=tailId.y;
    State[14]=edges; State[15]=vertex; State[16]=1u; State[17]=Capacity; State[18]=Planes-1u; State[19]=Profile;
    memoryBarrierBuffer();
    if (atomicCompSwap(State[0],4u,1u)!=4u) failRibbon();
}
)RIBBON"
