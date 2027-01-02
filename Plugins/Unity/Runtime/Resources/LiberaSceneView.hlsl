// Soft particles (docs/design/soft-particles.md): the scene around a Procedural Material pixel, the view field of
// ParticleMaterialValues. Included after the pipeline include (URP Core.hlsl or UnityCG.cginc), which provide
// _ScreenParams and _ZBufferParams. The camera depth texture is read only when LiberaFxSoftParticles marks it ready
// (_LiberaSceneDepthReady): otherwise the scene counts as far and Depth Fade is 1.
#ifndef LIBERA_SCENE_VIEW_INCLUDED
#define LIBERA_SCENE_VIEW_INCLUDED
#if defined(UNIVERSAL_PIPELINE_CORE_INCLUDED)
// URP: its declaration (a texture array per eye under XR single-pass instancing) and LoadSceneDepth, read at the
// fragment's own pixel: SV_POSITION.xy is a pixel of the camera target, which the depth texture matches, so URP's
// render scale and dynamic resolution need no uv scaling (_ScreenParams is the unscaled size there).
#include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/DeclareDepthTexture.hlsl"
#else
#if defined(UNITY_STEREO_INSTANCING_ENABLED) || defined(UNITY_STEREO_MULTIVIEW_ENABLED)
Texture2DArray<float4> _CameraDepthTexture; // one picture for each eye
#define LIBERA_EYE_UV(uv) float3(uv, unity_StereoEyeIndex)
#else
Texture2D<float4> _CameraDepthTexture;
#define LIBERA_EYE_UV(uv) uv
#endif
SamplerState libera_point_clamp_sampler;
#endif
#include "LiberaSurface.hlsl"
#include "LiberaWaterFade.hlsl"
float _LiberaSceneDepthReady;
// Where a pixel of this camera (0..1) lies in a picture that was drawn into a texture, as the depth and the water are. Direct3D, Metal and
// Vulkan turn such a picture over, but not that of a camera which draws on the screen itself: no HDR, MSAA or post process.
float2 LiberaPicturePart(float2 part)
{
#if UNITY_UV_STARTS_AT_TOP
    if (_ProjectionParams.x > 0.0) part.y = 1.0 - part.y;
#endif
    return part;
}
// 1 / the effect's units per metre (#162), set with the procedural material binding; 0 (unset) counts as 1.
float _LiberaMetresPerUnit;
// x: how far the scene's depth lies behind the pixel along the view axis, y: the pixel's camera distance, in metres.
// svPosition is the fragment's SV_POSITION, viewPosition its view-space position in Unity units (z toward -forward).
float4 LiberaSceneView(float4 svPosition, float3 viewPosition)
{
    float behind = 65504.0;
    if (_LiberaSceneDepthReady > 0.5 && !LiberaSurfaceSolid())
    {
#if defined(UNIVERSAL_PIPELINE_CORE_INCLUDED)
        float raw = LoadSceneDepth(uint2(svPosition.xy));
#else
        float2 uv = LiberaPicturePart(svPosition.xy / _ScreenParams.xy);
        float raw = _CameraDepthTexture.SampleLevel(libera_point_clamp_sampler, LIBERA_EYE_UV(uv), 0).r;
#endif
        float scene = 1.0 / (_ZBufferParams.z * raw + _ZBufferParams.w);
        if (unity_OrthoParams.w > 0.5) // without perspective the depth grows evenly from the near plane to the far one
        {
#if UNITY_REVERSED_Z
            raw = 1.0 - raw;
#endif
            scene = lerp(_ProjectionParams.y, _ProjectionParams.z, raw);
        }
        behind = max(scene + viewPosition.z, 0.0);
    }
    float metres = _LiberaMetresPerUnit > 0.0 ? _LiberaMetresPerUnit : 1.0;
    return float4(behind < 65504.0 ? behind * metres : behind, length(viewPosition) * metres, 0.0, 0.0);
}
// #470: what the water of a Fluid 3D in front of the pixel leaves of a translucent one.
float LiberaWater(float4 svPosition, float3 viewPosition)
{
    if (LiberaSurfaceSolid()) return 1.0;
#if defined(UNIVERSAL_PIPELINE_CORE_INCLUDED)
    float2 size = GetScaledScreenParams().xy;
#else
    float2 size = _ScreenParams.xy;
#endif
    return LiberaWaterRead(LiberaPicturePart(svPosition.xy / size), viewPosition, _LiberaMetresPerUnit > 0.0 ? _LiberaMetresPerUnit : 1.0);
}
// The last two members of ParticleMaterialValues, in view space (#410): the mesh's normal, and the way to the camera.
float3 LiberaViewNormal(float3 normal) { return mul((float3x3)UNITY_MATRIX_V, mul(normal, (float3x3)unity_WorldToObject)); }
float3 LiberaViewToward(float3 viewPosition) { return unity_OrthoParams.w > 0.5 ? float3(0.0, 0.0, 1.0) : -viewPosition; }
// For Surface Normal (#490), in view space too: LIBERA's axes of the world, which are Unity's, the camera's, which are those of view space, and the plane of the triangle. Only in a pixel shader.
#define LIBERA_SURFACE_AXES(particle, viewPosition) \
    particle.axisX = UNITY_MATRIX_V._m00_m10_m20; particle.axisY = UNITY_MATRIX_V._m01_m11_m21; particle.axisZ = UNITY_MATRIX_V._m02_m12_m22; \
    particle.cameraX = float3(1, 0, 0); particle.cameraY = float3(0, 1, 0); particle.cameraZ = float3(0, 0, 1); \
    particle.acrossX = ddx(viewPosition); particle.acrossY = ddy(viewPosition);
#endif
