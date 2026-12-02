// Included before resource/state types. All UE-specific material behavior stays
// in this adapter. No fallback material/proxy and no per-generation asset load.
#include "LibraRibbonDirectMaterialShader.h"
IMPLEMENT_MATERIAL_SHADER_TYPE(, FLibraGpuRibbonMaterialPS,
    TEXT("/LibraGpu/Private/LibraGpuRibbonMaterial.usf"), TEXT("MainPS"), SF_Pixel);

struct FLibraGpuRibbonMaterialScope final
{
    // Engine strong refs survive every submitted consumer fence. No callback
    // into the approving module from the asynchronous retirement destructor.
    TStrongObjectPtr<UObject> Authority;
    TStrongObjectPtr<UObject> ProjectAuthority;
    TStrongObjectPtr<UObject> ContentAuthority;
    TStrongObjectPtr<UMaterialInterface> Material;
    TArray<TStrongObjectPtr<UMaterialInterface>> MaterialParents;
    // Owned by Material or MaterialParents, never an FMaterial ownership claim.
    UMaterial* BaseMaterial = nullptr;
    TStrongObjectPtr<ULibraGpuEffectAsset> Asset;
    TArray<TStrongObjectPtr<UTexture>> Textures;
    FLibraGpuRibbonMaterialApproval Approval;
    FLibraGpuRibbonDelivery Descriptor;
    FMaterialRenderProxy* Proxy = nullptr;
    bool bTwoSided = false;
    // RT-only after initialization. FMaterial refs are DEBUG lifetime tracking,
    // NOT ownership; the immutable cooked-host contract must keep it alive.
    // The shader map/RHI refs do own their respective resources. No PIE safety.
    TRefCountPtr<FMaterial> Resource;
    TRefCountPtr<FMaterialShaderMap> ShaderMap;
    FUniformBufferRHIRef UniformBuffer;
    FUniformBufferRHIRef UniformBufferVS;

    bool IsCurrent() const
    {
        return Approval.Epoch && Approval.Revision != 0 &&
            Approval.Epoch->GetRevision() == Approval.Revision;
    }
    bool MatchesOnGameThread() const
    {
        check(IsInGameThread());
        if (!(IsCurrent() && IsValid(Material.Get()) && IsValid(BaseMaterial) && IsValid(Authority.Get()) &&
            IsValid(ProjectAuthority.Get()) && IsValid(ContentAuthority.Get()) &&
            Proxy == Material->GetRenderProxy() &&
            BaseMaterial->StateId == Approval.MaterialStateId &&
            Material->GetPathName() == Approval.BindingValue))
        {
            return false;
        }
        // No per-frame chain allocation or texture enumeration. Explicit
        // ancestor pins also keep an old parent alive through retirement if
        // a sanctioned replacement pre-revokes this cooked scope.
        auto current = Material.Get();
        for (const auto& parent : MaterialParents)
        {
            const auto instance = Cast<UMaterialInstanceConstant>(current);
            if (!IsValid(instance) || !IsValid(parent.Get()) ||
                instance->Parent.Get() != parent.Get() || instance->bHasStaticPermutationResource)
            {
                return false;
            }
            current = parent.Get();
        }
        return current == BaseMaterial;
    }
    bool CaptureOnRenderThread(FRHICommandListBase& commands, ERHIFeatureLevel::Type featureLevel)
    {
        check(IsInRenderingThread() || IsInParallelRenderingThread());
        if (!IsCurrent() || !Proxy)
        {
            return false;
        }
        const auto resource = Proxy->GetMaterialNoFallback(featureLevel);
        const auto map = resource ? resource->GetRenderingThreadShaderMap() : nullptr;
        if (!resource || resource->GetFeatureLevel() != featureLevel || !map ||
            !resource->IsRenderingThreadShaderMapComplete() ||
            map->UsesWorldPositionOffset() || map->UsesPixelDepthOffset() ||
            map->NeedsSceneTextures() || map->NeedsGBuffer() || map->UsesGlobalDistanceField() ||
            map->UsesVertexInterpolator() || map->UsesDisplacement() ||
            !map->GetUniformExpressionSet().GetVTStacks().IsEmpty() ||
            !map->GetShader<FLibraGpuRibbonMaterialPS>().IsValid())
        {
            return false;
        }
#if WITH_EDITOR
        if (map->GetNumUsedUVScalars() > 2 || map->GetNumUsedCustomInterpolatorScalars() != 0)
        {
            return false;
        }
#endif
#if WITH_EDITOR
        const auto& id = map->GetShaderMapId();
        // Cooked shader-map IDs omit BaseMaterialId. Their trusted cooked
        // material approval must bind StateId; never invent it from a hash.
        if (!id.IsCookedId() && id.BaseMaterialId != Approval.MaterialStateId)
        {
            return false;
        }
#endif
        // This UE 5.8 overload uses GetMaterialNoFallback internally. Cache
        // initialization can wait for CPU RDG tasks, only once at scope start;
        // never call it from an RDG pass or the per-generation hot path.
        if (Proxy->UpdateUniformExpressionCacheIfNeeded(commands, featureLevel) != resource)
        {
            return false;
        }
        const auto& cache = Proxy->UniformExpressionCache[featureLevel];
        if (cache.CachedUniformExpressionShaderMap != map || !cache.UniformBuffer ||
            !cache.ParameterCollections.IsEmpty() || !cache.AllocatedVTs.IsEmpty())
        {
            return false;
        }
        Resource = const_cast<FMaterial*>(resource); // debug ref only, NOT an ownership pin
        ShaderMap = const_cast<FMaterialShaderMap*>(map);
        UniformBuffer = cache.UniformBuffer;
        UniformBufferVS = cache.UniformBufferVS;
        return IsCurrent();
    }
    bool CanDraw(ERHIFeatureLevel::Type featureLevel) const
    {
        check(IsInRenderingThread() || IsInParallelRenderingThread());
        if (!IsCurrent() || !Proxy || !Resource || !ShaderMap ||
            Resource->GetFeatureLevel() != featureLevel ||
            Proxy->GetMaterialNoFallback(featureLevel) != Resource.GetReference() ||
            Resource->GetRenderingThreadShaderMap() != ShaderMap.GetReference() ||
            !Resource->IsRenderingThreadShaderMapComplete())
        {
            return false;
        }
        // This is UE LIVE binding, not an immutable uniform-data snapshot.
        // RecacheAllMaterialUniformExpressions(false), e.g. for anisotropy/LOD
        // bias, updates the same UBs and legitimately changes the cache serial.
        // Accept that UE-managed update; still reject resource/map/UB replacement.
        const auto& cache = Proxy->UniformExpressionCache[featureLevel];
        return cache.CachedUniformExpressionShaderMap == ShaderMap.GetReference() &&
            cache.UniformBuffer == UniformBuffer && cache.UniformBufferVS == UniformBufferVS &&
            cache.ParameterCollections.IsEmpty() && cache.AllocatedVTs.IsEmpty() &&
            IsCurrent();
    }
};
