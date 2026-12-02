bool ULibraGpuEffectRuntime::BeginPrivateRibbonPreview(ULibraGpuEffectAsset* effect,
    const FLibraGpuRibbonPreviewApproval& approval)
{
    check(IsInGameThread());
    const auto unsupportedPlacement = bCanonicalSimulation || bHasDrawTransform;
    Stop();
    const auto owner = Owner.Get();
    if (!GIsEditor || !approval.TrustedRestrictedEditorHost ||
        approval.Contract != TEXT("unreal.gpu-pie-vertex-rgba-preview-v1") || !owner || !owner->GetWorld() ||
        owner->GetWorld()->WorldType != EWorldType::PIE || !owner->GetWorld()->Scene ||
        owner->IsHidden() || !owner->GetActorTransform().Equals(FTransform::Identity, 0.0) ||
        unsupportedPlacement || !IsFiniteAffineDrawTransform(EmitterTransform) ||
        !GEngine || !GEngine->ViewExtensions || !GDynamicRHI ||
        GDynamicRHI->GetInterfaceType() != ERHIInterfaceType::D3D12 ||
        GNumExplicitGPUsForRendering != 1 || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 ||
        FEngineVersion::Current().GetMajor() != 5 || FEngineVersion::Current().GetMinor() != 8 ||
        !IsValid(effect) || !IsValid(approval.ProjectAuthority) || !IsValid(approval.ContentAuthority) ||
        !approval.Epoch || !approval.Revision || approval.Epoch->GetRevision() != approval.Revision)
    {
        LastError = TEXT("Limited GPU vertex-RGBA preview requires explicit restricted-host approval, UE5.8/DX12/single-GPU PIE, and visible identity-world actor. No material/texture/UV/lighting support.");
        return false;
    }
    auto error = FString{};
    const auto snapshot = effect->CreatePrivateRibbonSnapshot(this, approval.ProjectId, approval.SystemId, error);
    const auto descriptor = snapshot ? snapshot->GetPrivateRibbonDelivery() : nullptr;
    if (!descriptor || descriptor->TopologyId.IsValid() || descriptor->bCookedCarrier ||
        descriptor->bDiagnosticOnly != approval.DiagnosticOnly ||
        descriptor->RendererId != approval.RendererId ||
        descriptor->MaterialResourceId != approval.MaterialResourceId ||
        !snapshot->ValidatePrivateRibbonManifest(error) ||
        snapshot->GetPrivateRibbonDeliverySha256() != approval.ApprovedDeliverySha256 ||
        snapshot->GetPrivateRibbonManifestSha256() != approval.ApprovedManifestSha256 ||
        snapshot->HasDynamicSpawnRate() || snapshot->GetAuthoredSpawnRate() < 0)
    {
        LastError = error.IsEmpty() ? TEXT("GPU preview raw pair/rate does not match independent preview approval.") : error;
        return false;
    }
    const auto control = std::make_shared<FLibraGpuRibbonPlaybackControl>();
    control->TargetWorldOrigin = owner->GetWorld()->OriginLocation;
    const auto physical = ReserveLibraGpuRibbonPhysical(control->PhysicalLive);
    if (!physical)
    {
        LastError = TEXT("GPU preview physical lifetime budget is unavailable; stop/replay does not bypass retirement.");
        return false;
    }
    const auto preview = std::shared_ptr<FLibraGpuRibbonPreviewScope>(new FLibraGpuRibbonPreviewScope(),
        [](FLibraGpuRibbonPreviewScope* value)
        {
            if (IsInRenderingThread())
            {
                delete value;
            }
            else
            {
                ENQUEUE_RENDER_COMMAND(LibraGpuPreviewRelease)([value](FRHICommandListImmediate&) { delete value; });
            }
        });
    preview->epoch = approval.Epoch;
    preview->revision = approval.Revision;
    const auto state = MakeShared<FLibraGpuState, ESPMode::ThreadSafe>();
    state->ProfileName = TEXT("LibraGpu.PIEVertexRgbaPreview");
    state->Capacity = snapshot->GetCapacity();
    state->RibbonPlanes = descriptor->Planes;
    state->RibbonProfile = descriptor->bWidthProfile ? 1u : 0u;
    state->RibbonTrailPoints = descriptor->TrailPoints;
    state->RibbonTrailMinDistance = descriptor->TrailMinDistance;
    state->RibbonWidthKeys = descriptor->WidthKeys;
    state->RibbonWidthScale = descriptor->WidthScale;
    state->RibbonWidthWaveEnabled = descriptor->bWidthWave ? 1u : 0u;
    state->RibbonWidthWave = FVector4f(descriptor->WidthWave);
    state->CustomFloatStride = snapshot->GetCustomFloatStride();
    state->Kernels = snapshot->GetKernels();
    state->Flow = snapshot->GetFlow();
    for (const auto& kernel : state->Kernels)
    {
        state->MaximumRegisters = FMath::Max(state->MaximumRegisters, ComponentPacketWord(kernel.Bytes, 16));
    }
    state->PrivateSelection.store(true);
    state->PrivateGpuRibbonPlayback.store(true);
    state->GpuRibbonPlayback = control;
    control->Preview = preview;
    control->PreviewSource = effect;
    control->PreviewProject = approval.ProjectAuthority;
    control->PreviewAuthority = approval.ContentAuthority;
    control->TargetScene = owner->GetWorld()->Scene;
    control->TargetOwner = owner;
    if (!LibraGpuPrivate::registerRibbonPreviewApproval(preview, approval.Epoch, approval.Revision,
        {effect, approval.ProjectAuthority, approval.ContentAuthority, owner->GetWorld()},
        state->ScopeEpoch, control->Admission))
    {
        LastError = TEXT("GPU preview scope registry is unavailable.");
        return false;
    }
    state->ParticleResources->PhysicalBudget = physical;
    state->ParticleResources->MaterialLifetime = preview; // Native/RHI only, no UObject pins.
    control->Source = state->ParticleResources;
    const auto scope = liberafx::gpu::captureGeneration(state->ScopeEpoch);
    const auto featureLevel = owner->GetWorld()->GetFeatureLevel();
    ENQUEUE_RENDER_COMMAND(LibraGpuBeginVertexRgbaPreview)(
        [state, control, preview, scope, featureLevel](FRHICommandListImmediate& commands)
        {
            if (!scope.isCurrent() || !commands.GetGPUMask().HasSingleIndex() || !preview->capture(featureLevel))
            {
                control->Failure.store(31);
                control->Admission->close();
                state->ScopeEpoch->close();
                return;
            }
            state->ParticleResources->bStrictRetirement = true;
            if (!state->DispatchParticles(commands, FLibraGpuFrame{}, state->ParticleResources))
            {
                control->Failure.store(32);
                control->Admission->close();
                state->ScopeEpoch->close();
                return;
            }
            control->MaterialReady.store(true); // RT initialization only, NOT GPU ACK.
        });
    State = state;
    Effect = effect; // GT UObject property only; RT owns copied packets/flow.
    FluidConfiguration.Reset();
    GeneratedTextureSources.Reset();
    DynamicSpawnRate = -1;
    SpawnPerSecond = snapshot->GetAuthoredSpawnRate();
    ViewExtension = FSceneViewExtensions::NewExtension<FLibraGpuViewExtension>(
        state.ToSharedRef(), owner->GetWorld()->Scene);
    bIsPlaying = true;
    LastError.Reset();
    return true;
}
