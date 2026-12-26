// The pass of Resources/LiberaSprite.shader, the built-in sprite material (docs/design/sprite-materials.md):
// the default sprite (texture _MainTex, white when unbound, through the flipbook, times the Render Graph
// color) or a Procedural Material's pixel program. The including subshader has done its pipeline include
// and defines LIBERA_SPRITE_CLIP(objectPosition). LIBERA_GPU_SPRITE: the instances come from a GPU particle
// (procedural material values read the particle slot), else from a CPU particle (_LiberaSpriteMaterial).
#ifndef LIBERA_SPRITE_PASS_INCLUDED
#define LIBERA_SPRITE_PASS_INCLUDED
#include "../LiberaSprite.hlsl"
// #300: the pixel program reads the local time of the instance, so effects of different ages share one draw.
static float liberaPixelTime;
#define LIBERA_PIXEL_TIME liberaPixelTime
Texture2D _MainTex;
SamplerState sampler_MainTex;
int _UsePixelProgram;
float _Emission;
#if defined(LIBERA_GPU_SPRITE)
#include "LiberaGpuLayout.generated.hlsl"
StructuredBuffer<uint4> _LiberaParticles;
uint _LiberaSpriteParts;
#include "LiberaGpuParticleCustom.hlsl"
// A selected (committed) GPU generation draws only once its receipt matches (LiberaGpuParticleRuntime.Selected).
#include "LiberaGpuSelectedFrame.hlsl"
#else
// Five float4 per instance: custom 0-15 and (particle index, the effect's local time, 0, 0) (channels 20 and 21); a CPU
// sprite sorted on the GPU (#151 fix 2b) has them per particle and reads its particle's by the slot it draws.
StructuredBuffer<float4> _LiberaSpriteMaterial;
#include "LiberaParticleCustom.hlsl"
#endif
// #168: with a Sort Mode the slot each instance draws (gpu-sprite-instances DrawnSlots); else instance / parts (a GPU
// sprite) or the instance's own values (a CPU sprite).
StructuredBuffer<uint> _LiberaSpriteSlots;
uint _LiberaSpriteSorted;
#include "LiberaPixelProgram.hlsl"
#include "LiberaSceneView.hlsl"
// #219 the built-in default material's soft particles and camera fade (soft-particles.md), metres; 0 = off.
float _LiberaSoftDistance;
float4 _LiberaCameraFade; // x start, y length
// The draw's LOD transition for the cameras of this submission (quality-lod.md 8.2.9): 1 - fade, 1 - progress, direction.
float4 _LiberaLodFade;

struct LiberaSpriteAttributes
{
    float4 vertex : POSITION;
    float2 uv : TEXCOORD0;
    UNITY_VERTEX_INPUT_INSTANCE_ID
};
struct LiberaSpriteVaryings
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    nointerpolation float4 current : TEXCOORD1;
    nointerpolation float4 next : TEXCOORD2;
    nointerpolation float4 times : TEXCOORD3;
    nointerpolation float4 standard : TEXCOORD4;
    nointerpolation float4 custom0 : TEXCOORD6;
    nointerpolation float4 custom1 : TEXCOORD7;
    nointerpolation float4 custom2 : TEXCOORD8;
    nointerpolation float4 custom3 : TEXCOORD9;
    nointerpolation float2 particleIndex : TEXCOORD10; // the index and the local time (#300)
    float3 viewPosition : TEXCOORD11;
    nointerpolation float3 viewNormal : TEXCOORD12; // the quad has one
};

LiberaSpriteVaryings LiberaSpriteVertex(LiberaSpriteAttributes v)
{
    LiberaSpriteVaryings o = (LiberaSpriteVaryings)0;
#if defined(LIBERA_GPU_SPRITE) && defined(LIBERA_GPU_COMMITTED_GENERATION)
    if (!LiberaSelectedFrameReady())
    {
        o.position = float4(2, 2, 2, 1);
        return o;
    }
#endif
    UNITY_SETUP_INSTANCE_ID(v);
    o.position = LIBERA_SPRITE_CLIP(v.vertex.xyz);
    o.uv = v.uv;
    o.viewPosition = mul(UNITY_MATRIX_MV, float4(v.vertex.xyz, 1.0)).xyz;
    o.viewNormal = cross(mul((float3x3)UNITY_MATRIX_MV, float3(1, 0, 0)), mul((float3x3)UNITY_MATRIX_MV, float3(0, 1, 0)));
    o.color = LiberaColor();
    o.current = LiberaFlipbookCurrent();
    o.next = LiberaFlipbookNext();
    o.times = float4(LiberaFlipbookBlend(), LiberaFramePosition(), LiberaFrameCount(), LiberaPhase());
    o.standard = float4(LiberaNormalizedAge(), LiberaAge(), LiberaLifetime(), LiberaRandom());
    o.custom0 = o.custom1 = o.custom2 = o.custom3 = float4(0, 0, 0, 0);
    o.particleIndex = float2(0, _LocalTime);
#if defined(UNITY_PROCEDURAL_INSTANCING_ENABLED)
    if (_UsePixelProgram != 0)
    {
        uint instance = LiberaSpriteInstance();
#if defined(LIBERA_GPU_SPRITE)
        uint slot = _LiberaSpriteSorted != 0u ? _LiberaSpriteSlots[instance] : instance / max(_LiberaSpriteParts, 1u);
        LiberaParticle p = LiberaParticle_LOAD(_LiberaParticles, _LiberaParticleBase + slot); // #278 pool slot
        o.custom0 = float4(LiberaParticleGetCustom0(p), LiberaParticleGetCustom1(p), LiberaParticleGetCustom2(p), 0);
        o.particleIndex.x = float(slot);
#else
        uint m = (_LiberaSpriteSorted != 0u ? _LiberaSpriteSlots[instance] : instance) * 5u;
        o.custom0 = _LiberaSpriteMaterial[m];
        o.custom1 = _LiberaSpriteMaterial[m + 1u];
        o.custom2 = _LiberaSpriteMaterial[m + 2u];
        o.custom3 = _LiberaSpriteMaterial[m + 3u];
        o.particleIndex = _LiberaSpriteMaterial[m + 4u].xy;
#endif
    }
#endif
    return o;
}

float4 LiberaSpritePixel(LiberaSpriteVaryings i, float2 uv)
{
    if (_UsePixelProgram == 0) return _MainTex.Sample(sampler_MainTex, uv);
    ParticleMaterialValues particle;
    particle.standard = i.standard;
    particle.color = i.color; // after the Render Graph, as in every engine (#300)
    particle.custom0 = i.custom0;
    particle.custom1 = i.custom1;
    particle.custom2 = i.custom2;
    particle.custom3 = i.custom3;
    particle.index = i.particleIndex.x;
    liberaPixelTime = i.particleIndex.y;
    particle.spriteCurrent = i.current;
    particle.spriteNext = i.next;
    particle.spriteTime = i.times;
    particle.view = LiberaSceneView(i.position, i.viewPosition);
    particle.lodFade = _LiberaLodFade;
    particle.normal = i.viewNormal;
    particle.toward = LiberaViewToward(i.viewPosition);
    LIBERA_SURFACE_AXES(particle, i.viewPosition)
    float4 value = EvaluatePixel(uv, particle);
    value.rgb *= _Emission;
    return value;
}

// What the built-in default material's alpha is multiplied by: 1 with both fades off (the default).
float LiberaBuiltInFade(LiberaSpriteVaryings i)
{
    if (_LiberaSoftDistance <= 0.0 && _LiberaCameraFade.y <= 0.0) return 1.0;
    float4 view = LiberaSceneView(i.position, i.viewPosition);
    float fade = 1.0;
    if (_LiberaSoftDistance > 0.0) fade *= saturate(view.x / _LiberaSoftDistance);
    if (_LiberaCameraFade.y > 0.0) fade *= saturate((view.y - _LiberaCameraFade.x) / _LiberaCameraFade.y);
    return fade;
}

float4 LiberaSpriteFragment(LiberaSpriteVaryings i) : SV_Target
{
    // A procedural material reads the flipbook itself (its Sprite Flipbook nodes, sprite-materials.md), as on
    // Unreal and Godot; it sees the quad uv with V = 0 at the top, as there (Unity's quad has V = 0 at the bottom).
    if (_UsePixelProgram != 0)
    {
        float4 pixel = LiberaSpritePixel(i, float2(i.uv.x, 1.0 - i.uv.y)) * i.color;
        pixel.a = LiberaSurfaceAlpha(pixel.a) * LiberaWater(i.position, i.viewPosition);
        return pixel;
    }
    float2 uvA, uvB;
    float blend;
    // Cell rects have a top-left origin; Unity uv has v up.
    LiberaFlipbookUV(float2(i.uv.x, 1.0 - i.uv.y), i.current, i.next, i.times.x, uvA, uvB, blend);
    uvA.y = 1.0 - uvA.y;
    uvB.y = 1.0 - uvB.y;
    // Without a pixel program the cells are plain texture reads. Calling LiberaSpritePixel here would inline the
    // pixel interpreter twice more, which made every Libera/Sprite variant take about 100 s to compile (#195).
    float4 value = _MainTex.Sample(sampler_MainTex, uvA);
    if (blend > 0.0) value = LiberaFlipbookMix(value, _MainTex.Sample(sampler_MainTex, uvB), blend);
    value *= i.color;
    value.a *= LiberaBuiltInFade(i) * LiberaWater(i.position, i.viewPosition);
    return value;
}
#if defined(UNIVERSAL_PIPELINE_CORE_INCLUDED)
// #343: the opaque scene's depth and normals, before it is shaded; only an opaque or masked material is there.
half4 LiberaSpriteDepth(LiberaSpriteVaryings i) : SV_Target
{
    if (_LiberaSurface >= 0.0) LiberaSpriteFragment(i);
    return i.position.z;
}
half4 LiberaSpriteNormals(LiberaSpriteVaryings i) : SV_Target
{
    if (_LiberaSurface >= 0.0) LiberaSpriteFragment(i);
    return LiberaSurfaceNormal(i.viewPosition);
}
#endif
#endif
