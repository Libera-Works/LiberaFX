// Native-only, material-authorized entry. No verification Host, readbacks,
// blocking GPU wait or legacy SetEffect/Play fallback.
bool ULibraGpuEffectRuntime::BeginPrivateRibbon(ULibraGpuEffectAsset* effect,
    const FLibraGpuRibbonMaterialApproval& approval)
{
    check(IsInGameThread());
    const auto unsupportedPlacement = !bCanonicalSimulation && bHasDrawTransform;
    Stop(); // A failed replacement is blank, not an old successful fallback.
    const auto editorPie = approval.HostAdmission == ELibraGpuRibbonHostAdmission::ExperimentalEditorPieV1;
    if (GIsEditor && !editorPie)
    {
        LastError = TEXT("GPU Editor/PIE admission denied: complete pre-mutation coverage for material/texture resource changes, recompilation and module reload is not established.");
        return false;
    }
    const auto owner = Owner.Get();
    if ((!editorPie && (approval.HostAdmission != ELibraGpuRibbonHostAdmission::ImmutableCookedV1 ||
        !FPlatformProperties::RequiresCookedData())) ||
        (editorPie && (!GIsEditor || !owner || !owner->GetWorld() ||
            owner->GetWorld()->WorldType != EWorldType::PIE)) ||
        FEngineVersion::Current().GetMajor() != 5 || FEngineVersion::Current().GetMinor() != 8 ||
        !GEngine || !GEngine->ViewExtensions ||
        !GDynamicRHI || GDynamicRHI->GetInterfaceType() != ERHIInterfaceType::D3D12 ||
        GNumExplicitGPUsForRendering != 1)
    {
        LastError = TEXT("Private GPU Ribbon requires UE5.8/DX12/single-GPU, initialized view extensions, and explicitly approved immutable cooked host (or experimental PIE) admission.");
        return false;
    }
    auto error = FString{};
    auto emitterPosition = FVector3f::ZeroVector;
    auto localToWorld = FMatrix44f::Identity;
    if (owner)
    {
        if (bCanonicalSimulation)
        {
            localToWorld = bHasDrawTransform
                ? DrawTransform
                : FMatrix44f(owner->GetActorTransform().ToMatrixWithScale());
            if (!IsFiniteAffineDrawTransform(localToWorld) ||
                FMath::Abs(localToWorld.Determinant()) < 1.e-8f)
            {
                LastError = TEXT("Local-space GPU Ribbon requires a finite, invertible affine transform.");
                return false;
            }
        }
        else if (!LibraGpuPrivate::captureWorldRibbonEmitterPosition(owner->GetActorTransform(), emitterPosition))
        {
            LastError = LibraGpuPrivate::worldRibbonPlacementError();
            return false;
        }
    }
    const auto snapshot = IsValid(effect) ? effect->CreatePrivateRibbonSnapshot(this,
        approval.ProjectId, approval.SystemId, error) : nullptr;
    const auto descriptor = snapshot ? snapshot->GetPrivateRibbonDelivery() : nullptr;
    const auto material = approval.Material;
    auto materialChain = TArray<UMaterialInterface*>{};
    const auto baseMaterial = LibraGpuPrivate::resolveRibbonMaterialSource(material, materialChain);
    if (!baseMaterial)
    {
        LastError = TEXT("GPU Ribbon requires a base UMaterial or at most 16 material/constant-instance chain entries with scalar/vector/Texture2D overrides only. Missing/cyclic parents, dynamic instances, static permutations and other override types are unsupported.");
        return false;
    }
    if (!owner || !owner->GetWorld() || !owner->GetWorld()->Scene ||
        GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 || unsupportedPlacement ||
        !IsFiniteAffineDrawTransform(EmitterTransform) ||
        !descriptor || descriptor->bDiagnosticOnly || descriptor->bCookedCarrier != approval.CookedCarrier ||
        !IsValid(approval.ProjectAuthority) || !IsValid(approval.ContentAuthority) ||
        !IsValid(approval.Authority) || !IsValid(material) || !baseMaterial ||
        (!bCanonicalSimulation &&
            !LibraGpuPrivate::captureWorldRibbonEmitterPosition(owner->GetActorTransform(), emitterPosition)) ||
        !snapshot->ValidatePrivateRibbonManifest(error) ||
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
        !approval.MaterialStateId.IsValid() || baseMaterial->StateId != approval.MaterialStateId ||
        LibraGpuPrivate::ribbonMaterialUniformRevision(materialChain) != approval.MaterialUniformRevision ||
        material->GetPathName() != approval.BindingValue ||
        baseMaterial->MaterialDomain != MD_Surface || material->GetBlendMode() != BLEND_Translucent ||
        !material->GetShadingModels().HasOnlyShadingModel(MSM_Unlit) ||
        !approval.Epoch || approval.Revision == 0 ||
        approval.Epoch->GetRevision() != approval.Revision ||
        (!editorPie && (!effect->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
            !approval.ProjectAuthority->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
            !approval.ContentAuthority->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
            !approval.Authority->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
            !material->GetOutermost()->HasAnyPackageFlags(PKG_Cooked))) ||
        snapshot->HasDynamicSpawnRate() || snapshot->GetAuthoredSpawnRate() < 0)
    {
        LastError = error.IsEmpty() ?
            TEXT("Private GPU Ribbon requires matching independent GPU material approval, an explicit authored static spawn rate, supported World source and a live finite owner. Actor translation is an unconnected spawn default only; authored Position and existing history remain absolute World. Absolute World float precision remains limited.") : error;
        return false;
    }
    if (!editorPie)
    {
        for (const auto source : materialChain)
        {
            if (!source->GetOutermost()->HasAnyPackageFlags(PKG_Cooked))
            {
                LastError = TEXT("Private GPU Ribbon requires a cooked base material and an immutable cooked constant-instance parent chain; dynamic/static-permutation instances are unsupported.");
                return false;
            }
        }
    }
#if WITH_EDITORONLY_DATA
    auto functions = TArray<UMaterialFunctionInterface*>{};
    baseMaterial->GetDependentFunctions(functions);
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
    pin->BaseMaterial = baseMaterial;
    for (auto index = 1; index < materialChain.Num(); ++index)
    {
        pin->MaterialParents.Emplace(materialChain[index]);
    }
    pin->Asset.Reset(effect);
    pin->Proxy = material->GetRenderProxy();
    pin->bTwoSided = material->IsTwoSided();
    auto textures = TArray<UTexture*>{};
    material->GetUsedTextures(textures); // UE 5.8 non-deprecated overload, all qualities/platforms.
    if (textures.Num() > LibraGpuPrivate::ribbonMaterialTextureLimit || !pin->Proxy)
    {
        LastError = TEXT("Private GPU Ribbon material dependency count/proxy is unsupported.");
        return false;
    }
    auto dependencies = TArray<const UObject*>{};
    dependencies.AddUnique(baseMaterial);
    for (const auto& parent : pin->MaterialParents)
    {
        dependencies.Add(parent.Get());
    }
    for (const auto texture : textures)
    {
        const auto image = Cast<UTexture2D>(texture);
        if (!IsValid(image) || image->VirtualTextureStreaming || !image->GetResource() ||
            (!editorPie && !image->GetOutermost()->HasAnyPackageFlags(PKG_Cooked)))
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
    state->SharedTopologyId = descriptor->TopologyId;
    state->SharedSpriteRendererId = descriptor->SpriteRendererId;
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
    state->bCanonicalSimulation = bCanonicalSimulation;
    state->DrawTransform = localToWorld;
    control->Material = pin;
    control->TargetScene = owner->GetWorld()->Scene;
    control->TargetOwner = owner;
    control->TargetWorldOrigin = owner->GetWorld()->OriginLocation;
    state->GpuRibbonPlayback = control;
    if (!LibraGpuPrivate::registerRibbonApproval(pin, approval, effect, dependencies,
        state->ScopeEpoch, control->Admission) || !pin->MatchesOnGameThread())
    {
        state->ScopeEpoch->close();
        control->Admission->close();
        LastError = TEXT("Private GPU Ribbon approval registration/revision was unavailable.");
        return false;
    }
    // The private bootstrap belongs to the source chain, not the legacy
    // State.ParticleResources anchor. Otherwise EVERY system permanently pins
    // an obsolete physical generation until Stop, starving mixed effects.
    // Its last real source/producer fence still controls retirement.
    const auto bootstrap = MakeShared<FLibraGpuParticleResources, ESPMode::ThreadSafe>(state->ScopeEpoch);
    bootstrap->PhysicalBudget = physical;
    bootstrap->MaterialLifetime = pin;
    bootstrap->TopologyId = descriptor->TopologyId;
    bootstrap->SpriteRendererId = descriptor->SpriteRendererId;
    control->Source = bootstrap;
    const auto scope = liberafx::gpu::captureGeneration(state->ScopeEpoch);
    const auto featureLevel = owner->GetWorld()->GetFeatureLevel();
    ENQUEUE_RENDER_COMMAND(LibraGpuBeginPrivateRibbon)(
        [state, control, pin, scope, featureLevel, bootstrap](FRHICommandListImmediate& commands)
        {
            const auto shaderMap = GetGlobalShaderMap(featureLevel);
            if (state->SharedTopologyId.IsValid() && (!shaderMap ||
                !shaderMap->HasShader(&FLibraGpuSharedTopologyGuardCS::GetStaticType(), 0) ||
                !shaderMap->HasShader(&FLibraGpuSharedSpriteVS::GetStaticType(), 0) ||
                !shaderMap->HasShader(&FLibraGpuSharedSpritePS::GetStaticType(), 0) ||
                (state->RibbonTrailPoints
                    ? (!shaderMap->HasShader(&FLibraGpuTrailTopologyCS::GetStaticType(), 0) ||
                        !shaderMap->HasShader(&FLibraGpuTrailGeometryCS::GetStaticType(), 0))
                    : (!shaderMap->HasShader(&FLibraGpuRibbonTopologyCS::GetStaticType(), 0) ||
                        !shaderMap->HasShader(&FLibraGpuRibbonGeometryCS::GetStaticType(), 0)))))
            {
                control->Failure.store(18);
                control->Admission->close();
                state->ScopeEpoch->close();
                control->Source.Reset();
                UE_LOG(LogTemp, Error, TEXT("Shared GPU topology shaders unavailable; neither renderer was admitted."));
                return;
            }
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
            bootstrap->bStrictRetirement = true;
            if (!state->DispatchParticles(commands, FLibraGpuFrame{}, bootstrap))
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
        state, owner->GetWorld()->Scene);
    bIsPlaying = true; // Initialization RECORDED, not GPU success/Host ACK.
    LastError.Reset();
    return true;
}
