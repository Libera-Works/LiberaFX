// LIBERA FX sprite instances for a Unity material shader (built-in RP or URP), docs/design/sprite-materials.md.
// A sprite is the built-in unit quad (corners at +-0.5 in x/y, normal -z, uv (0,0) bottom left) drawn once
// per particle (and per composition part) by procedural instancing, for CPU and GPU sprites alike. To draw
// sprites with an Engine Material, its shader adds:
//
//   #pragma multi_compile_instancing
//   #pragma instancing_options procedural:LiberaSpriteSetup
//   #include "UnityCG.cginc"            (URP: Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl)
//   #include "LiberaSprite.hlsl"        (after the pipeline include)
//
// and this line in its Properties. Without it LIBERA FX cannot know that the shader reads the rows below, and draws plain sprites:
// no particle colour, no flipbook and no material parameters.
//
//   [HideInInspector] _LiberaReadsSpriteInstances("", Float) = 1
//
// and UNITY_SETUP_INSTANCE_ID(v) in the vertex function before using the object transform (and in the
// fragment function, with UNITY_VERTEX_INPUT_INSTANCE_ID passed on, to read the helpers there).
// For XR that draws both eyes in one pass it also needs Unity's UNITY_VERTEX_OUTPUT_STEREO, UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o) and
// UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i), as LiberaGpuModelUnlit.shader shows.
// The helpers then read the instance's custom data:
//   LiberaColor()                      channels 0-3, the Render Graph color
//   LiberaChannel(c)                   one system channel 0-19
//   LiberaFlipbookUV(uv, a, b, blend)  the two cell coordinates of the quad uv and their blend
//   LiberaFlipbookSample(tex, s, uv)   the flipbook sample of a texture (both cells mixed)
//   LiberaAge(), LiberaNormalizedAge(), LiberaLifetime(), LiberaRandom(),
//   LiberaFramePosition(), LiberaFrameCount(), LiberaPhase()
// Instances that were never written (dead GPU slots) have zero rows: their triangles collapse.
#ifndef LIBERA_SPRITE_INCLUDED
#define LIBERA_SPRITE_INCLUDED
#include "LiberaSpriteMaterial.hlsl"
#include "LiberaInstanceLayout.generated.hlsl"

#if defined(UNITY_PROCEDURAL_INSTANCING_ENABLED)
// Four float4 per instance: affine rows 0-2 (object to world) and the colour.
StructuredBuffer<float4> _LiberaSpriteInstances;
// Four float4 per instance: channels 4-7, 8-11, 12-15 and 16-19.
StructuredBuffer<float4> _LiberaSpriteCustom;
static float4 liberaSpriteColor = float4(1, 1, 1, 1);
static float4 liberaSpriteCustom0 = float4(0, 0, 1, 1);
static float4 liberaSpriteCustom1 = float4(0, 0, 1, 1);
static float4 liberaSpriteCustom2 = float4(0, 0, 1, 0);
static float4 liberaSpriteCustom3 = float4(0, 0, 0, 0);
static uint liberaSpriteInstance = 0u;

void LiberaSpriteSetup()
{
    uint index = unity_InstanceID * LiberaInstance_ROWS;
    liberaSpriteInstance = unity_InstanceID;
    float4 r0 = _LiberaSpriteInstances[index + LiberaInstance_Transform0];
    float4 r1 = _LiberaSpriteInstances[index + LiberaInstance_Transform1];
    float4 r2 = _LiberaSpriteInstances[index + LiberaInstance_Transform2];
    liberaSpriteColor = _LiberaSpriteInstances[index + LiberaInstance_Color];
    uint channels = unity_InstanceID * LiberaSpriteChannels_ROWS;
    liberaSpriteCustom0 = _LiberaSpriteCustom[channels + LiberaSpriteChannels_RectCurrent];
    liberaSpriteCustom1 = _LiberaSpriteCustom[channels + LiberaSpriteChannels_RectNext];
    liberaSpriteCustom2 = _LiberaSpriteCustom[channels + LiberaSpriteChannels_Flipbook];
    liberaSpriteCustom3 = _LiberaSpriteCustom[channels + LiberaSpriteChannels_Particle];
    unity_ObjectToWorld = float4x4(r0, r1, r2, float4(0, 0, 0, 1));
    // The inverse affine (adjugate over determinant); zero for zero rows.
    float3x3 m = float3x3(r0.xyz, r1.xyz, r2.xyz);
    float3 c0 = cross(m[1], m[2]), c1 = cross(m[2], m[0]), c2 = cross(m[0], m[1]);
    float det = dot(m[0], c0);
    float3x3 inverse = abs(det) > 1e-20 ? transpose(float3x3(c0, c1, c2)) / det : (float3x3)0;
    float3 t = -mul(inverse, float3(r0.w, r1.w, r2.w));
    unity_WorldToObject = float4x4(float4(inverse[0], t.x), float4(inverse[1], t.y), float4(inverse[2], t.z),
        float4(0, 0, 0, 1));
}
#else
void LiberaSpriteSetup() {}
static const float4 liberaSpriteColor = float4(1, 1, 1, 1);
static const float4 liberaSpriteCustom0 = float4(0, 0, 1, 1);
static const float4 liberaSpriteCustom1 = float4(0, 0, 1, 1);
static const float4 liberaSpriteCustom2 = float4(0, 0, 1, 0);
static const float4 liberaSpriteCustom3 = float4(0, 0, 0, 0);
static const uint liberaSpriteInstance = 0u;
#endif

float4 LiberaColor() { return liberaSpriteColor; }
uint LiberaSpriteInstance() { return liberaSpriteInstance; }

float LiberaChannel(uint channel)
{
    if (channel < 4u) return liberaSpriteColor[channel];
    if (channel < 8u) return liberaSpriteCustom0[channel - 4u];
    if (channel < 12u) return liberaSpriteCustom1[channel - 8u];
    if (channel < 16u) return liberaSpriteCustom2[channel - 12u];
    if (channel < 20u) return liberaSpriteCustom3[channel - 16u];
    return 0.0;
}

float4 LiberaFlipbookCurrent() { return LiberaFlipbookRect(liberaSpriteCustom0); }
float4 LiberaFlipbookNext() { return LiberaFlipbookRect(liberaSpriteCustom1); }
float LiberaFlipbookBlend() { return liberaSpriteCustom2.x; }
float LiberaFramePosition() { return liberaSpriteCustom2.y; }
float LiberaFrameCount() { return liberaSpriteCustom2.z; }
float LiberaPhase() { return liberaSpriteCustom2.w; }
float LiberaAge() { return liberaSpriteCustom3.x; }
float LiberaNormalizedAge() { return liberaSpriteCustom3.y; }
float LiberaLifetime() { return liberaSpriteCustom3.z; }
float LiberaRandom() { return liberaSpriteCustom3.w; }

// The two cell coordinates of a quad uv (Unity convention, v up) and the blend between them. Cell rects
// have a top-left origin, so v is flipped into and out of the shared helper.
void LiberaFlipbookUV(float2 uv, out float2 uvA, out float2 uvB, out float blend)
{
    LiberaFlipbookUV(float2(uv.x, 1.0 - uv.y), LiberaFlipbookCurrent(), LiberaFlipbookNext(), LiberaFlipbookBlend(), uvA, uvB, blend);
    uvA.y = 1.0 - uvA.y;
    uvB.y = 1.0 - uvB.y;
}

// The flipbook sample of tex at a quad uv: the current cell, mixed with the next one by the blend.
float4 LiberaFlipbookSample(Texture2D tex, SamplerState state, float2 uv)
{
    float2 uvA, uvB;
    float blend;
    LiberaFlipbookUV(uv, uvA, uvB, blend);
    float4 a = tex.Sample(state, uvA);
    return blend > 0.0 ? LiberaFlipbookMix(a, tex.Sample(state, uvB), blend) : a;
}
#endif
