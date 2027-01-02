// The shadow pass of LIBERA FX's materials (#647, Cast Shadows of the renderer's card): an opaque or masked one in the shadow map of a light, with
// Unity's own bias. After vert and frag; only solid materials have the pass (LiberaFxSharedMaterials.Blended).
#if defined(UNIVERSAL_PIPELINE_CORE_INCLUDED)
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Shadows.hlsl"
float3 _LightDirection;
float3 _LightPosition;
float4 LiberaShadowClip(float3 world, float3 normal)
{
#if defined(_CASTING_PUNCTUAL_LIGHT_SHADOW)
    float3 toward = normalize(_LightPosition - world);
#else
    float3 toward = _LightDirection;
#endif
    float4 clip = TransformWorldToHClip(ApplyShadowBias(world, normal, toward));
#if UNITY_REVERSED_Z
    clip.z = min(clip.z, clip.w * UNITY_NEAR_CLIP_VALUE);
#else
    clip.z = max(clip.z, clip.w * UNITY_NEAR_CLIP_VALUE);
#endif
    return clip;
}
#else
float4 LiberaShadowClip(float3 world, float3 normal)
{
    if (unity_LightShadowBias.z != 0.0)
    {
        float along = dot(normal, normalize(UnityWorldSpaceLightDir(world)));
        world -= normal * (unity_LightShadowBias.z * sqrt(1.0 - along * along));
    }
    return UnityApplyLinearShadowBias(mul(UNITY_MATRIX_VP, float4(world, 1.0)));
}
#endif
Pixel shadowVert(Vertex input)
{
    Pixel output = vert(input);
    float3 normal = mul((float3x3)UNITY_MATRIX_I_V, output.normal);
    output.position = LiberaShadowClip(mul(UNITY_MATRIX_I_V, float4(output.view, 1.0)).xyz, normal / max(length(normal), 0.000001));
    return output;
}
half4 shadow(Pixel input) : SV_Target { UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(input); if (_LiberaSurface >= 0.0) frag(input); return 0; }
