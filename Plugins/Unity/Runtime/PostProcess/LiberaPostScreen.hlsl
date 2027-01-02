// What every material of the screen shares (#526): the engine's picture and the values of the camera (LiberaFxPostProcessValues).
#ifndef LIBERA_POST_SCREEN_INCLUDED
#define LIBERA_POST_SCREEN_INCLUDED
#ifdef LIBERA_POST_BUILTIN
#include "UnityCG.cginc"
#define TEXTURE2D(name) Texture2D name
#define SAMPLE_TEXTURE2D_LOD(name, state, uv, level) name.SampleLevel(state, uv, level)
#define SAMPLE_TEXTURE2D_X_LOD(name, state, uv, level) name.SampleLevel(state, uv, level)
#define _BlitTexture _MainTex
#define _BlitTexture_TexelSize _MainTex_TexelSize
Texture2D _MainTex;
float4 _MainTex_TexelSize;
SamplerState sampler_LinearClamp;
struct Varyings { float4 positionCS : SV_POSITION; float2 texcoord : TEXCOORD0; };
Varyings Vert(appdata_img input)
{
    Varyings output;
    output.positionCS = UnityObjectToClipPos(input.vertex);
    output.texcoord = input.texcoord;
    return output;
}
#define LIBERA_POST_EYE(input)
#else
#include "Packages/com.unity.render-pipelines.core/ShaderLibrary/Common.hlsl"
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
#include "Packages/com.unity.render-pipelines.core/Runtime/Utilities/Blit.hlsl"
#define LIBERA_POST_EYE(input) UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(input)
#endif
// The scene's depth as the radial blur reads it (#556): uv with V down.
#ifdef LIBERA_POST_BUILTIN
Texture2D _CameraDepthTexture;
#else
TEXTURE2D_X_FLOAT(_CameraDepthTexture);
#endif
SamplerState sampler_PointClamp_LiberaDepth;
#define LIBERA_SCENE_DEPTH(uv) SAMPLE_TEXTURE2D_X_LOD(_CameraDepthTexture, sampler_PointClamp_LiberaDepth, float2((uv).x, 1.0 - (uv).y), 0).x
#include "../Resources/LiberaPostModules.hlsl"

TEXTURE2D(_LiberaDistortion);
float _LiberaDistortionStrength;
float _LiberaRadialBlurStrength;
float4 _LiberaRadialBlurCenter;
float _LiberaChromaticAberrationStrength;
float _LiberaNegativeStrength;
float _LiberaVignetteStrength;
float4 _LiberaFlashColor;

TEXTURE2D(_LiberaRadialBlur);
float4 _LiberaRadialBlurLook; // opacity, taps
float4 _LiberaRadialBlurDepthRead;

// 0 to 1 over the view, V down, as the functions want it.
float2 LiberaScreenUv(Varyings input) { return float2(input.texcoord.x, 1.0 - input.texcoord.y); }

float4 LiberaDistortionAt(float2 uv) { return SAMPLE_TEXTURE2D_LOD(_LiberaDistortion, sampler_LinearClamp, float2(uv.x, 1.0 - uv.y), 0); }

float4 LiberaDistortion(float2 uv)
{
    float4 here = LiberaDistortionAt(uv);
    float2 from = LiberaPostDistortionFrom(uv, here.rg * _LiberaDistortionStrength);
    return LiberaPostDistortion(uv, from, here.b, LiberaDistortionAt(from).b);
}

// The buffer's first row is the top of the view (LiberaFxRadialBlur).
// The grain counts pixels from the top as in every engine; SV_POSITION counts from the bottom in a pass that draws into a texture.
float4 LiberaRadialBlur(float2 uv)
{
    return LiberaPostRadialBlurAlong(uv, uv * _BlitTexture_TexelSize.zw, SAMPLE_TEXTURE2D_LOD(_LiberaRadialBlur, sampler_LinearClamp, uv, 0), _LiberaRadialBlurLook.x,
        _LiberaRadialBlurLook.y, _LiberaRadialBlurDepthRead.xyz);
}
#endif
