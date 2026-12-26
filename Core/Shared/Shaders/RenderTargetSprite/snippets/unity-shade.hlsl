// Unity shade of a render-target sprite (LiberaFxRenderTargetSprites.cs): the Procedural Material's pixel program
// (LiberaPixelProgram.hlsl, the interpreter Resources/LiberaSprite.shader runs, bound by BindFragment), fed like the
// sprite material: instance colour, the system channels and the particle's material values. CPU sprites read
// _LiberaSpriteMaterial (five float4 per instance: custom 0-15, then the particle index); GPU sprites
// (LIBERA_GPU_SPRITE) read the particle slot. The module's resources are declared here (declareResources false).
#pragma multi_compile_local _ LIBERA_GPU_SPRITE
StructuredBuffer<float4> _Instances;
StructuredBuffer<float4> _Custom;
Texture2D<float4> _CameraDepthTexture;
SamplerState sampler_point_clamp;
float4x4 _ViewProjection;
float4 _Origin;
float4 _Info;
float4 _ProgramInfo;
float4 _Options;
float4 _DepthMap;
uint LiberaCount__Instances() { uint count, stride; _Instances.GetDimensions(count, stride); return count; }
uint LiberaCount__Custom() { uint count, stride; _Custom.GetDimensions(count, stride); return count; }
#if defined(LIBERA_GPU_SPRITE)
#include "LiberaGpuLayout.generated.hlsl"
StructuredBuffer<uint4> _LiberaParticles;
uint _LiberaSpriteParts;
#if defined(LIBERA_GPU_SPRITE)
// #168: with a Sort Mode the slot each instance draws (gpu-sprite-instances DrawnSlots).
StructuredBuffer<uint> _LiberaSpriteSlots;
uint _LiberaSpriteSorted;
#endif
#include "LiberaGpuParticleCustom.hlsl"
#else
StructuredBuffer<float4> _LiberaSpriteMaterial;
#include "LiberaParticleCustom.hlsl"
#endif
// A slot of ours holds light without an exposure (#284).
#define LIBERA_EXPOSURE 1.0
#include "LiberaPixelProgram.hlsl"

float4 LiberaRenderTargetSpriteShade(SpriteVaryings varyings)
{
    uint4 program = (uint4)_ProgramInfo;
    if (program.x == 0u) return varyings.color;
    ParticleMaterialValues particle;
    // Channels 16-19 are (age, normalized age, lifetime, random); the material reads (normalized age, age, lifetime, random).
    particle.standard = float4(varyings.misc.y, varyings.misc.x, varyings.misc.z, varyings.misc.w);
    particle.color = varyings.color;
    particle.custom0 = particle.custom1 = particle.custom2 = particle.custom3 = float4(0, 0, 0, 0);
    particle.index = float(varyings.index);
    particle.spriteCurrent = varyings.current;
    particle.spriteNext = varyings.next;
    particle.spriteTime = varyings.timing;
    // A render-target pass reads no scene depth: Depth Fade and Camera Fade are 1 (soft-particles.md).
    particle.view = float4(65504.0, 65504.0, 0.0, 0.0);
    particle.lodFade = float4(0.0, 0.0, 0.0, 0.0);
    particle.normal = particle.toward = particle.axisX = particle.axisY = particle.axisZ = particle.cameraX = particle.cameraY = particle.cameraZ = particle.acrossX = particle.acrossY = float3(0.0, 0.0, 0.0);
    if ((((uint4)_Info).w & 2u) != 0u)
    {
#if defined(LIBERA_GPU_SPRITE)
        // GPU instances are part-minor: instance = slot * parts + part.
        uint slot = _LiberaSpriteSorted != 0u ? _LiberaSpriteSlots[varyings.index] : varyings.index / max(_LiberaSpriteParts, 1u);
        LiberaParticle p = LiberaParticle_LOAD(_LiberaParticles, slot);
        particle.custom0 = float4(LiberaParticleGetCustom0(p), LiberaParticleGetCustom1(p), LiberaParticleGetCustom2(p), 0);
        particle.index = float(slot);
#else
        uint m = varyings.index * 5u;
        particle.custom0 = _LiberaSpriteMaterial[m];
        particle.custom1 = _LiberaSpriteMaterial[m + 1u];
        particle.custom2 = _LiberaSpriteMaterial[m + 2u];
        particle.custom3 = _LiberaSpriteMaterial[m + 3u];
        particle.index = _LiberaSpriteMaterial[m + 4u].x;
#endif
    }
    // The quad uv has V = 0 at the top, as a Procedural Material sees it on every sprite.
    float4 value = EvaluatePixel(varyings.uv, particle);
    value.rgb *= _Options.y;
    return value;
}
