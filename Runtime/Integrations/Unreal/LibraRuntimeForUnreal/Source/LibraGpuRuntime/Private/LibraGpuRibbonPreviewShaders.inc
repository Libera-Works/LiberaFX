// Included after the GPU global shader declarations. No UObject references.
class FLibraGpuRibbonPreviewPS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuRibbonPreviewPS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRibbonPreviewPS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRibbonPreviewPS,
    "/LibraGpu/Private/LibraGpuRibbonPreview.usf", "MainPreviewPS", SF_Pixel);

// Deep-copy bindings and retain actual RHI shaders, NOT a TShaderMapRef into
// a mutable global map in delayed RDG callbacks. Module code must still live.
template<typename TShader, typename TRhi>
struct TLibraFrozenRibbonShader final
{
    TRefCountPtr<TRhi> rhi;
    FShaderParameterBindings bindings;
    bool capture(const TShaderRef<TShader>& shader, TRhi* actual)
    {
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
        if (!shader.IsValid() || !actual || actual->HasSpecializationConstants())
#else
        if (!shader.IsValid() || !actual)
#endif
        {
            return false;
        }
        bindings = shader->Bindings;
        rhi = actual;
        return bindings.RootParameterBufferIndex == FShaderParameterBindings::kInvalidBufferIndex;
    }
    void set(FRHICommandList& commands, const typename TShader::FParameters& parameters) const
    {
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
        SetShaderParameters(commands, rhi.GetReference(), bindings,
            TShader::FParameters::FTypeInfo::GetStructMetadata(), &parameters, FResourceExclusionArrayView{});
#else
        SetShaderParameters(commands, rhi.GetReference(), bindings,
            TShader::FParameters::FTypeInfo::GetStructMetadata(), &parameters);
#endif
    }
    void compute(FRDGBuilder& graph, FRDGEventName&& name,
        typename TShader::FParameters* parameters, FIntVector groups, std::shared_ptr<void> lifetime) const
    {
        // This method is instantiated only for compute shaders.
        const auto snapshot = this; // Immutable member of the pinned native scope.
        // Mirror FComputeShaderUtils without consulting a mutable shader map.
        // Chain and Trail share a parameter layout, not all resource bindings.
        ClearUnusedGraphResourcesImpl(bindings,
            TShader::FParameters::FTypeInfo::GetStructMetadata(), parameters, {});
        graph.AddPass(MoveTemp(name), parameters, ERDGPassFlags::Compute | ERDGPassFlags::NeverParallel,
            [snapshot, parameters, groups, lifetime = std::move(lifetime)](FRHICommandList& commands)
            {
                (void)lifetime; // Owns snapshot through actual RDG command recording.
                SetComputePipelineState(commands, snapshot->rhi.GetReference());
                snapshot->set(commands, *parameters);
                commands.DispatchComputeShader(groups.X, groups.Y, groups.Z);
                if (commands.NeedsShaderUnbinds())
                {
                    auto& unbinds = commands.GetScratchShaderUnbinds();
                    UnsetShaderUAVs(unbinds, snapshot->bindings);
                    commands.SetBatchedShaderUnbinds(snapshot->rhi.GetReference(), unbinds);
                }
            });
    }
};

struct FLibraGpuRibbonPreviewScope final
{
    std::shared_ptr<FLibraGpuRibbonApprovalEpoch> epoch;
    uint64 revision = 0;
    ERHIFeatureLevel::Type featureLevel = ERHIFeatureLevel::SM5;
    TLibraFrozenRibbonShader<FLibraGpuInterpreterCS, FRHIComputeShader> interpreter, traced;
    TLibraFrozenRibbonShader<FLibraGpuRecordedReceiptCS, FRHIComputeShader> receipt;
    TLibraFrozenRibbonShader<FLibraGpuOrderedRibbonCS, FRHIComputeShader> ordered;
    TLibraFrozenRibbonShader<FLibraGpuTrailRibbonCS, FRHIComputeShader> trail;
    TLibraFrozenRibbonShader<FLibraGpuRibbonGuardCS, FRHIComputeShader> guard;
    TLibraFrozenRibbonShader<FLibraGpuRibbonVS, FRHIVertexShader> vertex;
    TLibraFrozenRibbonShader<FLibraGpuRibbonPreviewPS, FRHIPixelShader> pixel;
    bool current() const { return epoch && revision && epoch->GetRevision() == revision; }
    bool capture(ERHIFeatureLevel::Type level)
    {
        check(IsInRenderingThread());
        featureLevel = level;
        const auto map = GetGlobalShaderMap(level);
        auto normal = FLibraGpuInterpreterCS::FPermutationDomain{};
        auto trace = FLibraGpuInterpreterCS::FPermutationDomain{};
        trace.Set<FLibraGpuInterpreterCS::FTransactionTrace>(true);
        if (!current() || !map ||
            !map->HasShader(&FLibraGpuInterpreterCS::GetStaticType(), normal.ToDimensionValueId()) ||
            !map->HasShader(&FLibraGpuInterpreterCS::GetStaticType(), trace.ToDimensionValueId()) ||
            !map->HasShader(&FLibraGpuRecordedReceiptCS::GetStaticType(), 0) ||
            !map->HasShader(&FLibraGpuOrderedRibbonCS::GetStaticType(), 0) ||
            !map->HasShader(&FLibraGpuTrailRibbonCS::GetStaticType(), 0) ||
            !map->HasShader(&FLibraGpuRibbonGuardCS::GetStaticType(), 0) ||
            !map->HasShader(&FLibraGpuRibbonVS::GetStaticType(), 0) ||
            !map->HasShader(&FLibraGpuRibbonPreviewPS::GetStaticType(), 0))
        {
            return false;
        }
        const auto i = TShaderMapRef<FLibraGpuInterpreterCS>(map, normal);
        const auto t = TShaderMapRef<FLibraGpuInterpreterCS>(map, trace);
        const auto r = TShaderMapRef<FLibraGpuRecordedReceiptCS>(map);
        const auto o = TShaderMapRef<FLibraGpuOrderedRibbonCS>(map);
        const auto h = TShaderMapRef<FLibraGpuTrailRibbonCS>(map);
        const auto g = TShaderMapRef<FLibraGpuRibbonGuardCS>(map);
        const auto v = TShaderMapRef<FLibraGpuRibbonVS>(map);
        const auto p = TShaderMapRef<FLibraGpuRibbonPreviewPS>(map);
        return interpreter.capture(i, i.GetComputeShader()) && traced.capture(t, t.GetComputeShader()) &&
            receipt.capture(r, r.GetComputeShader()) && ordered.capture(o, o.GetComputeShader()) &&
            trail.capture(h, h.GetComputeShader()) &&
            guard.capture(g, g.GetComputeShader()) && vertex.capture(v, v.GetVertexShader()) &&
            pixel.capture(p, p.GetPixelShader()) && current();
    }
};
