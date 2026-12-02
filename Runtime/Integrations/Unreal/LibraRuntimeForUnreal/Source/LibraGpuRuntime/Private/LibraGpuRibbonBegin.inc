// Native-only, material-authorized entry. No verification Host, readbacks,
// blocking GPU wait or legacy SetEffect/Play fallback.
bool ULibraGpuEffectRuntime::BeginPrivateRibbon(ULibraGpuEffectAsset* effect,
    const FLibraGpuRibbonMaterialApproval& approval)
{
    check(IsInGameThread());
    const auto unsupportedPlacement = bCanonicalSimulation || bHasDrawTransform;
    Stop(); // A failed replacement is blank, not an old successful fallback.
    if (GIsEditor)
    {
        LastError = TEXT("GPU Editor/PIE admission denied: complete pre-mutation coverage for material/texture resource changes, recompilation and module reload is not established.");
        return false;
    }
    if (approval.HostAdmission != ELibraGpuRibbonHostAdmission::ImmutableCookedV1 ||
        !FPlatformProperties::RequiresCookedData() ||
        FEngineVersion::Current().GetMajor() != 5 || FEngineVersion::Current().GetMinor() != 8 ||
        !GEngine || !GEngine->ViewExtensions ||
        !GDynamicRHI || GDynamicRHI->GetInterfaceType() != ERHIInterfaceType::D3D12 ||
        GNumExplicitGPUsForRendering != 1)
    {
        LastError = TEXT("Private GPU Ribbon requires UE5.8/DX12/single-GPU, initialized view extensions, and explicitly approved immutable cooked host admission.");
        return false;
    }
    auto error = FString{};
    const auto owner = Owner.Get();
    auto emitterPosition = FVector3f::ZeroVector;
    if (owner && !LibraGpuPrivate::captureWorldRibbonEmitterPosition(owner->GetActorTransform(), emitterPosition))
    {
        LastError = LibraGpuPrivate::worldRibbonPlacementError();
        return false;
    }
    const auto snapshot = IsValid(effect) ? effect->CreatePrivateRibbonSnapshot(this,
        approval.ProjectId, approval.SystemId, error) : nullptr;
    const auto descriptor = snapshot ? snapshot->GetPrivateRibbonDelivery() : nullptr;
    const auto material = Cast<UMaterial>(approval.Material);
    if (!owner || !owner->GetWorld() || !owner->GetWorld()->Scene ||
        GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 || unsupportedPlacement ||
        !IsFiniteAffineDrawTransform(EmitterTransform) ||
        !descriptor || descriptor->bDiagnosticOnly || descriptor->bCookedCarrier != approval.CookedCarrier ||
        !IsValid(approval.ProjectAuthority) || !IsValid(approval.ContentAuthority) ||
        !IsValid(approval.Authority) || !IsValid(material) ||
        !LibraGpuPrivate::captureWorldRibbonEmitterPosition(owner->GetActorTransform(), emitterPosition) ||
        owner->IsHidden() || !snapshot->ValidatePrivateRibbonManifest(error) ||
        approval.Contract != TEXT("unreal.gpu-unlit-translucent-rgba-uv0-v1") ||
        approval.ProjectId != descriptor->ProjectId || approval.SystemId != descriptor->SystemId ||
        approval.RendererId != descriptor->RendererId ||
        approval.MaterialResourceId != descriptor->MaterialResourceId ||
        approval.RendererFlowId != descriptor->RendererFlowId ||
        approval.BindingValue != descriptor->BindingValue ||
        approval.ApprovedDeliverySha256.Len() != 64 ||
        approval.ApprovedDeliverySha256 != snapshot->GetPrivateRibbonDeliverySha256() ||
        approval.ApprovedManifestSha256.Len() != 64 ||
        approval.ApprovedManifestSha256 != snapshot->GetPrivateRibbonManifestSha256() ||
        !approval.MaterialStateId.IsValid() || material->StateId != approval.MaterialStateId ||
        material->GetPathName() != approval.BindingValue ||
        material->MaterialDomain != MD_Surface || material->GetBlendMode() != BLEND_Translucent ||
        !material->GetShadingModels().HasOnlyShadingModel(MSM_Unlit) ||
        !approval.Epoch || approval.Revision == 0 ||
        approval.Epoch->GetRevision() != approval.Revision ||
        !effect->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
        !approval.ProjectAuthority->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
        !approval.ContentAuthority->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
        !approval.Authority->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
        !material->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
        snapshot->HasDynamicSpawnRate() || snapshot->GetAuthoredSpawnRate() < 0)
    {
        LastError = error.IsEmpty() ?
            TEXT("Private GPU Ribbon requires matching independent GPU material approval, an explicit authored static spawn rate, supported world-space source and a live identity-placed owner. Absolute World float precision remains limited, including for particles travelling far from an origin actor.") : error;
        return false;
    }
#if WITH_EDITORONLY_DATA
    auto functions = TArray<UMaterialFunctionInterface*>{};
    material->GetDependentFunctions(functions);
    if (!functions.IsEmpty())
    {
        LastError = TEXT("Private GPU Ribbon material functions lack dependency-revision approval.");
        return false;
    }
#endif
    const auto control = std::make_shared<FLibraGpuRibbonPlaybackControl>();
    const auto physical = ReserveLibraGpuRibbonPhysical(control->PhysicalLive);
    if (!physical)
    {
        LastError = TEXT("Private GPU Ribbon physical lifetime budget exhausted before allocation.");
        return false;
    }
    const auto pin = std::shared_ptr<FLibraGpuRibbonMaterialScope>(
        new FLibraGpuRibbonMaterialScope(), [](FLibraGpuRibbonMaterialScope* value)
        {
            if (IsInRenderingThread())
            {
                delete value;
            }
            else
            {
                ENQUEUE_RENDER_COMMAND(LibraGpuRibbonMaterialRelease)(
                    [value](FRHICommandListImmediate&) { delete value; });
            }
        });
    pin->Approval = approval;
    pin->Descriptor = *descriptor;
    pin->Authority.Reset(approval.Authority);
    pin->ProjectAuthority.Reset(approval.ProjectAuthority);
    pin->ContentAuthority.Reset(approval.ContentAuthority);
    pin->Material.Reset(material);
    pin->Asset.Reset(effect);
    pin->Proxy = material->GetRenderProxy();
    pin->bTwoSided = material->IsTwoSided();
    auto textures = TArray<UTexture*>{};
    material->GetUsedTextures(textures); // UE 5.8 non-deprecated overload, all qualities/platforms.
    if (textures.Num() > 64 || !pin->Proxy)
    {
        LastError = TEXT("Private GPU Ribbon material dependency count/proxy is unsupported.");
        return false;
    }
    auto dependencies = TArray<const UObject*>{};
    for (const auto texture : textures)
    {
        const auto image = Cast<UTexture2D>(texture);
        if (!IsValid(image) || image->VirtualTextureStreaming || !image->GetResource() ||
            !image->GetOutermost()->HasAnyPackageFlags(PKG_Cooked))
        {
            LastError = TEXT("Private GPU Ribbon requires initialized, non-virtual Texture2D dependencies; no placeholder substitution.");
            return false;
        }
        pin->Textures.Emplace(image);
        dependencies.Add(image);
    }
    dependencies.Add(owner->GetWorld()); // Cleanup key only, never pinned as an asset.
    const auto state = MakeShared<FLibraGpuState, ESPMode::ThreadSafe>();
    state->ProfileName = GetPathName(); // Diagnostic only, never portable identity.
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
    state->PrivateSelection.store(true); // Prevent ALL legacy mutation/presentation.
    state->PrivateGpuRibbonPlayback.store(true);
    control->Material = pin;
    control->TargetScene = owner->GetWorld()->Scene;
    control->TargetOwner = owner;
    state->GpuRibbonPlayback = control;
    if (!LibraGpuPrivate::registerRibbonApproval(pin, approval, effect, dependencies,
        state->ScopeEpoch, control->Admission) || !pin->MatchesOnGameThread())
    {
        state->ScopeEpoch->close();
        control->Admission->close();
        LastError = TEXT("Private GPU Ribbon approval registration/revision was unavailable.");
        return false;
    }
    state->ParticleResources->PhysicalBudget = physical;
    state->ParticleResources->MaterialLifetime = pin;
    control->Source = state->ParticleResources;
    const auto scope = liberafx::gpu::captureGeneration(state->ScopeEpoch);
    const auto featureLevel = owner->GetWorld()->GetFeatureLevel();
    ENQUEUE_RENDER_COMMAND(LibraGpuBeginPrivateRibbon)(
        [state, control, pin, scope, featureLevel](FRHICommandListImmediate& commands)
        {
            if (!scope.isCurrent() || !commands.GetGPUMask().HasSingleIndex() ||
                !pin->CaptureOnRenderThread(commands, featureLevel))
            {
                control->Failure.store(11);
                control->Admission->close();
                state->ScopeEpoch->close();
                control->Source.Reset();
                UE_LOG(LogTemp, Error, TEXT("Private GPU Ribbon actual material shader is missing/stale/unsupported; no fallback."));
                return;
            }
            // Keep the existing live UE uniform/TextureReferenceRHI path.
            // A one-time physical-texture snapshot would stop following
            // FinalizeStreaming and silently retain the initial mip set.
            state->ParticleResources->bStrictRetirement = true;
            if (!state->DispatchParticles(commands, FLibraGpuFrame{}, state->ParticleResources))
            {
                control->Failure.store(12);
                control->Admission->close();
                state->ScopeEpoch->close();
                control->Source.Reset();
            }
            else
            {
                control->MaterialReady.store(true);
            }
        });
    State = state;
    Effect = effect;
    FluidConfiguration.Reset();
    GeneratedTextureSources.Reset();
    DynamicSpawnRate = -1;
    SpawnPerSecond = snapshot->GetAuthoredSpawnRate(); // Never inherit a default/previous effect's rate.
    ViewExtension = FSceneViewExtensions::NewExtension<FLibraGpuViewExtension>(
        state.ToSharedRef(), owner->GetWorld()->Scene);
    bIsPlaying = true; // Initialization RECORDED, not GPU success/Host ACK.
    LastError.Reset();
    return true;
}
