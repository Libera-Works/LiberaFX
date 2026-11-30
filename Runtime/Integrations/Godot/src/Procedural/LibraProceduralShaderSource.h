// AUTO-GENERATED from Runtime/Shared/Shaders/Procedural/LibraProcedural.compute - DO NOT EDIT.
#pragma once
namespace liberafx::godot_adapter::procedural_shader {
inline constexpr auto source = R"PFXGLSL(
#version 450
struct PixelOperation { uint kind, inputA, inputB, seed; vec4 p, q, r; };
layout(set=0,binding=0,std430) readonly buffer Operations { PixelOperation _Operations[]; };
layout(set=0,binding=1,rgba16f) uniform writeonly image2D _Output;
layout(set=0,binding=2) uniform sampler2D _Texture0;
layout(set=0,binding=3) uniform sampler2D _Texture1;
layout(set=0,binding=4) uniform sampler2D _Texture2;
layout(set=0,binding=5) uniform sampler2D _Texture3;
layout(push_constant,std430) uniform Parameters { uint count, outputRegister, resolution; float time; } pc;
#define _OperationCount pc.count
#define _OutputRegister pc.outputRegister
#define _Resolution pc.resolution
#define _LocalTime pc.time
float saturate(float x) { return clamp(x,0.0,1.0); }
vec4 saturate(vec4 x) { return clamp(x,vec4(0),vec4(1)); }
uint phash(ivec2 p, uint seed)
{
    uint h = (uint(p.x) & 4095u) * 0x8da6b343u ^ (uint(p.y) & 4095u) * 0xd8163841u ^ seed * 0x9e3779b9u;
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu;
    return h ^ (h >> 16);
}
bool pfinite(vec4 value)
{
    uvec4 bits=floatBitsToUint(value);
    return (bits.x & 0x7f800000u)!=0x7f800000u && (bits.y & 0x7f800000u)!=0x7f800000u &&
        (bits.z & 0x7f800000u)!=0x7f800000u && (bits.w & 0x7f800000u)!=0x7f800000u;
}
float punit(uint h) { return float(h >> 8) / 16777215.0; }
vec2 pfade(vec2 t) { return t*t*t*(t*(t*6.0-15.0)+10.0); }
float pvalue(vec2 p, uint seed)
{
    p = p - floor(p / 4096.0) * 4096.0;
    ivec2 i = ivec2(floor(p)); vec2 f = pfade(fract(p));
    return mix(mix(punit(phash(i,seed)),punit(phash(i+ivec2(1,0),seed)),f.x),
        mix(punit(phash(i+ivec2(0,1),seed)),punit(phash(i+ivec2(1,1),seed)),f.x),f.y);
}
vec2 pgradient(uint h)
{
    switch(h & 7u)
    {
    case 0: return vec2(1,0); case 1: return vec2(-1,0); case 2: return vec2(0,1); case 3: return vec2(0,-1);
    case 4: return vec2(.70710678118,.70710678118); case 5: return vec2(-.70710678118,.70710678118);
    case 6: return vec2(.70710678118,-.70710678118); default: return vec2(-.70710678118,-.70710678118);
    }
}
float pgrad(vec2 p, uint seed)
{
    p = p - floor(p / 4096.0) * 4096.0;
    ivec2 i = ivec2(floor(p)); vec2 f=fract(p), t=pfade(f);
    return saturate(.5+.70710678118*mix(
        mix(dot(pgradient(phash(i,seed)),f),dot(pgradient(phash(i+ivec2(1,0),seed)),f-vec2(1,0)),t.x),
        mix(dot(pgradient(phash(i+ivec2(0,1),seed)),f-vec2(0,1)),dot(pgradient(phash(i+ivec2(1,1),seed)),f-1.0),t.x),t.y));
}
float pcell(vec2 p, uint seed, bool edge)
{
    p = p - floor(p / 4096.0) * 4096.0;
    ivec2 i=ivec2(floor(p)); float nearest=16.0,second=16.0;
     for(int y=-1;y<=1;++y)
    {
         for(int x=-1;x<=1;++x)
        {
            ivec2 cell=i+ivec2(x,y);
            vec2 delta=vec2(cell)+vec2(punit(phash(cell,seed)),punit(phash(cell,seed^0x68bc21ebu)))-p;
            float d=dot(delta,delta);
            if(d<nearest) { second=nearest; nearest=d; } else if(d<second) { second=d; }
        }
    }
    return saturate(edge?sqrt(second)-sqrt(nearest):sqrt(nearest));
}
float psmooth(float lo,float hi,float value)
{
    float t=hi==lo?(value>=hi?1.0:0.0):saturate((value-lo)/(hi-lo)); return t*t*(3.0-2.0*t);
}
float pfractal(vec2 uv,PixelOperation op,bool ridged)
{
    float result=0.0,weight=1.0,total=0.0;
     for(uint i=0u;i<min(uint(op.q.x),8u);++i)
    {
        float v=pvalue(uv,op.seed+i*0x9e3779b9u);
        if(ridged) v=1.0-abs(2.0*v-1.0);
        result+=weight*v; total+=weight; weight*=op.q.y; uv*=2.0;
    }
    return result/max(total,1e-6);
}
struct ParticleMaterialValues { vec4 standard, color, custom0, custom1, custom2, custom3; float index; };
float ParticleCustomDecodeBits(uint bits, uint kind)
{
    if(kind==1u) return float(int(bits));
    if(kind==2u) return float(bits);
    if(kind==3u) return bits!=0u?1.0:0.0;
    return uintBitsToFloat(bits);
}
float ParticleCustomDecode(float raw, uint kind) { return ParticleCustomDecodeBits(floatBitsToUint(raw),kind); }
float ParticleMaterialBuiltinCustom(ParticleMaterialValues particle, uint channel)
{
    if(channel>=16u) return 0.0;
    vec4 lanes=channel<4u?particle.custom0:channel<8u?particle.custom1:channel<12u?particle.custom2:particle.custom3;
    return lanes[channel%4u];
}
#ifndef LIBRA_PARTICLE_CUSTOM_READ
#define LIBRA_PARTICLE_CUSTOM_READ(particle,channel,kind) ParticleMaterialBuiltinCustom(particle,channel)
#endif
float ParticleMaterialLane(ParticleMaterialValues particle, uint channel, uint kind)
{
    if(channel<4u) return particle.standard[channel];
    if(channel<8u) return particle.color[channel-4u];
    return LIBRA_PARTICLE_CUSTOM_READ(particle,channel-8u,kind);
}
vec4 ParticleMaterialStandard(float age, float life, float seed)
{
    return vec4(life>0.0?saturate(age/life):0.0,age,life,seed);
}
vec4 EvalBasicPixelOp(PixelOperation op, vec4 reg0, vec4 a, vec4 b, ParticleMaterialValues particle)
{
    vec4 v=a;
    vec2 uv=a.xy*op.p.xy+_LocalTime*op.p.zw;
    switch(op.kind)
    {
    case 0: v=reg0; break;
    case 1: v=op.p; break;
    case 2: v=vec4(_LocalTime); break;
    case 3:
    {
        float angle=op.q.x*.0174532925199433;
        vec2 p=(a.xy-op.q.yz)*op.p.xy;
        v.xy=vec2(cos(angle)*p.x-sin(angle)*p.y,sin(angle)*p.x+cos(angle)*p.y)+op.q.yz+op.p.zw;
        break;
    }
    case 4: v=vec4(dot(a.xy,op.p.xy)+op.p.z); break;
    case 5: v=vec4(length(a.xy-op.p.xy)*op.p.z); break;
    case 6: v=vec4(1.0-psmooth(op.p.w,op.p.w+max(op.q.x,1e-6),abs(length(a.xy-op.p.xy)-op.p.z))); break;
    case 7: v=vec4(.5+.5*sin((dot(a.xy,op.p.xy)+op.p.z)*6.28318530718)); break;
    case 8: v=vec4(mod(abs(floor(a.x*op.p.x)+floor(a.y*op.p.y)),2.0)); break;
    case 9: v=vec4(pvalue(uv,op.seed)); break;
    case 10: v=vec4(pgrad(uv,op.seed)); break;
    case 11: v=vec4(pcell(uv,op.seed,false)); break;
    case 12: v=vec4(pcell(uv,op.seed,true)); break;
    case 13: v=vec4(pfractal(uv,op,false)); break;
    case 14: v=vec4(pfractal(uv,op,true)); break;
    case 15: v=vec4((pvalue(uv+vec2(0,.01),op.seed)-pvalue(uv-vec2(0,.01),op.seed))/.02,
        -(pvalue(uv+vec2(.01,0),op.seed)-pvalue(uv-vec2(.01,0),op.seed))/.02,0,1); break;
    case 16: v.xy=a.xy+(b.xy-op.p.yy)*op.p.x; break;
    case 17: v=a+b; break;
    case 18: v=a*b; break;
    case 19: v=a-b; break;
    case 20: v=min(a,b); break;
    case 21: v=max(a,b); break;
    case 22: v=mix(a,b,op.p.x); break;
    case 23: v=pow(max(a,vec4(1e-6)),vec4(clamp(op.p.x,-32.0,32.0))); break;
    case 24: v=saturate(a); break;
    case 25: v=1.0-a; break;
    case 26: v=vec4(psmooth(op.p.x,op.p.y,a.x),psmooth(op.p.x,op.p.y,a.y),psmooth(op.p.x,op.p.y,a.z),psmooth(op.p.x,op.p.y,a.w)); break;
    case 27: v=mix(op.p,op.q,psmooth(op.r.x,op.r.y,a.x)); break;
    case 28: v=vec4(a[min(uint(op.p.x),3u)]); break;
    case 29: v.w=a.w*b.x; break;
    case 33: v=particle.standard.xxxx; break;
    case 34: v=particle.standard.yyyy; break;
    case 35: v=particle.standard.zzzz; break;
    case 36: v=particle.standard.wwww; break;
    case 37: v=particle.color; break;
    case 38:
    {
        vec4 block=op.p.x<.5?particle.custom0:op.p.x<1.5?particle.custom1:op.p.x<2.5?particle.custom2:particle.custom3;
        uint lane=min(uint(op.p.y),3u), width=min(uint(op.p.z),4u);
        v=vec4(0,0,0,0);
         for(uint c=0u;c<4u;++c)
        {
            if(op.p.w!=2.0 && (width==1u || c<width))
            {
                uint component=width==1u?0u:c;
                v[c]=op.p.w==1.0?ParticleMaterialLane(particle,uint(op.q[component]),uint(op.r[component])):block[min(lane+component,3u)];
            }
        }
        break;
    }
    case 40: v=vec4(a.x,b.x,0,0); break;
    case 39:
    {
        vec2 grid=max(floor(op.p.xy),vec2(1,1));
        float cells=grid.x*grid.y, frame=floor(b.x)+op.p.w;
        float cell=op.p.z>=.5?frame-floor(frame/cells)*cells:clamp(frame,0.0,cells-1.0);
        float row=floor(cell/grid.x);
        v.xy=(a.xy+vec2(cell-row*grid.x,row))/grid;
        break;
    }
    case 30:
        switch(uint(op.p.x))
        {
        case 0: v=textureLod(_Texture0,a.xy,0.0); break;
        case 1: v=textureLod(_Texture1,a.xy,0.0); break;
        case 2: v=textureLod(_Texture2,a.xy,0.0); break;
        default: v=textureLod(_Texture3,a.xy,0.0); break;
        }
        break;
    default: break;
    }
    return v;
}
float EvalHeightAt(vec2 suv, uint limit, ParticleMaterialValues particle)
{
    if(limit==0u) return suv.x;
    vec4 sub[33]; sub[0]=vec4(suv,0,1);
     for(uint j=0u;j<min(limit,32u);++j)
    {
        PixelOperation sop=_Operations[j];
        vec4 sv;
        if(sop.kind==41u || sop.kind==42u)
            sv=vec4(sub[min(sop.inputA,j)].x,sub[min(sop.inputB,j)].x,sub[min(uint(sop.p.x),j)].x,sop.kind==42u?sub[min(uint(sop.p.y),j)].x:0.0);
        else sv=sop.kind==32u?sub[min(sop.inputA,j)]:EvalBasicPixelOp(sop,sub[0],sub[min(sop.inputA,j)],sub[min(sop.inputB,j)],particle);
        sub[j+1u]=pfinite(sv)?clamp(sv,-65504.0,65504.0):vec4(0,0,0,0);
    }
    return sub[min(limit,32u)].x;
}
vec4 EvaluatePixel(vec2 uv, ParticleMaterialValues particle)
{
    vec4 regs[33]; regs[0]=vec4(uv,0,1);
     for(uint i=0u;i<min(_OperationCount,32u);++i)
    {
        PixelOperation op=_Operations[i];
        vec4 v;
        if(op.kind==41u || op.kind==42u)
            v=vec4(regs[min(op.inputA,i)].x,regs[min(op.inputB,i)].x,regs[min(uint(op.p.x),i)].x,op.kind==42u?regs[min(uint(op.p.y),i)].x:0.0);
        else if(op.kind==32u)
        {
            float strength=op.p.x;
            float eps=clamp(op.p.y>0.0?op.p.y:.005,1e-4,.25);
            float flipY=op.p.z>=.5?1.0:-1.0;
            float hL=EvalHeightAt(regs[0].xy-vec2(eps,0),op.inputA,particle);
            float hR=EvalHeightAt(regs[0].xy+vec2(eps,0),op.inputA,particle);
            float hD=EvalHeightAt(regs[0].xy-vec2(0,eps),op.inputA,particle);
            float hU=EvalHeightAt(regs[0].xy+vec2(0,eps),op.inputA,particle);
            vec3 n=normalize(vec3(-(hR-hL)*strength,(hU-hD)*strength*flipY,1.0));
            v=vec4(n*.5+.5,1.0);
        }
        else
        {
            v=EvalBasicPixelOp(op,regs[0],regs[min(op.inputA,i)],regs[min(op.inputB,i)],particle);
        }
        // Half-float storage has a finite range, even when intermediate arithmetic overflows.
        regs[i+1u]=pfinite(v)?clamp(v,vec4(-65504.0),vec4(65504.0)):vec4(0,0,0,0);
    }
    return regs[min(min(_OutputRegister,_OperationCount),32u)];
}
layout(local_size_x=8,local_size_y=8,local_size_z=1) in;
void main()
{
    uvec3 id=gl_GlobalInvocationID; if(any(greaterThanEqual(id.xy,uvec2(_Resolution)))) return;
    ParticleMaterialValues particle;
    particle.index=0.0;
    particle.standard=particle.color=particle.custom0=particle.custom1=particle.custom2=particle.custom3=vec4(0,0,0,0);
    imageStore(_Output,ivec2(id.xy),EvaluatePixel((vec2(id.xy)+.5)/float(_Resolution),particle));
}

)PFXGLSL";
}
