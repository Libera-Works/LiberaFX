// AUTO-GENERATED from Runtime/Shared/Shaders/Procedural/LibraProcedural.compute - DO NOT EDIT.
#ifndef LIBRA_PIXEL_PROGRAM_INCLUDED
#define LIBRA_PIXEL_PROGRAM_INCLUDED


// Trusted, bounded pixel interpreter. This file contains no graph-supplied shader code.
struct PixelOperation { uint kind, inputA, inputB, seed; float4 p, q, r; };
StructuredBuffer<PixelOperation> _Operations;

Texture2D<float4> _Texture0;
Texture2D<float4> _Texture1;
Texture2D<float4> _Texture2;
Texture2D<float4> _Texture3;
SamplerState sampler_linear_repeat;
uint _OperationCount;
uint _OutputRegister;
uint _Resolution;
float _LocalTime;

uint phash(int2 p, uint seed)
{
    uint h = (uint(p.x) & 4095u) * 0x8da6b343u ^ (uint(p.y) & 4095u) * 0xd8163841u ^ seed * 0x9e3779b9u;
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu;
    return h ^ (h >> 16);
}
bool pfinite(float4 value)
{
    uint4 bits=asuint(value);
    return (bits.x & 0x7f800000u)!=0x7f800000u && (bits.y & 0x7f800000u)!=0x7f800000u &&
        (bits.z & 0x7f800000u)!=0x7f800000u && (bits.w & 0x7f800000u)!=0x7f800000u;
}
float punit(uint h) { return float(h >> 8) / 16777215.0; }
float2 pfade(float2 t) { return t*t*t*(t*(t*6.0-15.0)+10.0); }
float pvalue(float2 p, uint seed)
{
    p = p - floor(p / 4096.0) * 4096.0;
    int2 i = int2(floor(p)); float2 f = pfade(frac(p));
    return lerp(lerp(punit(phash(i,seed)),punit(phash(i+int2(1,0),seed)),f.x),
        lerp(punit(phash(i+int2(0,1),seed)),punit(phash(i+int2(1,1),seed)),f.x),f.y);
}
float2 pgradient(uint h)
{
    switch(h & 7u)
    {
    case 0: return float2(1,0); case 1: return float2(-1,0); case 2: return float2(0,1); case 3: return float2(0,-1);
    case 4: return float2(.70710678118,.70710678118); case 5: return float2(-.70710678118,.70710678118);
    case 6: return float2(.70710678118,-.70710678118); default: return float2(-.70710678118,-.70710678118);
    }
}
float pgrad(float2 p, uint seed)
{
    p = p - floor(p / 4096.0) * 4096.0;
    int2 i = int2(floor(p)); float2 f=frac(p), t=pfade(f);
    return saturate(.5+.70710678118*lerp(
        lerp(dot(pgradient(phash(i,seed)),f),dot(pgradient(phash(i+int2(1,0),seed)),f-float2(1,0)),t.x),
        lerp(dot(pgradient(phash(i+int2(0,1),seed)),f-float2(0,1)),dot(pgradient(phash(i+int2(1,1),seed)),f-1.0),t.x),t.y));
}
float pcell(float2 p, uint seed, bool edge)
{
    p = p - floor(p / 4096.0) * 4096.0;
    int2 i=int2(floor(p)); float nearest=16.0,second=16.0;
    [unroll] for(int y=-1;y<=1;++y)
    {
        [unroll] for(int x=-1;x<=1;++x)
        {
            int2 cell=i+int2(x,y);
            float2 delta=float2(cell)+float2(punit(phash(cell,seed)),punit(phash(cell,seed^0x68bc21ebu)))-p;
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
float pfractal(float2 uv,PixelOperation op,bool ridged)
{
    float result=0.0,weight=1.0,total=0.0;
    [loop] for(uint i=0u;i<min(uint(op.q.x),8u);++i)
    {
        float v=pvalue(uv,op.seed+i*0x9e3779b9u);
        if(ridged) v=1.0-abs(2.0*v-1.0);
        result+=weight*v; total+=weight; weight*=op.q.y; uv*=2.0;
    }
    return result/max(total,1e-6);
}
struct ParticleMaterialValues { float4 standard, color, custom0, custom1, custom2, custom3; float index; };
float ParticleCustomDecodeBits(uint bits, uint kind)
{
    if(kind==1u) return float(asint(bits));
    if(kind==2u) return float(bits);
    if(kind==3u) return bits!=0u?1.0:0.0;
    return asfloat(bits);
}
float ParticleCustomDecode(float raw, uint kind) { return ParticleCustomDecodeBits(asuint(raw),kind); }
float ParticleMaterialBuiltinCustom(ParticleMaterialValues particle, uint channel)
{
    if(channel>=16u) return 0.0;
    float4 lanes=channel<4u?particle.custom0:channel<8u?particle.custom1:channel<12u?particle.custom2:particle.custom3;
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
float4 ParticleMaterialStandard(float age, float life, float seed)
{
    return float4(life>0.0?saturate(age/life):0.0,age,life,seed);
}
float4 EvalBasicPixelOp(PixelOperation op, float4 reg0, float4 a, float4 b, ParticleMaterialValues particle)
{
    float4 v=a;
    float2 uv=a.xy*op.p.xy+_LocalTime*op.p.zw;
    switch(op.kind)
    {
    case 0: v=reg0; break;
    case 1: v=op.p; break;
    case 2: v=_LocalTime.xxxx; break;
    case 3:
    {
        float angle=op.q.x*.0174532925199433;
        float2 p=(a.xy-op.q.yz)*op.p.xy;
        v.xy=float2(cos(angle)*p.x-sin(angle)*p.y,sin(angle)*p.x+cos(angle)*p.y)+op.q.yz+op.p.zw;
        break;
    }
    case 4: v=dot(a.xy,op.p.xy)+op.p.z; break;
    case 5: v=length(a.xy-op.p.xy)*op.p.z; break;
    case 6: v=1.0-psmooth(op.p.w,op.p.w+max(op.q.x,1e-6),abs(length(a.xy-op.p.xy)-op.p.z)); break;
    case 7: v=.5+.5*sin((dot(a.xy,op.p.xy)+op.p.z)*6.28318530718); break;
    case 8: v=fmod(abs(floor(a.x*op.p.x)+floor(a.y*op.p.y)),2.0); break;
    case 9: v=pvalue(uv,op.seed); break;
    case 10: v=pgrad(uv,op.seed); break;
    case 11: v=pcell(uv,op.seed,false); break;
    case 12: v=pcell(uv,op.seed,true); break;
    case 13: v=pfractal(uv,op,false); break;
    case 14: v=pfractal(uv,op,true); break;
    case 15: v=float4((pvalue(uv+float2(0,.01),op.seed)-pvalue(uv-float2(0,.01),op.seed))/.02,
        -(pvalue(uv+float2(.01,0),op.seed)-pvalue(uv-float2(.01,0),op.seed))/.02,0,1); break;
    case 16: v.xy=a.xy+(b.xy-op.p.yy)*op.p.x; break;
    case 17: v=a+b; break;
    case 18: v=a*b; break;
    case 19: v=a-b; break;
    case 20: v=min(a,b); break;
    case 21: v=max(a,b); break;
    case 22: v=lerp(a,b,op.p.x); break;
    case 23: v=pow(max(a,1e-6),clamp(op.p.x,-32,32)); break;
    case 24: v=saturate(a); break;
    case 25: v=1.0-a; break;
    case 26: v=float4(psmooth(op.p.x,op.p.y,a.x),psmooth(op.p.x,op.p.y,a.y),psmooth(op.p.x,op.p.y,a.z),psmooth(op.p.x,op.p.y,a.w)); break;
    case 27: v=lerp(op.p,op.q,psmooth(op.r.x,op.r.y,a.x)); break;
    case 28: v=a[min(uint(op.p.x),3u)]; break;
    case 29: v.w=a.w*b.x; break;
    case 33: v=particle.standard.xxxx; break;
    case 34: v=particle.standard.yyyy; break;
    case 35: v=particle.standard.zzzz; break;
    case 36: v=particle.standard.wwww; break;
    case 37: v=particle.color; break;
    case 38:
    {
        float4 block=op.p.x<.5?particle.custom0:op.p.x<1.5?particle.custom1:op.p.x<2.5?particle.custom2:particle.custom3;
        uint lane=min(uint(op.p.y),3u), width=min(uint(op.p.z),4u);
        v=float4(0,0,0,0);
        [unroll] for(uint c=0u;c<4u;++c)
        {
            if(op.p.w!=2.0 && (width==1u || c<width))
            {
                uint component=width==1u?0u:c;
                v[c]=op.p.w==1.0?ParticleMaterialLane(particle,uint(op.q[component]),uint(op.r[component])):block[min(lane+component,3u)];
            }
        }
        break;
    }
    case 40: v=float4(a.x,b.x,0,0); break;
    case 39:
    {
        float2 grid=max(floor(op.p.xy),float2(1,1));
        float cells=grid.x*grid.y, frame=floor(b.x)+op.p.w;
        float cell=op.p.z>=.5?frame-floor(frame/cells)*cells:clamp(frame,0.0,cells-1.0);
        float row=floor(cell/grid.x);
        v.xy=(a.xy+float2(cell-row*grid.x,row))/grid;
        break;
    }
    case 30:
        switch(uint(op.p.x))
        {
        case 0: v=_Texture0.SampleLevel(sampler_linear_repeat,a.xy,0); break;
        case 1: v=_Texture1.SampleLevel(sampler_linear_repeat,a.xy,0); break;
        case 2: v=_Texture2.SampleLevel(sampler_linear_repeat,a.xy,0); break;
        default: v=_Texture3.SampleLevel(sampler_linear_repeat,a.xy,0); break;
        }
        break;
    default: break;
    }
    return v;
}
float EvalHeightAt(float2 suv, uint limit, ParticleMaterialValues particle)
{
    if(limit==0u) return suv.x;
    float4 sub[33]; sub[0]=float4(suv,0,1);
    [loop] for(uint j=0u;j<min(limit,32u);++j)
    {
        PixelOperation sop=_Operations[j];
        float4 sv;
        if(sop.kind==41u || sop.kind==42u)
            sv=float4(sub[min(sop.inputA,j)].x,sub[min(sop.inputB,j)].x,sub[min(uint(sop.p.x),j)].x,sop.kind==42u?sub[min(uint(sop.p.y),j)].x:0.0);
        else sv=sop.kind==32u?sub[min(sop.inputA,j)]:EvalBasicPixelOp(sop,sub[0],sub[min(sop.inputA,j)],sub[min(sop.inputB,j)],particle);
        sub[j+1u]=pfinite(sv)?clamp(sv,-65504.0,65504.0):float4(0,0,0,0);
    }
    return sub[min(limit,32u)].x;
}
float4 EvaluatePixel(float2 uv, ParticleMaterialValues particle)
{
    float4 regs[33]; regs[0]=float4(uv,0,1);
    [loop] for(uint i=0u;i<min(_OperationCount,32u);++i)
    {
        PixelOperation op=_Operations[i];
        float4 v;
        if(op.kind==41u || op.kind==42u)
            v=float4(regs[min(op.inputA,i)].x,regs[min(op.inputB,i)].x,regs[min(uint(op.p.x),i)].x,op.kind==42u?regs[min(uint(op.p.y),i)].x:0.0);
        else if(op.kind==32u)
        {
            float strength=op.p.x;
            float eps=clamp(op.p.y>0.0?op.p.y:.005,1e-4,.25);
            float flipY=op.p.z>=.5?1.0:-1.0;
            float hL=EvalHeightAt(regs[0].xy-float2(eps,0),op.inputA,particle);
            float hR=EvalHeightAt(regs[0].xy+float2(eps,0),op.inputA,particle);
            float hD=EvalHeightAt(regs[0].xy-float2(0,eps),op.inputA,particle);
            float hU=EvalHeightAt(regs[0].xy+float2(0,eps),op.inputA,particle);
            float3 n=normalize(float3(-(hR-hL)*strength,(hU-hD)*strength*flipY,1.0));
            v=float4(n*.5+.5,1.0);
        }
        else
        {
            v=EvalBasicPixelOp(op,regs[0],regs[min(op.inputA,i)],regs[min(op.inputB,i)],particle);
        }
        // Half-float storage has a finite range, even when intermediate arithmetic overflows.
        regs[i+1u]=pfinite(v)?clamp(v,-65504.0,65504.0):float4(0,0,0,0);
    }
    return regs[min(min(_OutputRegister,_OperationCount),32u)];
}

#endif
