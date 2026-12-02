// Included after FLibraGpuState. These buffers belong to ONE RDG view, not a
// new particle generation, selector, history update or published source.
struct FLibraGpuRibbonViewGeometry
{
    FRDGBufferRef Vertices = nullptr, Mesh = nullptr, Guard = nullptr, DrawArgs = nullptr;
    FRDGBufferRef Bounds = nullptr;
};

BEGIN_SHADER_PARAMETER_STRUCT(FLibraGpuRibbonViewFenceParameters, )
    RDG_BUFFER_ACCESS(Vertices, ERHIAccess::SRVCompute)
    RDG_BUFFER_ACCESS(Mesh, ERHIAccess::SRVCompute)
    RDG_BUFFER_ACCESS(Guard, ERHIAccess::SRVCompute)
    RDG_BUFFER_ACCESS(Bounds, ERHIAccess::SRVCompute)
END_SHADER_PARAMETER_STRUCT()

static bool CanBuildLibraGpuRibbonView(const FLibraGpuState& state,
    const FLibraGpuParticleResources& owner, ERHIFeatureLevel::Type featureLevel)
{
    const auto shaders = GetGlobalShaderMap(featureLevel);
    return shaders && owner.RibbonTopologyState && owner.Particles && owner.IdentityIds &&
        owner.ParticleReceipt && owner.FrameSelector && owner.RibbonGuard && owner.RibbonState &&
        owner.RibbonVertices && FMath::IsFinite(owner.RecordedRibbonTime) &&
        (state.RibbonTrailPoints ? bool(owner.RibbonTrailMeta && owner.RibbonTrailSamples) :
            bool(owner.RibbonLinks && owner.RibbonMetrics)) &&
        (!state.RibbonProfile || (owner.RibbonWidthKeyUpload && owner.RibbonWidthKeyUpload->Buffer)) &&
        (state.RibbonTrailPoints ? shaders->HasShader(&FLibraGpuTrailViewGeometryCS::GetStaticType(), 0) :
            shaders->HasShader(&FLibraGpuRibbonViewGeometryCS::GetStaticType(), 0)) &&
        (state.SharedTopologyId.IsValid() ? shaders->HasShader(&FLibraGpuSharedViewGuardCS::GetStaticType(), 0) :
            shaders->HasShader(&FLibraGpuRibbonViewGuardCS::GetStaticType(), 0)) &&
        shaders->HasShader(&FLibraGpuRibbonViewBoundsCS::GetStaticType(), 0) &&
        shaders->HasShader(&FLibraGpuRibbonViewBoundsCS::GetStaticType(), 1);
}

static auto BuildLibraGpuRibbonView(FRDGBuilder& graph, const FSceneView& view,
    const FLibraGpuState& state, const FLibraGpuParticleResources& owner)
    -> FLibraGpuRibbonViewGeometry
{
    auto output = FLibraGpuRibbonViewGeometry{};
    output.Vertices = graph.CreateBuffer(owner.RibbonVertices->Desc, TEXT("Ribbon.ViewVertices"));
    output.Mesh = graph.CreateBuffer(owner.RibbonState->Desc, TEXT("Ribbon.ViewMesh"));
    output.Guard = graph.CreateBuffer(owner.RibbonGuard->Desc, TEXT("Ribbon.ViewGuard"));
    output.DrawArgs = graph.CreateBuffer(owner.RibbonDrawArgs->Desc, TEXT("Ribbon.ViewDrawArgs"));
    output.Bounds = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, 2), TEXT("Ribbon.ViewWorldBounds"));
    AddClearUAVPass(graph, graph.CreateUAV(output.Mesh), 0);
    AddClearUAVPass(graph, graph.CreateUAV(output.Guard), 0);
    AddClearUAVPass(graph, graph.CreateUAV(output.DrawArgs), 0);
    const auto particles = graph.RegisterExternalBuffer(owner.Particles);
    const auto receipt = graph.RegisterExternalBuffer(owner.ParticleReceipt);
    const auto selector = graph.RegisterExternalBuffer(owner.FrameSelector);
    const auto topology = graph.RegisterExternalBuffer(owner.RibbonTopologyState);
    auto geometry = graph.AllocParameters<FLibraGpuOrderedRibbonCS::FParameters>();
    geometry->Particles = graph.CreateSRV(particles);
    geometry->Ids = graph.CreateSRV(graph.RegisterExternalBuffer(owner.IdentityIds));
    geometry->ParticleReceipt = graph.CreateSRV(receipt);
    geometry->ParticleSelector = graph.CreateSRV(selector);
    geometry->CommittedTopology = graph.CreateSRV(topology);
    if (state.RibbonTrailPoints)
    {
        geometry->CommittedTrailMeta = graph.CreateSRV(graph.RegisterExternalBuffer(owner.RibbonTrailMeta));
        geometry->CommittedTrailSamples = graph.CreateSRV(graph.RegisterExternalBuffer(owner.RibbonTrailSamples));
    }
    else
    {
        geometry->CommittedLinks = graph.CreateSRV(graph.RegisterExternalBuffer(owner.RibbonLinks));
        const auto metrics = graph.CreateBuffer(owner.RibbonMetrics->Desc, TEXT("Ribbon.ViewMetrics"));
        geometry->Metrics = graph.CreateUAV(metrics);
    }
    geometry->Vertices = graph.CreateUAV(output.Vertices);
    geometry->State = graph.CreateUAV(output.Mesh);
    geometry->Capacity = state.Capacity;
    geometry->Start = 0;
    geometry->Count = 0;
    geometry->Bootstrap = 0;
    geometry->Planes = state.RibbonPlanes;
    geometry->Profile = state.RibbonProfile;
    geometry->WidthKeyCount = state.RibbonProfile ? state.RibbonWidthKeys.Num() / 8 : 0;
    geometry->WidthScale = state.RibbonWidthScale;
    geometry->WidthTime = owner.RecordedRibbonTime;
    geometry->WidthWaveEnabled = state.RibbonProfile ? state.RibbonWidthWaveEnabled : 0;
    geometry->WidthWave = state.RibbonWidthWave;
    geometry->TrailPoints = state.RibbonTrailPoints;
    geometry->TrailMinDistance = state.RibbonTrailMinDistance;
    const auto widthKeys = state.RibbonProfile ? owner.RibbonWidthKeyUpload->Buffer :
        state.RibbonTrailPoints ? owner.RibbonTrailMeta : owner.RibbonLinks;
    geometry->WidthKeys = graph.CreateSRV(graph.RegisterExternalBuffer(widthKeys));
    const auto localToWorld = state.bCanonicalSimulation ? state.DrawTransform : FMatrix44f::Identity;
    if (state.bCanonicalSimulation)
    {
        const auto worldToLocal = localToWorld.Inverse();
        geometry->RibbonViewOrigin = worldToLocal.TransformPosition(FVector3f(view.ViewMatrices.GetViewOrigin()));
        geometry->RibbonViewDirection = worldToLocal.TransformVector(FVector3f(view.GetViewDirection())).GetSafeNormal();
    }
    else
    {
        geometry->RibbonViewOrigin = FVector3f(view.ViewMatrices.GetViewOrigin());
        geometry->RibbonViewDirection = FVector3f(view.GetViewDirection());
    }
    geometry->RibbonViewPerspective = view.IsPerspectiveProjection() ? 1u : 0u;
    const auto shaders = GetGlobalShaderMap(view.GetFeatureLevel());
    if (state.RibbonTrailPoints)
    {
        TShaderMapRef<FLibraGpuTrailViewGeometryCS> shader(shaders);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.Trail.ViewGeometryOnly"), shader,
            geometry, FIntVector(1, 1, 1));
    }
    else
    {
        TShaderMapRef<FLibraGpuRibbonViewGeometryCS> shader(shaders);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.Ribbon.ViewGeometryOnly"), shader,
            geometry, FIntVector(1, 1, 1));
    }
    auto guard = graph.AllocParameters<FLibraGpuRibbonGuardCS::FParameters>();
    guard->MeshState = graph.CreateSRV(output.Mesh);
    guard->ParticleReceipt = graph.CreateSRV(receipt);
    guard->ParticleSelector = graph.CreateSRV(selector);
    guard->PreviousGuard = graph.CreateSRV(graph.RegisterExternalBuffer(owner.RibbonGuard));
    guard->PreviousMeshState = graph.CreateSRV(graph.RegisterExternalBuffer(owner.RibbonState));
    guard->PreviousReceipt = graph.CreateSRV(receipt); // SAME cohort, not its ancestor.
    guard->Guard = graph.CreateUAV(output.Guard);
    guard->DrawArgs = graph.CreateUAV(output.DrawArgs);
    guard->ExpectedScopeNonce = FUintVector4(uint32(owner.RecordedScope), uint32(owner.RecordedScope >> 32),
        uint32(owner.RecordedNonce), uint32(owner.RecordedNonce >> 32));
    guard->ExpectedSelector = (((owner.RecordedSourceSelector >> 1) + 1) << 1) |
        ((owner.RecordedSourceSelector & 1) ^ 1);
    guard->Capacity = state.Capacity;
    guard->Bootstrap = 0;
    guard->Planes = state.RibbonPlanes;
    guard->Profile = state.RibbonProfile;
    guard->TrailPoints = state.RibbonTrailPoints;
    if (state.SharedTopologyId.IsValid())
    {
        auto shared = graph.AllocParameters<FLibraGpuSharedViewGuardCS::FParameters>();
        shared->Common = *guard;
        shared->SharedParticles = graph.CreateSRV(particles);
        shared->SharedBirthIds = graph.CreateSRV(graph.RegisterExternalBuffer(owner.IdentityIds));
        shared->SharedTopology = graph.CreateSRV(topology);
        TShaderMapRef<FLibraGpuSharedViewGuardCS> shader(shaders);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.Shared.ViewGuard"), shader,
            shared, FIntVector(1, 1, 1));
    }
    else
    {
        TShaderMapRef<FLibraGpuRibbonViewGuardCS> shader(shaders);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.Ribbon.ViewGuard"), shader,
            guard, FIntVector(1, 1, 1));
    }
    const auto maxVertices = owner.RibbonVertices->Desc.NumElements / 3;
    const auto groupCount = FMath::DivideAndRoundUp(maxVertices, uint32{64});
    const auto partial = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, groupCount * 2),
        TEXT("Ribbon.ViewPartialBounds"));
    auto bounds = graph.AllocParameters<FLibraGpuRibbonViewBoundsCS::FParameters>();
    bounds->RibbonVertices = graph.CreateSRV(output.Vertices);
    bounds->MeshState = graph.CreateSRV(output.Mesh);
    bounds->InputGuard = graph.CreateSRV(output.Guard);
    bounds->SharedParticles = graph.CreateSRV(particles);
    bounds->PartialBounds = graph.CreateUAV(partial);
    bounds->Capacity = state.Capacity;
    bounds->SharedSprite = state.SharedTopologyId.IsValid() ? 1u : 0u;
    bounds->MaxVertices = maxVertices;
    bounds->CameraRight = FVector3f(view.GetViewRight());
    bounds->CameraUp = FVector3f(view.GetViewUp());
    bounds->LocalToWorld = localToWorld;
    FLibraGpuRibbonViewBoundsCS::FPermutationDomain collect;
    collect.Set<FLibraGpuRibbonViewBoundsCS::FFinalize>(false);
    TShaderMapRef<FLibraGpuRibbonViewBoundsCS> collectShader(shaders, collect);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.Shared.ViewBounds"), collectShader,
        bounds, FIntVector(groupCount, 1, 1));
    auto finalize = graph.AllocParameters<FLibraGpuRibbonViewBoundsCS::FParameters>();
    finalize->GroupBounds = graph.CreateSRV(partial);
    finalize->WorldBounds = graph.CreateUAV(output.Bounds);
    finalize->Guard = graph.CreateUAV(output.Guard);
    finalize->DrawArgs = graph.CreateUAV(output.DrawArgs);
    finalize->GroupCount = groupCount;
    finalize->ViewProjection = FMatrix44f(view.ViewMatrices.GetTranslatedViewProjectionMatrix());
    finalize->PreViewTranslation = FVector3f(view.ViewMatrices.GetPreViewTranslation());
    FLibraGpuRibbonViewBoundsCS::FPermutationDomain finish;
    finish.Set<FLibraGpuRibbonViewBoundsCS::FFinalize>(true);
    TShaderMapRef<FLibraGpuRibbonViewBoundsCS> finishShader(shaders, finish);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.Shared.ViewBoundsGate"), finishShader,
        finalize, FIntVector(1, 1, 1));
    return output;
}

static void FenceLibraGpuRibbonView(FRDGBuilder& graph, const FLibraGpuRibbonViewGeometry& geometry,
    const TSharedRef<FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>& lease, const FGPUFenceRHIRef& completion)
{
    auto parameters = graph.AllocParameters<FLibraGpuRibbonViewFenceParameters>();
    parameters->Vertices = geometry.Vertices;
    parameters->Mesh = geometry.Mesh;
    parameters->Guard = geometry.Guard;
    parameters->Bounds = geometry.Bounds;
    // Even an omitted/culled raster must fence its preceding source reads.
    // Only scratch buffers are graph-owned. The captured source/material pin
    // survives until its registered real compute fence has completed.
    graph.AddPass(RDG_EVENT_NAME("LibraGpu.ViewGeometrySourceFence"), parameters,
        ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
        [lease, completion](FRHICommandList& commands)
        {
            commands.WriteGPUFence(completion);
        });
}
