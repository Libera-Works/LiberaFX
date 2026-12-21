// #343 (docs/design/opaque-masked.md): what a Procedural Material's Blend does in Unity's material shaders. The rule itself is
// Shared/Shaders/Procedural/Surface.lsl (in LiberaPixelProgram.hlsl, included before this file).
#ifndef LIBERA_SURFACE_INCLUDED
#define LIBERA_SURFACE_INCLUDED
// -2 Alpha or Additive, -1 Opaque, else a masked material's cutoff (LiberaFxSharedMaterials.Surface).
float _LiberaSurface;
// Drawn with the opaque scene: the pixel does not read the scene's depth, which is not complete then.
bool LiberaSurfaceSolid() { return _LiberaSurface > -1.5; }
// The alpha the pixel is blended with; a masked material leaves the pixel out below its cutoff.
float LiberaSurfaceAlpha(float opacity)
{
    if (LiberaSurfaceCut(saturate(opacity), _LiberaSurface)) discard;
    return LiberaSurfaceOpacity(opacity, _LiberaSurface);
}
// URP's depth and normal passes draw the opaque scene before it is shaded (SSAO, depth priming, a depth texture made
// early). viewPosition: the pixel's view-space position; the normal is the drawn triangle's, toward the camera.
#if defined(UNIVERSAL_PIPELINE_CORE_INCLUDED)
half4 LiberaSurfaceNormal(float3 viewPosition)
{
    float3 normal = normalize(cross(ddy(viewPosition), ddx(viewPosition)));
    normal = TransformViewToWorldDir(dot(normal, viewPosition) > 0.0 ? -normal : normal, true);
#if defined(_GBUFFER_NORMALS_OCT)
    float2 packed = saturate(PackNormalOctQuadEncode(normal) * 0.5 + 0.5);
    return half4(PackFloat2To888(packed), 0.0);
#else
    return half4(normal, 0.0);
#endif
}
#endif
#endif
