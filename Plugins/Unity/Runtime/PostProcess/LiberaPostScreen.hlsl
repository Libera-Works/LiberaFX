// What every material of the screen shares (#526): the engine's picture and the values of the camera (LiberaFxPostProcessValues).
#ifndef LIBERA_POST_SCREEN_INCLUDED
#define LIBERA_POST_SCREEN_INCLUDED
#ifdef LIBERA_POST_BUILTIN
#include "UnityCG.cginc"
#define TEXTURE2D(name) Texture2D name
#define SAMPLE_TEXTURE2D_LOD(name, state, uv, level) name.SampleLevel(state, uv, level)
#define SAMPLE_TEXTURE2D_X_LOD(name, state, uv, level) name.SampleLevel(state, uv, level)
#define _BlitTexture _MainTex
Texture2D _MainTex;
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
#include "../Resources/LiberaPostModules.hlsl"

TEXTURE2D(_LiberaDistortion);
float _LiberaDistortionStrength;
float _LiberaRadialBlurStrength;
float4 _LiberaRadialBlurCenter;
float _LiberaChromaticAberrationStrength;
float _LiberaNegativeStrength;
float _LiberaVignetteStrength;
float4 _LiberaFlashColor;

// 0 to 1 over the view, V down, as the functions want it.
float2 LiberaScreenUv(Varyings input) { return float2(input.texcoord.x, 1.0 - input.texcoord.y); }

float2 LiberaDistortion(float2 uv)
{
    return SAMPLE_TEXTURE2D_LOD(_LiberaDistortion, sampler_LinearClamp, float2(uv.x, 1.0 - uv.y), 0).rg * _LiberaDistortionStrength;
}
#endif
