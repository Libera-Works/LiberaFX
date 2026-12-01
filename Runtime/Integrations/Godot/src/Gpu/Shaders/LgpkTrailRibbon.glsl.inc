R"TRAIL(
#version 450
// PRIVATE actual per-particle position history. Never inter-particle Chain links.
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
layout(set=0,binding=8,std430) readonly buffer B8 { uvec4 PreviousTrailMeta[]; };
layout(set=0,binding=9,std430) readonly buffer B9 { uint PreviousState[]; };
layout(set=0,binding=10,std430) buffer B10 { uvec4 TrailMeta[]; };
layout(set=0,binding=11,std430) buffer B11 { vec4 TrailSamples[]; };
layout(set=0,binding=12,std430) buffer B12 { vec4 Vertices[]; };
layout(set=0,binding=13,std430) buffer B13 { uint State[]; };
layout(set=0,binding=14,std430) readonly buffer B14 { vec4 PreviousTrailSamples[]; };
layout(set=0,binding=15,std430) readonly buffer B15 { vec4 WidthKeys[]; };
layout(push_constant,std430) uniform Input { uvec4 counts; uvec4 modes; vec4 scalar; vec4 wave; } inputData;
#define Capacity inputData.counts.x
#define Start inputData.counts.y
#define Count inputData.counts.z
#define Bootstrap inputData.counts.w
#define Planes inputData.modes.x
#define Profile inputData.modes.y
#define TrailPoints inputData.modes.z
#define WidthKeyCount inputData.modes.w
#define WidthScale inputData.scalar.x
#define WidthTime inputData.scalar.y
#define TrailMinDistance inputData.scalar.z
#define WidthWaveEnabled uint(inputData.scalar.w)
#define WidthWave inputData.wave
bool finite4(vec4 a) { return !any(isnan(a)) && !any(isinf(a)); }
// LIBRA_WIDTH_EVALUATION
bool eqId(uvec2 a,uvec2 b) { return all(equal(a,b)); }
void failTrail() { atomicOr(State[0],2u); }
uint selected(uint parent) { return (((parent>>1u)+1u)<<1u)|((parent&1u)^1u); }
vec3 unitVector(vec3 a) { float n=length(a); return n<=1e-12?vec3(0):a/n; }
vec3 trailSide(vec3 tangent) {
    vec3 side=unitVector(cross(tangent,vec3(0,1,0)));
    if (length(side)<=1e-12) {
        vec3 a=abs(tangent);
        vec3 axis=a.x<=a.y && a.x<=a.z?vec3(1,0,0):a.y<=a.z?vec3(0,1,0):vec3(0,0,1);
        side=unitVector(cross(tangent,axis));
    }
    return side;
}
bool shapes() {
    return uint(SourceParticles.length())==Capacity && uint(Particles.length())==Capacity &&
        uint(SourceIds.length())==(Bootstrap!=0u?1u:Capacity) && uint(Ids.length())==Capacity &&
        uint(Births.length())==Capacity && ParticleReceipt.length()==9 && PreviousReceipt.length()==9 &&
        ParticleSelector.length()==1 && PreviousState.length()==20 &&
        uint(PreviousTrailMeta.length())==Capacity+1u && uint(TrailMeta.length())==Capacity+1u &&
        uint(PreviousTrailSamples.length())==Capacity*TrailPoints*2u &&
        uint(TrailSamples.length())==Capacity*TrailPoints*2u &&
        uint(Vertices.length())==Capacity*(TrailPoints-1u)*18u*Planes*(Profile!=0u?16u:1u);
}
struct TrailPoint { vec3 center,side,secondary; vec4 color; float width,u; };
bool preparePoint(vec4 a,vec4 b,vec4 ca,vec4 cb,vec3 sa,vec3 sb,vec3 xa,vec3 xb,
    float prefix,float edgeLength,float total,uint j,uint pieces,out TrailPoint p) {
    float t=float(j)/float(pieces);
    vec4 pointWidth=j==0u?a:j==pieces?b:a+(b-a)*t;
    p.center=pointWidth.xyz; p.color=j==0u?ca:j==pieces?cb:ca+(cb-ca)*t;
    p.u=(prefix+edgeLength*t)/total;
    vec3 tangent=unitVector(b.xyz-a.xyz),interior=trailSide(tangent);
    p.side=j==0u?sa:j==pieces?sb:interior;
    p.secondary=j==0u?xa:j==pieces?xb:unitVector(cross(tangent,interior));
    p.width=pointWidth.w;
    if (Profile!=0u && !profiledWidth(pointWidth.w,p.u,p.width)) return false;
    if (!finite4(vec4(p.center,p.u)) || p.u<0 || p.u>1 || !finite4(p.color) ||
        !finite1(p.width) || p.width<0 || !finite4(vec4(p.center+p.side*(p.width*.5),0)) ||
        !finite4(vec4(p.center-p.side*(p.width*.5),0))) return false;
    return Planes==1u || (finite4(vec4(p.center+p.secondary*(p.width*.5),0)) &&
        finite4(vec4(p.center-p.secondary*(p.width*.5),0)));
}
void writePoint(uint index,TrailPoint p,float signValue,float v,uint plane) {
    vec3 side=plane==0u?p.side:p.secondary;
    Vertices[index*3u]=vec4(p.center+side*(p.width*.5*signValue),p.u);
    Vertices[index*3u+1u]=p.color; Vertices[index*3u+2u]=vec4(v,0,0,0);
}
void main() {
    if (State.length()!=20) return;
    if (State[0]==1u) return;
    if (atomicCompSwap(State[0],0u,4u)!=0u) { failTrail(); return; }
    if (any(notEqual(gl_WorkGroupID,uvec3(0))) || Capacity==0u || Capacity>64u ||
        TrailPoints<2u || TrailPoints>8u || (Planes!=1u && Planes!=2u) ||
        Start>=Capacity || Count>Capacity || Bootstrap>1u || !finite1(TrailMinDistance) ||
        TrailMinDistance<.0001 || TrailMinDistance>10000 || !finite1(WidthTime) || WidthTime<0 ||
        !validWidthInput() || !shapes()) { failTrail(); return; }
    if (ParticleReceipt[0]!=1u || (ParticleReceipt[1]|ParticleReceipt[2])==0u ||
        ParticleReceipt[2]>0x7fffffffu || ParticleReceipt[4]>0x7fffffffu ||
        (ParticleReceipt[7]|ParticleReceipt[8])==0u || ParticleReceipt[8]>0x7fffffffu ||
        (ParticleReceipt[6]>>1u)==0u || (ParticleReceipt[6]>>1u)==0x7fffffffu ||
        ParticleReceipt[5]>Capacity || ParticleSelector[0]!=selected(ParticleReceipt[6])) { failTrail(); return; }
    uint signature=Profile|(TrailPoints<<8u),tail=0u; uvec2 last=uvec2(0);
    if (Bootstrap!=0u) {
        if (ParticleReceipt[6]!=2u) { failTrail(); return; }
    } else {
        if (PreviousState[0]!=1u || PreviousState[10]!=ParticleReceipt[6] || PreviousState[16]!=2u ||
            PreviousState[17]!=Capacity || PreviousState[18]!=Planes-1u || PreviousState[19]!=signature ||
            PreviousReceipt[0]!=1u || PreviousReceipt[1]!=ParticleReceipt[1] ||
            PreviousReceipt[2]!=ParticleReceipt[2] || selected(PreviousReceipt[6])!=ParticleReceipt[6] ||
            eqId(uvec2(PreviousReceipt[7],PreviousReceipt[8]),uvec2(ParticleReceipt[7],ParticleReceipt[8])) ||
            PreviousState[11]>Capacity || PreviousState[12]!=PreviousReceipt[3] ||
            PreviousState[13]!=PreviousReceipt[4]) { failTrail(); return; }
        for (uint j=0u;j<9u;++j) if (PreviousState[1u+j]!=PreviousReceipt[j]) { failTrail(); return; }
        uvec4 header=PreviousTrailMeta[Capacity]; float previousTime=uintBitsToFloat(header.x);
        if (any(notEqual(header.yzw,uvec3(0))) || !finite1(previousTime) || previousTime<0 || WidthTime<previousTime) { failTrail(); return; }
        last=uvec2(PreviousReceipt[3],PreviousReceipt[4]); tail=PreviousState[11];
        if ((tail==0u)!=((last.x|last.y)==0u)) { failTrail(); return; }
    }
    uint births=0u;
    for (uint offset=0u;offset<Count;++offset) {
        uint i=(Start+offset)%Capacity;
        if (SourceParticles[i].seedAlive.y!=0u) continue;
        if (last.x==0xffffffffu && last.y==0x7fffffffu) { failTrail(); return; }
        ++last.x; if (last.x==0u) ++last.y;
        if (!eqId(Ids[i],last)) { failTrail(); return; }
        tail=i+1u; ++births;
    }
    if (births!=ParticleReceipt[5] || !eqId(last,uvec2(ParticleReceipt[3],ParticleReceipt[4]))) { failTrail(); return; }
    uint vertex=0u,edges=0u;
    for (uint slot=0u;slot<Capacity;++slot) {
        uint aliveBefore=SourceParticles[slot].seedAlive.y,alive=Particles[slot].seedAlive.y;
        uint born=aliveBefore==0u && (slot+Capacity-Start)%Capacity<Count?1u:0u;
        uvec2 inherited=uvec2(0); uvec4 meta=uvec4(0);
        if (Bootstrap==0u) { inherited=SourceIds[slot]; meta=PreviousTrailMeta[slot]; }
        if (aliveBefore>1u || alive>1u || (Bootstrap!=0u && aliveBefore!=0u) || Births[slot]!=born ||
            (born==0u && !eqId(Ids[slot],inherited)) || (aliveBefore==0u && born==0u && alive!=0u) ||
            (alive!=0u && ((Ids[slot].x|Ids[slot].y)==0u || Ids[slot].y>0x7fffffffu)) ||
            (aliveBefore==0u && any(notEqual(meta,uvec4(0)))) ||
            (aliveBefore!=0u && (!eqId(meta.xy,inherited) || meta.z==0u || meta.z>TrailPoints || meta.w!=0u))) { failTrail(); return; }
        vec4 anchors[8],colors[8];
        for (uint j=0u;j<TrailPoints;++j) {
            uint address=(slot*TrailPoints+j)*2u;
            anchors[j]=vec4(0); colors[j]=vec4(0);
            if (aliveBefore!=0u && j<meta.z) { anchors[j]=PreviousTrailSamples[address]; colors[j]=PreviousTrailSamples[address+1u]; }
            if (!finite4(anchors[j]) || anchors[j].w<0 || !finite4(colors[j])) { failTrail(); return; }
        }
        uint anchorCount=aliveBefore!=0u?meta.z:0u;
        vec4 head=vec4(Particles[slot].positionAge.xyz,Particles[slot].sizeRotation.x),headColor=Particles[slot].color;
        float headDistance=0;
        if (alive!=0u) {
            if (!finite4(head) || head.w<0 || !finite4(headColor)) { failTrail(); return; }
            if (born!=0u) { anchors[0]=head; colors[0]=headColor; anchorCount=1u; }
            headDistance=length(head.xyz-anchors[max(anchorCount,1u)-1u].xyz);
            if (!finite1(headDistance)) { failTrail(); return; }
            if (headDistance>=TrailMinDistance) {
                if (anchorCount==TrailPoints) {
                    for (uint j=1u;j<TrailPoints;++j) { anchors[j-1u]=anchors[j]; colors[j-1u]=colors[j]; }
                    --anchorCount;
                }
                anchors[anchorCount]=head; colors[anchorCount]=headColor; ++anchorCount; headDistance=0;
            }
        } else anchorCount=0u;
        TrailMeta[slot]=alive!=0u?uvec4(Ids[slot],anchorCount,0u):uvec4(0);
        for (uint j=0u;j<TrailPoints;++j) {
            uint address=(slot*TrailPoints+j)*2u;
            TrailSamples[address]=j<anchorCount?anchors[j]:vec4(0);
            TrailSamples[address+1u]=j<anchorCount?colors[j]:vec4(0);
        }
        if (alive==0u) continue;
        bool hasHead=headDistance>1e-6; uint first=hasHead && anchorCount==TrailPoints?1u:0u;
        uint count=anchorCount-first+(hasHead?1u:0u); if (count<2u) continue;
        vec4 points[8],rgba[8]; vec3 sides[8],secondary[8]; float prefix[8];
        for (uint j=0u;j<count;++j) {
            bool useHead=(hasHead && j==count-1u) || (!hasHead && j+first==anchorCount-1u);
            uint a=min(first+j,anchorCount-1u);
            points[j]=useHead?head:anchors[a]; rgba[j]=useHead?headColor:colors[a]; prefix[j]=0;
            if (j!=0u) {
                float d=length(points[j].xyz-points[j-1u].xyz);
                if (!(d>1e-6) || !finite1(d)) { failTrail(); return; }
                prefix[j]=prefix[j-1u]+d;
            }
        }
        float total=prefix[count-1u]; if (!finite1(total) || total<=1e-6) { failTrail(); return; }
        for (uint j=0u;j<count;++j) {
            uint before=j==0u?j:j-1u,after=j+1u==count?j:j+1u;
            vec3 direction=after!=j?points[after].xyz-points[j].xyz:points[j].xyz-points[before].xyz;
            vec3 smooth=points[after].xyz-points[before].xyz;
            if (before!=j && after!=j && length(smooth)>1e-12) direction=smooth;
            vec3 tangent=unitVector(direction); sides[j]=trailSide(tangent); secondary[j]=unitVector(cross(tangent,sides[j]));
            if (!finite4(vec4(sides[j],0)) || !finite4(vec4(secondary[j],0))) { failTrail(); return; }
        }
        for (uint edge=0u;edge+1u<count;++edge) {
            float edgeLength=length(points[edge+1u].xyz-points[edge].xyz),ratio=edgeLength/total;
            if (!finite1(ratio) || ratio<=0 || ratio>1) { failTrail(); return; }
            uint pieces=Profile!=0u?uint(max(1.0,ceil(ratio*16))):1u;
            if (pieces>16u || vertex+pieces*6u*Planes>Capacity*(TrailPoints-1u)*6u*Planes*(Profile!=0u?16u:1u)) { failTrail(); return; }
            TrailPoint a,b;
            if (!preparePoint(points[edge],points[edge+1u],rgba[edge],rgba[edge+1u],sides[edge],sides[edge+1u],
                secondary[edge],secondary[edge+1u],prefix[edge],edgeLength,total,0u,pieces,a)) { failTrail(); return; }
            for (uint j=1u;j<=pieces;++j) {
                if (!preparePoint(points[edge],points[edge+1u],rgba[edge],rgba[edge+1u],sides[edge],sides[edge+1u],
                    secondary[edge],secondary[edge+1u],prefix[edge],edgeLength,total,j,pieces,b) ||
                    !(length(b.center-a.center)>1e-6) || (Profile!=0u && !(b.u>a.u))) { failTrail(); return; }
                for (uint plane=0u;plane<Planes;++plane) {
                    writePoint(vertex++,a,-1,0,plane); writePoint(vertex++,a,1,1,plane); writePoint(vertex++,b,-1,0,plane);
                    writePoint(vertex++,b,-1,0,plane); writePoint(vertex++,a,1,1,plane); writePoint(vertex++,b,1,1,plane);
                }
                a=b;
            }
            ++edges;
        }
    }
    TrailMeta[Capacity]=uvec4(floatBitsToUint(WidthTime),0,0,0);
    for (uint j=0u;j<9u;++j) State[1u+j]=ParticleReceipt[j];
    State[10]=ParticleSelector[0]; State[11]=tail; State[12]=last.x; State[13]=last.y;
    State[14]=edges; State[15]=vertex; State[16]=2u; State[17]=Capacity; State[18]=Planes-1u; State[19]=signature;
    memoryBarrierBuffer();
    if (atomicCompSwap(State[0],4u,1u)!=4u) failTrail();
}
)TRAIL"
