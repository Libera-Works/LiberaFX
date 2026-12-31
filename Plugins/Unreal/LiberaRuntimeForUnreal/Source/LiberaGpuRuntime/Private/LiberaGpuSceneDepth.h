// Scene Depth for GPU particles (docs/design/world-layers.md W7c): the view's depth after the
// base pass becomes a linear view-depth texture, which programs read through their SceneDepth
// slot (ops 55/56) on the next simulation step.
#pragma once

#include "LiberaGpuShaders.h"

class FLiberaSceneDepthLinearizeCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLiberaSceneDepthLinearizeCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaSceneDepthLinearizeCS, FGlobalShader);
    // Generated from Core/Shared/Shaders/SceneDepth (scene-depth).
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, LiberaSceneDepthDepth)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, LiberaSceneDepthOutput)
        SHADER_PARAMETER(FUintVector4, LiberaSceneDepthSize)
        SHADER_PARAMETER(FVector4f, LiberaSceneDepthTransform)
        SHADER_PARAMETER(FVector4f, LiberaSceneDepthFlags)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

// The latest captured view (render thread only). Texture: R32F linear view depth in Unreal
// units, 0 where nothing was drawn.
struct FLiberaGpuSceneDepth
{
    TRefCountPtr<IPooledRenderTarget> Texture;
    // World to view, column convention (view x right, y up, z forward), Unreal units.
    FMatrix WorldToView = FMatrix::Identity;
    // Both negative: the view has no perspective (#627).
    float P00 = 0;
    float P11 = 0;
    bool IsValid() const { return Texture.IsValid() && P00 * P11 > 0; }
};

// Unreal's own depth transform (InvDeviceZToWorldZTransform) knows both kinds of view; the numbers carry the mark.
inline float LiberaSceneDepthMark(const FMatrix& viewToClip) { return viewToClip.M[2][3] == 0 ? -1.0f : 1.0f; }

// Linearizes deviceDepth (the view rect of a scene depth texture) into capture.Texture.
void LiberaCaptureSceneDepth(FRDGBuilder& graph, const FSceneView& view, FRDGTextureRef deviceDepth, FLiberaGpuSceneDepth& capture);

// The four field-mapping rows of a SceneDepth slot: effect space to view rows, then
// (P00, P11, depth scale, 1 / width). All zero (no depth, nothing collides) when invalid.
// #144 stage 5: effectToWorld is relative to the instance origin hostOrigin (host world), added in double.
void LiberaSceneDepthMapping(const FLiberaGpuSceneDepth& capture, const FMatrix44f& effectToWorld, const FVector& hostOrigin,
    FVector4f* rows);
