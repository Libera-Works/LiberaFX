// Trusted, bounded pixel interpreter. This file contains no graph-supplied shader code.
// Portable Libera shader source: see docs/design/shader-sdk.md.
struct PixelOperation
{
    uint kind;
    uint inputA;
    uint inputB;
    uint seed;
    float4 p;
    float4 q;
    float4 r;
};
LIBERA_DECLARATIONS

uint phash(int2 p, uint seed)
{
    uint h = (uint(p.x) & 4095u) * 0x8da6b343u ^ (uint(p.y) & 4095u) * 0xd8163841u ^ seed * 0x9e3779b9u;
    h ^= h >> 16u; h *= 0x7feb352du; h ^= h >> 15u; h *= 0x846ca68bu;
    return h ^ (h >> 16u);
}
bool pfinite(float4 value)
{
    uint4 bits=asuint(value);
    return (bits.x & 0x7f800000u)!=0x7f800000u && (bits.y & 0x7f800000u)!=0x7f800000u &&
        (bits.z & 0x7f800000u)!=0x7f800000u && (bits.w & 0x7f800000u)!=0x7f800000u;
}
float punit(uint h) { return float(h >> 8u) / 16777215.0; }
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
    case 0u: return float2(1,0); case 1u: return float2(-1,0); case 2u: return float2(0,1); case 3u: return float2(0,-1);
    case 4u: return float2(.70710678118,.70710678118); case 5u: return float2(-.70710678118,.70710678118);
    case 6u: return float2(.70710678118,-.70710678118); default: return float2(-.70710678118,-.70710678118);
    }
}
float pgrad(float2 p, uint seed)
{
    p = p - floor(p / 4096.0) * 4096.0;
    int2 i = int2(floor(p)); float2 f=frac(p); float2 t=pfade(f);
    return saturate(.5+.70710678118*lerp(
        lerp(dot(pgradient(phash(i,seed)),f),dot(pgradient(phash(i+int2(1,0),seed)),f-float2(1,0)),t.x),
        lerp(dot(pgradient(phash(i+int2(0,1),seed)),f-float2(0,1)),dot(pgradient(phash(i+int2(1,1),seed)),f-1.0),t.x),t.y));
}
float pcell(float2 p, uint seed, bool edge)
{
    p = p - floor(p / 4096.0) * 4096.0;
    int2 i=int2(floor(p)); float nearest=16.0; float second=16.0;
    LIBERA_UNROLL for(int y=-1;y<=1;++y)
    {
        LIBERA_UNROLL for(int x=-1;x<=1;++x)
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
    float result=0.0; float weight=1.0; float total=0.0;
    LIBERA_LOOP for(uint i=0u;i<min(uint(op.q.x),8u);++i)
    {
        float v=pvalue(uv,op.seed+i*0x9e3779b9u);
        if(ridged) v=1.0-abs(2.0*v-1.0);
        result+=weight*v; total+=weight; weight*=op.q.y; uv*=2.0;
    }
    return result/max(total,1e-6);
}
struct ParticleMaterialValues
{
    float4 standard;
    float4 color;
    float4 custom0;
    float4 custom1;
    float4 custom2;
    float4 custom3;
    float index;
    // The sprite renderer's flipbook (sprite-materials.md channels 4-15): the current and next cell rects and
    // (blend, frame position, frame count, phase). Zero without sprite data: a cell is then the whole texture.
    float4 spriteCurrent;
    float4 spriteNext;
    float4 spriteTime;
    // The scene around the pixel (soft-particles.md), in metres: x how far the scene's depth lies behind the pixel
    // along the view axis, y the pixel's distance from the camera. 65504 (far) where unknown: nothing fades.
    float4 view;
    // The draw's LOD transition in this view (quality-lod.md 8.2.9), as engines store it: 1 - fade, 1 - progress,
    // direction. Zero (nothing set) reads fully shown.
    float4 lodFade;
#ifdef LIBERA_INSTANCE_WORDS
    // Unreal's GPU sprites (#340): where the instance's custom data holds its particle's attribute words, in groups of
    // four floats, and how many words. No words: the attributes come from custom0 to custom3 and the extra texture.
    uint wordOffset;
    uint wordCount;
#endif
};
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
LIBERA_INSERT(customRead)
LIBERA_INSERT(spriteCell)
float ParticleMaterialLane(ParticleMaterialValues particle, uint channel, uint kind LIBERA_CONTEXT_PARAMS)
{
    if(channel<4u) return particle.standard[channel];
    if(channel<8u) return particle.color[channel-4u];
    return LIBERA_PARTICLE_CUSTOM_READ(particle,channel-8u,kind);
}
float4 PixelTexture(uint slot, float2 uv LIBERA_CONTEXT_PARAMS)
{
    if(slot==0u) return LIBERA_SAMPLE_LEVEL(Texture0,uv,0);
    if(slot==1u) return LIBERA_SAMPLE_LEVEL(Texture1,uv,0);
    if(slot==2u) return LIBERA_SAMPLE_LEVEL(Texture2,uv,0);
    return LIBERA_SAMPLE_LEVEL(Texture3,uv,0);
}
float4 ParticleMaterialStandard(float age, float life, float seed)
{
    return float4(life>0.0?saturate(age/life):0.0,age,life,seed);
}
float4 EvalBasicPixelOp(PixelOperation op, float4 reg0, float4 a, float4 b, ParticleMaterialValues particle LIBERA_CONTEXT_PARAMS)
{
    float4 v=a;
    float2 uv=a.xy*op.p.xy+LIBERA_CONST(LocalTime)*op.p.zw;
    switch(op.kind)
    {
    case 0u: v=reg0; break;
    case 1u: v=op.p; break;
    case 2u: v=LIBERA_SPLAT4(LIBERA_CONST(LocalTime)); break;
    case 3u:
    {
        float angle=op.q.x*.0174532925199433;
        float2 p=(a.xy-op.q.yz)*op.p.xy;
        v.xy=float2(LiberaMathCos(angle)*p.x-LiberaMathSin(angle)*p.y,LiberaMathSin(angle)*p.x+LiberaMathCos(angle)*p.y)+op.q.yz+op.p.zw;
        break;
    }
    case 4u: v=LIBERA_SPLAT4(dot(a.xy,op.p.xy)+op.p.z); break;
    case 5u: v=LIBERA_SPLAT4(length(a.xy-op.p.xy)*op.p.z); break;
    case 6u: v=LIBERA_SPLAT4(1.0-psmooth(op.p.w,op.p.w+max(op.q.x,1e-6),abs(length(a.xy-op.p.xy)-op.p.z))); break;
    case 7u: v=LIBERA_SPLAT4(.5+.5*LiberaMathSin((dot(a.xy,op.p.xy)+op.p.z)*6.28318530718)); break;
    case 8u: v=LIBERA_SPLAT4(fmod(abs(floor(a.x*op.p.x)+floor(a.y*op.p.y)),2.0)); break;
    case 9u: v=LIBERA_SPLAT4(pvalue(uv,op.seed)); break;
    case 10u: v=LIBERA_SPLAT4(pgrad(uv,op.seed)); break;
    case 11u: v=LIBERA_SPLAT4(pcell(uv,op.seed,false)); break;
    case 12u: v=LIBERA_SPLAT4(pcell(uv,op.seed,true)); break;
    case 13u: v=LIBERA_SPLAT4(pfractal(uv,op,false)); break;
    case 14u: v=LIBERA_SPLAT4(pfractal(uv,op,true)); break;
    case 15u: v=float4((pvalue(uv+float2(0,.01),op.seed)-pvalue(uv-float2(0,.01),op.seed))/.02,
        -(pvalue(uv+float2(.01,0),op.seed)-pvalue(uv-float2(.01,0),op.seed))/.02,0,1); break;
    case 16u: v.xy=a.xy+(b.xy-op.p.yy)*op.p.x; break;
    case 17u: v=a+b; break;
    case 18u: v=a*b; break;
    case 19u: v=a-b; break;
    case 20u: v=min(a,b); break;
    case 21u: v=max(a,b); break;
    case 22u: v=lerp(a,b,op.p.x); break;
    case 23u: v=LiberaMathPow4(max(a,LIBERA_SPLAT4(1e-6)),LIBERA_SPLAT4(clamp(op.p.x,-32.0,32.0))); break;
    case 24u: v=saturate(a); break;
    case 25u: v=1.0-a; break;
    case 26u: v=float4(psmooth(op.p.x,op.p.y,a.x),psmooth(op.p.x,op.p.y,a.y),psmooth(op.p.x,op.p.y,a.z),psmooth(op.p.x,op.p.y,a.w)); break;
    case 27u: v=lerp(op.p,op.q,psmooth(op.r.x,op.r.y,a.x)); break;
    case 28u: v=LIBERA_SPLAT4(a[min(uint(op.p.x),3u)]); break;
    case 29u: v.w=a.w*b.x; break;
    case 33u: v=particle.standard.xxxx; break;
    case 34u: v=particle.standard.yyyy; break;
    case 35u: v=particle.standard.zzzz; break;
    case 36u: v=particle.standard.wwww; break;
    case 37u: v=particle.color; break;
    case 38u:
    {
        float4 block=op.p.x<.5?particle.custom0:op.p.x<1.5?particle.custom1:op.p.x<2.5?particle.custom2:particle.custom3;
        uint lane=min(uint(op.p.y),3u); uint width=min(uint(op.p.z),4u);
        v=float4(0,0,0,0);
        LIBERA_UNROLL for(uint c=0u;c<4u;++c)
        {
            if(op.p.w!=2.0 && (width==1u || c<width))
            {
                uint component=width==1u?0u:c;
                v[c]=op.p.w==1.0?ParticleMaterialLane(particle,uint(op.q[component]),uint(op.r[component]) LIBERA_CONTEXT_ARGS):block[min(lane+component,3u)];
            }
        }
        break;
    }
    case 40u: v=float4(a.x,b.x,0,0); break;
    case 39u:
    {
        float2 grid=max(floor(op.p.xy),float2(1,1));
        float cells=grid.x*grid.y; float frame=floor(b.x)+op.p.w;
        float cell=op.p.z>=.5?frame-floor(frame/cells)*cells:clamp(frame,0.0,cells-1.0);
        float row=floor(cell/grid.x);
        v.xy=(a.xy+float2(cell-row*grid.x,row))/grid;
        break;
    }
    case 30u: v=PixelTexture(uint(op.p.x),a.xy LIBERA_CONTEXT_ARGS); break;
    case 43u:
    {
        float blend=saturate(particle.spriteTime.x);
        v=PixelTexture(uint(op.p.x),ParticleSpriteCellUv(a.xy,particle.spriteCurrent) LIBERA_CONTEXT_ARGS);
        if(blend>0.0) v=lerp(v,PixelTexture(uint(op.p.x),ParticleSpriteCellUv(a.xy,particle.spriteNext) LIBERA_CONTEXT_ARGS),blend);
        break;
    }
    case 44u: v.xy=ParticleSpriteCellUv(a.xy,op.p.x>=.5?particle.spriteNext:particle.spriteCurrent); break;
    case 45u:
    {
        // Values: 0 phase, 1 frame position, 2 frame count, 3 blend (spriteTime is blend, position, count, phase).
        uint s=min(uint(op.p.x),3u);
        v=LIBERA_SPLAT4(particle.spriteTime[s==0u?3u:s==3u?0u:s]);
        break;
    }
    case 47u:
    {
        // builtin:distortion-ring: the ring offset in the quad's UV directions (v grows against Up) times strength.
        float2 ring=LiberaDistortionRing(a.xy,op.p.x,op.p.y);
        v=float4(ring.x*op.p.z,-ring.y*op.p.z,0,0);
        break;
    }
    // Soft particles (soft-particles.md): Depth Fade over values[0] metres of scene depth behind the pixel,
    // Camera Fade from values[0] metres over values[1] metres.
    case 48u: v=LIBERA_SPLAT4(saturate(particle.view.x/max(op.p.x,1e-4))); break;
    case 49u: v=LIBERA_SPLAT4(saturate((particle.view.y-op.p.x)/max(op.p.y,1e-4))); break;
    case 50u: v=float4(1.0-particle.lodFade.x,1.0-particle.lodFade.y,particle.lodFade.z,0); break;
    default: break;
    }
    return v;
}
float EvalHeightAt(float2 suv, uint limit, ParticleMaterialValues particle LIBERA_CONTEXT_PARAMS)
{
    if(limit==0u) return suv.x;
    float4 sub[33]; sub[0]=float4(suv,0,1);
    LIBERA_LOOP for(uint j=0u;j<min(limit,32u);++j)
    {
        PixelOperation sop=LIBERA_LOAD(Operations,j);
        float4 sv;
        if(sop.kind==41u || sop.kind==42u)
            sv=float4(sub[min(sop.inputA,j)].x,sub[min(sop.inputB,j)].x,sub[min(uint(sop.p.x),j)].x,sop.kind==42u?sub[min(uint(sop.p.y),j)].x:0.0);
        else if(sop.kind==46u)
        {
            // Output Channels: per channel a register's component, or a constant (p < 0).
            sv=sop.r;
            LIBERA_UNROLL for(uint c=0u;c<4u;++c) if(sop.p[c]>=0.0) sv[c]=sub[min(uint(sop.p[c]),j)][min(uint(sop.q[c]),3u)];
        }
        else if(sop.kind==32u) sv=sub[min(sop.inputA,j)];
        else sv=EvalBasicPixelOp(sop,sub[0],sub[min(sop.inputA,j)],sub[min(sop.inputB,j)],particle LIBERA_CONTEXT_ARGS);
        sub[j+1u]=pfinite(sv)?clamp(sv,LIBERA_SPLAT4(-65504.0),LIBERA_SPLAT4(65504.0)):float4(0,0,0,0);
    }
    return sub[min(limit,32u)].x;
}
float4 EvaluatePixel(float2 uv, ParticleMaterialValues particle LIBERA_CONTEXT_PARAMS)
{
    float4 regs[33]; regs[0]=float4(uv,0,1);
    LIBERA_LOOP for(uint i=0u;i<min(LIBERA_CONST(OperationCount),32u);++i)
    {
        PixelOperation op=LIBERA_LOAD(Operations,i);
        float4 v;
        if(op.kind==41u || op.kind==42u)
            v=float4(regs[min(op.inputA,i)].x,regs[min(op.inputB,i)].x,regs[min(uint(op.p.x),i)].x,op.kind==42u?regs[min(uint(op.p.y),i)].x:0.0);
        else if(op.kind==46u)
        {
            // Output Channels (post-process.md §1.4): per channel a register's component, or a constant (p < 0).
            v=op.r;
            LIBERA_UNROLL for(uint c=0u;c<4u;++c) if(op.p[c]>=0.0) v[c]=regs[min(uint(op.p[c]),i)][min(uint(op.q[c]),3u)];
        }
        else if(op.kind==32u)
        {
            float strength=op.p.x;
            float eps=clamp(op.p.y>0.0?op.p.y:.005,1e-4,.25);
            float flipY=op.p.z>=.5?1.0:-1.0;
            // The four heights come from one call site in a loop (#195): four inlined copies of the interpreter made
            // every shader that includes this file take minutes to compile. Components are written with selects
            // (D3D11 cannot write a dynamic vector component inside a loop).
            float4 h=float4(0,0,0,0);
            LIBERA_LOOP for(uint s=0u;s<4u;++s)
            {
                float2 offset=s==0u?float2(-eps,0):s==1u?float2(eps,0):s==2u?float2(0,-eps):float2(0,eps);
                float height=EvalHeightAt(regs[0].xy+offset,op.inputA,particle LIBERA_CONTEXT_ARGS);
                h=float4(s==0u?height:h.x,s==1u?height:h.y,s==2u?height:h.z,s==3u?height:h.w);
            }
            float3 n=normalize(float3(-(h.y-h.x)*strength,(h.w-h.z)*strength*flipY,1.0));
            v=float4(n*.5+.5,1.0);
        }
        else
        {
            v=EvalBasicPixelOp(op,regs[0],regs[min(op.inputA,i)],regs[min(op.inputB,i)],particle LIBERA_CONTEXT_ARGS);
        }
        // Half-float storage has a finite range, even when intermediate arithmetic overflows.
        regs[i+1u]=pfinite(v)?clamp(v,LIBERA_SPLAT4(-65504.0),LIBERA_SPLAT4(65504.0)):float4(0,0,0,0);
    }
    return regs[min(min(LIBERA_CONST(OutputRegister),LIBERA_CONST(OperationCount)),32u)];
}
