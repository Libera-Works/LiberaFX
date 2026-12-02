// UNCONNECTED DEV prototype, not a playback capability or asset/approval format.
// Physical capture ignores streaming reference replacement; never install it
// in cooked Begin/MaterialScene. See GPU-RIBBON-MATERIAL-BINDINGS-PRIVATE.txt.
#if !WITH_DEV_AUTOMATION_TESTS
#error The incomplete material-binding prototype is restricted to DEV automation fixtures.
#endif
#include "SceneInterface.h"

namespace LibraGpuPrivate
{
    struct FCapturedRibbonTexture final
    {
        const FRHITexture* Reference = nullptr; // Equality key only, never dereferenced.
        FTextureRHIRef Texture;
    };

    static bool freezeRibbonUniformResources(TArrayView<uint8> bytes,
        TConstArrayView<FRHIUniformBufferResource> resources,
        TConstArrayView<FCapturedRibbonTexture> textures,
        TArray<TRefCountPtr<FRHIResource>>& pins)
    {
        for (const auto& member : resources)
        {
            if (uint64(member.MemberOffset) + sizeof(void*) > uint64(bytes.Num()))
            {
                return false;
            }
            auto address = bytes.GetData() + member.MemberOffset;
            if (member.MemberType == UBMT_TEXTURE)
            {
                auto reference = static_cast<FRHITexture*>(nullptr);
                FMemory::Memcpy(&reference, address, sizeof(reference));
                const auto captured = textures.FindByPredicate([reference](const FCapturedRibbonTexture& texture)
                {
                    return texture.Reference == reference;
                });
                if (!reference || !captured || !captured->Texture)
                {
                    return false; // Includes UE's silent white/default-texture substitution.
                }
                auto physical = captured->Texture.GetReference();
                FMemory::Memcpy(address, &physical, sizeof(physical));
                pins.Emplace(physical); // Also retain before deferred RHI UB creation executes.
            }
            else if (member.MemberType == UBMT_SAMPLER)
            {
                auto sampler = static_cast<FRHISamplerState*>(nullptr);
                FMemory::Memcpy(&sampler, address, sizeof(sampler));
                if (!sampler)
                {
                    return false;
                }
                pins.Emplace(sampler);
            }
            else
            {
                return false; // No VT, SRV/UAV, collections, RDG or nested resource fallback.
            }
        }
        return true;
    }

#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
    static bool compactRibbonUniformBytes(TArrayView<uint8> destination,
        TConstArrayView<uint8> source, const FCompactUniformExpressionSet& compact)
    {
        for (const auto& segment : compact.CompactionSegments)
        {
            if (uint64(segment.SrcOffset) + segment.SizeToCopy > uint64(source.Num()) ||
                uint64(segment.DestOffset) + segment.SizeToCopy > uint64(destination.Num()))
            {
                return false;
            }
            FMemory::Memcpy(destination.GetData() + segment.DestOffset,
                source.GetData() + segment.SrcOffset, segment.SizeToCopy);
        }
        return true;
    }
#endif

    // Used only while standard FMaterialShader bindings are extracted.
    // No parent pointer, parameter forwarding, registration or recache.
    class FCapturedRibbonUniformProxy final : public FMaterialRenderProxy
    {
    public:
        explicit FCapturedRibbonUniformProxy(const FMaterial* resource)
            : FMaterialRenderProxy(TEXT("LibraGpu.CapturedRibbonUniforms")), Resource(resource)
        {
        }
        const FMaterial* GetMaterialNoFallback(ERHIFeatureLevel::Type) const override
        {
            return Resource;
        }
        const FMaterialRenderProxy* GetFallback(ERHIFeatureLevel::Type) const override
        {
            return nullptr;
        }
        bool GetParameterValue(EMaterialParameterType, const FHashedMaterialParameterInfo&,
            FMaterialParameterValue&, const FMaterialRenderContext&) const override
        {
            return false;
        }
    private:
        const FMaterial* Resource;
    };
}

struct FLibraGpuRibbonMaterialBindings final
{
    explicit FLibraGpuRibbonMaterialBindings(std::shared_ptr<FLibraGpuRibbonMaterialScope> source)
        : Source(std::move(source))
    {
    }
    // First field destroyed last. CAUTION: the scope's TRefCountPtr<FMaterial>
    // is a DEBUG lifetime reference, not ownership of FMaterialResource.
    // This prototype is NOT safe for mutable PIE/recompiled materials.
    const std::shared_ptr<FLibraGpuRibbonMaterialScope> Source;
    TArray<TRefCountPtr<FRHIResource>> ResourcePins;
    FUniformBufferRHIRef Uniform, UniformVS;
    FPixelShaderRHIRef PixelRHI;
    TShaderRef<FLibraGpuRibbonMaterialPS> PixelShader;
    TArray<FRHIShaderParameterResource> Parameters, BindlessParameters;
    ERHIFeatureLevel::Type FeatureLevel = ERHIFeatureLevel::Num;
    bool Ready = false;

    bool MatchesShader(ERHIFeatureLevel::Type featureLevel) const
    {
        check(IsInRenderingThread() || IsInParallelRenderingThread());
        // NOT safe for PIE: Source->Resource is not an owning pin and can be
        // explicitly deleted by UE during recompile, despite TRefCountPtr.
        return Ready && Source && Source->IsCurrent() && FeatureLevel == featureLevel &&
            Source->Resource && Source->ShaderMap && PixelRHI &&
            Source->Resource->GetRenderingThreadShaderMap() == Source->ShaderMap.GetReference() &&
            Source->Resource->IsRenderingThreadShaderMapComplete();
    }

    bool Capture(FRHICommandListImmediate& commands, const FSceneInterface* scene, FString& error)
    {
        check(IsInRenderingThread());
        if (Ready || !scene || !Source || !Source->CanDraw(scene->GetFeatureLevel()) ||
            !Source->ShaderMap->IsValidForRendering())
        {
            error = TEXT("Material binding capture requires a fresh, current initialized material.");
            return false;
        }
        FeatureLevel = scene->GetFeatureLevel();
        const auto& expressions = Source->ShaderMap->GetUniformExpressionSet();
        const auto layout = Source->ShaderMap->GetUniformBufferLayout();
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
        const auto layoutVS = Source->ShaderMap->GetUniformBufferLayoutVS();
        const auto compact = expressions.GetCompactUniformsVS();
#endif
        // Source->CanDraw already rejected parameter collections.
        if (!layout || layout->ConstantBufferSize > 65536 || layout->ConstantBufferSize % 16 != 0 ||
            !expressions.GetVTStacks().IsEmpty() || expressions.GetNumTextureCollections() != 0 ||
            !expressions.GetMaterialCacheTagStacks().IsEmpty())
        {
            error = TEXT("Captured material supports ordinary Texture2D/sampler uniforms only; no VT, collections or material-cache tags.");
            return false;
        }
        auto textures = TArray<LibraGpuPrivate::FCapturedRibbonTexture>{};
        for (const auto& pin : Source->Textures)
        {
            const auto image = pin.Get();
            const auto resource = image ? image->GetResource() : nullptr; // UE RT-safe API.
            if (!resource || !resource->IsInitialized() || !resource->TextureRHI ||
                !image->TextureReference.TextureReferenceRHI ||
                resource->TextureRHI->GetDesc().Dimension != ETextureDimension::Texture2D
#if WITH_EDITOR
                || resource->IsProxy()
#endif
                )
            {
                error = TEXT("Material texture is missing, uninitialized or an editor placeholder; no substitute.");
                return false;
            }
            // Do NOT read FRHITextureReference::GetReferencedTexture on RT:
            // RHIUpdateTextureReference can mutate it on the RHI thread.
            textures.Add({image->TextureReference.TextureReferenceRHI.GetReference(), resource->TextureRHI});
        }
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
        const auto size = uint64(layout->ConstantBufferSize) + uint64(expressions.GetTemporaryBufferSize()) * 16;
#else
        const auto size = uint64(layout->ConstantBufferSize);
#endif
        if (size > 1024 * 1024)
        {
            error = TEXT("Material uniform capture exceeds its bounded CPU scratch size.");
            return false;
        }
        auto bytes = TArray<uint8, TAlignedHeapAllocator<SHADER_PARAMETER_STRUCT_ALIGNMENT>>{};
        bytes.SetNumZeroed(int32(FMath::Max<uint64>(size, SHADER_PARAMETER_STRUCT_ALIGNMENT)));
        auto proxy = LibraGpuPrivate::FCapturedRibbonUniformProxy(Source->Resource.GetReference());
        auto& cache = proxy.UniformExpressionCache[FeatureLevel];
        const auto context = FMaterialRenderContext(Source->Proxy, *Source->Resource, nullptr);
        // UE's exported CPU evaluator, not GPU readback or a live-cache copy.
        expressions.FillUniformBuffer(context, cache, layout, bytes.GetData(), bytes.Num());
        if (!LibraGpuPrivate::freezeRibbonUniformResources(
            MakeArrayView(bytes.GetData(), int32(layout->ConstantBufferSize)), layout->Resources,
            textures, ResourcePins))
        {
            error = TEXT("Material uniforms contain an unregistered/default texture, invalid sampler or unsupported resource type.");
            return false;
        }
        Uniform = RHICreateUniformBuffer(bytes.GetData(), layout, UniformBuffer_MultiFrame);
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
        if (compact && !compact->CompactionSegments.IsEmpty())
        {
            // CompactUniformBuffer is not ENGINE_API in UE5.8. Copy its public
            // layout segments with bounds checks; no dependency on a private symbol.
            auto vertexBytes = TArray<uint8, TAlignedHeapAllocator<SHADER_PARAMETER_STRUCT_ALIGNMENT>>{};
            if (!layoutVS || layoutVS->ConstantBufferSize == 0 || layoutVS->ConstantBufferSize > 65536 ||
                layoutVS->ConstantBufferSize % 16 != 0)
            {
                error = TEXT("Material vertex-uniform compaction layout is unsupported.");
                return false;
            }
            vertexBytes.SetNumZeroed(int32(layoutVS->ConstantBufferSize));
            if (!LibraGpuPrivate::compactRibbonUniformBytes(
                MakeArrayView(vertexBytes.GetData(), vertexBytes.Num()),
                MakeArrayView(static_cast<const uint8*>(bytes.GetData()), int32(layout->ConstantBufferSize)), *compact))
            {
                error = TEXT("Material vertex-uniform compaction exceeds its captured buffers.");
                return false;
            }
            UniformVS = RHICreateUniformBuffer(vertexBytes.GetData(), layoutVS, UniformBuffer_MultiFrame);
        }
        if (!Uniform || (compact && !compact->CompactionSegments.IsEmpty() && !UniformVS))
#else
        if (!Uniform)
#endif
        {
            error = TEXT("Independent material uniform-buffer creation failed.");
            return false;
        }
        cache.CachedUniformExpressionShaderMap = Source->ShaderMap.GetReference();
        cache.UniformBuffer = Uniform;
        PixelShader = Source->ShaderMap->GetShader<FLibraGpuRibbonMaterialPS>();
        if (!PixelShader.IsValid())
        {
            error = TEXT("Captured material pixel shader is unavailable.");
            return false;
        }
        PixelRHI = PixelShader.GetPixelShader();
        auto& batched = commands.GetScratchShaderParameters();
        PixelShader->CaptureMaterialParameters(batched, &proxy, *Source->Resource, scene);
        auto supported = batched.ParametersData.IsEmpty() && batched.Parameters.IsEmpty();
        const auto copy = [this, &supported](TConstArrayView<FRHIShaderParameterResource> input,
            TArray<FRHIShaderParameterResource>& output)
        {
            for (const auto& parameter : input)
            {
                if (parameter.Type != FRHIShaderParameterResource::EType::UniformBuffer ||
                    !parameter.Resource ||
                    (parameter.Resource != Uniform.GetReference() && parameter.Resource != UniformVS.GetReference()))
                {
                    supported = false;
                    break;
                }
                output.Add(parameter);
            }
        };
        copy(batched.ResourceParameters, Parameters);
        copy(batched.BindlessParameters, BindlessParameters);
        batched.Reset(); // Never keep command-list allocator views.
        if (!supported || !PixelRHI || !Source->CanDraw(FeatureLevel))
        {
            error = TEXT("Standard material binding extraction changed or contains unsupported non-material bindings.");
            return false;
        }
        Ready = true; // Publish only the complete snapshot; never update these UBs.
        return true;
    }

    void Apply(FRHICommandList& commands, const FLibraGpuRibbonMaterialPS::FParameters& viewParameters) const
    {
        // Only immutable arrays and owned RHI objects; no proxy/material lookup.
        // Preserve MixedPS's order and one RHI parameter command, without its
        // live legacy SetParameters call. Scratch views never escape this call.
        auto& batched = commands.GetScratchShaderParameters();
        SetShaderParameters(batched, PixelShader, viewParameters);
        for (const auto& parameter : Parameters)
        {
            batched.AddResourceParameter(parameter);
        }
        for (const auto& parameter : BindlessParameters)
        {
            batched.AddBindlessParameter(parameter);
        }
        commands.SetBatchedShaderParameters(PixelRHI.GetReference(), batched);
    }
};
