// Included after State/readback utilities. Private Scene presentation only;
// no CPU Host/event/accepted-clock publication.
struct FLibraGpuRibbonPhysicalBudget final
{
    std::shared_ptr<std::atomic<uint32>> live;
    ~FLibraGpuRibbonPhysicalBudget()
    {
        if (live)
        {
            live->fetch_sub(1);
        }
    }
};
static auto ReserveLibraGpuRibbonPhysical(
    const std::shared_ptr<std::atomic<uint32>>& live) -> std::shared_ptr<FLibraGpuRibbonPhysicalBudget>
{
    auto physical=std::make_shared<FLibraGpuRibbonPhysicalBudget>();
    auto previous=live->load();
    while (previous<LibraGpuPrivate::retirementCapacity)
    {
        if (live->compare_exchange_weak(previous,previous+1))
        {
            physical->live=live;
            return physical;
        }
    }
    return {};
}
#if WITH_DEV_AUTOMATION_TESTS
static void AddLibraGpuRibbonScenePass(FRDGBuilder& graph,
    const TSharedRef<FLibraGpuParticleResources,ESPMode::ThreadSafe>& owner,int32 capacity,
    const FMatrix44f& projection,const FVector3f& translation,FRDGTextureRef target,FIntRect rect,
    liberafx::gpu::GenerationTicket admission, bool indexed)
{
    check(IsInRenderingThread());
    if (!target || !owner->RibbonGuard || !owner->RibbonVertices ||
        (indexed && (!owner->RibbonIndices || !owner->RibbonDrawArgs)) || capacity<=0 || capacity>int32(liberafx::gpu::OrderedRibbonWire::maxCapacity) ||
        !liberafx::gpu::captureGeneration(owner->ScopeEpoch).isCurrent() ||
        !liberafx::gpu::captureGeneration(owner->Epoch).isCurrent() ||
        (admission.origin && !admission.isCurrent()))
    {
        return;
    }
    const auto selector=(((owner->RecordedSourceSelector>>1)+1)<<1)|((owner->RecordedSourceSelector&1)^1);
    const auto key=liberafx::gpu::OrderedRibbonWire::DisplayKey{
        owner->RecordedScope,owner->RecordedNonce,selector,uint32(capacity),owner->RibbonPlanes,owner->RibbonProfile,owner->RibbonTrailPoints};
    if (!key.valid())
    {
        return;
    }
    const auto lease=MakeShared<FLibraGpuParticleConsumerLease,ESPMode::ThreadSafe>(owner,
        admission.origin?admission:liberafx::gpu::captureGeneration(owner->ScopeEpoch),selector);
    const auto completion=RHICreateGPUFence(TEXT("LibraGpu.RibbonSceneConsumer"));
    auto parameters=graph.AllocParameters<FLibraGpuRibbonRasterParameters>();
    parameters->VS.RibbonVertices=graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonVertices));
    parameters->VS.MeshState=graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonState));
    parameters->VS.ParticleReceipt=graph.CreateSRV(graph.RegisterExternalBuffer(owner->ParticleReceipt));
    parameters->VS.ParticleSelector=graph.CreateSRV(graph.RegisterExternalBuffer(owner->FrameSelector));
    parameters->VS.Guard=graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonGuard));
    parameters->IndirectArgs=indexed?graph.RegisterExternalBuffer(owner->RibbonDrawArgs):
        (owner->RibbonPlanes==2 || owner->RibbonProfile || owner->RibbonTrailPoints?
            graph.RegisterExternalBuffer(owner->RibbonGuard):nullptr);
    parameters->IndexBuffer=indexed?graph.RegisterExternalBuffer(owner->RibbonIndices):nullptr;
    parameters->VS.ExpectedScopeNonce=FUintVector4(uint32(key.scope),uint32(key.scope>>32),
        uint32(key.nonce),uint32(key.nonce>>32));
    parameters->VS.ExpectedSelector=selector; parameters->VS.Capacity=capacity;
    parameters->VS.Planes=owner->RibbonPlanes;
    parameters->VS.Profile=owner->RibbonProfile;
    parameters->VS.TrailPoints=owner->RibbonTrailPoints;
    parameters->VS.LocalToWorld=FMatrix44f::Identity;
    parameters->VS.ViewProjection=projection; parameters->VS.PreViewTranslation=translation;
    parameters->RenderTargets[0]=FRenderTargetBinding(target,ERenderTargetLoadAction::ELoad);
    TShaderMapRef<FLibraGpuRibbonVS> vertexShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraGpuRibbonPS> pixelShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    graph.AddPass(RDG_EVENT_NAME("LibraGpu.PrivateRibbonScene"),parameters,ERDGPassFlags::Raster,
        [parameters,vertexShader,pixelShader,lease,capacity,completion,rect,indexed](FRHICommandList& list)
        {
            // Only executed passes register fences. A culled view is NOT a consumer.
            if (!lease->Owner->RegisterConsumer(completion))
            {
                return;
            }
            if (lease->CanSubmit())
            {
                FGraphicsPipelineStateInitializer pipeline;
                list.ApplyCachedRenderTargets(pipeline);
                pipeline.BlendState=TStaticBlendState<CW_RGBA,BO_Add,BF_SourceAlpha,BF_InverseSourceAlpha,
                    BO_Add,BF_One,BF_InverseSourceAlpha>::GetRHI();
                pipeline.RasterizerState=TStaticRasterizerState<FM_Solid,CM_None>::GetRHI();
                pipeline.DepthStencilState=TStaticDepthStencilState<false,CF_Always>::GetRHI();
                pipeline.BoundShaderState.VertexDeclarationRHI=GEmptyVertexDeclaration.VertexDeclarationRHI;
                pipeline.BoundShaderState.VertexShaderRHI=vertexShader.GetVertexShader();
                pipeline.BoundShaderState.PixelShaderRHI=pixelShader.GetPixelShader();
                pipeline.PrimitiveType=PT_TriangleList;
                SetGraphicsPipelineState(list,pipeline,0);
                list.SetViewport(rect.Min.X,rect.Min.Y,0,rect.Max.X,rect.Max.Y,1);
                SetShaderParameters(list,vertexShader,vertexShader.GetVertexShader(),parameters->VS);
                list.SetStreamSource(0,nullptr,0);
                if (indexed)
                {
                    list.DrawIndexedPrimitiveIndirect(parameters->IndexBuffer->GetRHI(),parameters->IndirectArgs->GetRHI(),0);
                }
                else if (lease->Owner->RibbonPlanes==2 || lease->Owner->RibbonProfile || lease->Owner->RibbonTrailPoints)
                {
                    list.DrawPrimitiveIndirect(parameters->IndirectArgs->GetRHI(),8*sizeof(uint32));
                }
                else
                {
                    list.DrawPrimitive(0,capacity*2,1);
                }
            }
            list.WriteGPUFence(completion); // AFTER this view's actual draw, not graph construction.
        });
}

bool ULibraGpuEffectRuntime::BeginGpuRibbonPlaybackVerification()
{
    check(IsInGameThread());
    if (bCanonicalSimulation)
    {
        LastError=TEXT("Private GPU Ribbon requires explicit world-space particles; canonical draw mapping is unsupported.");
        return false;
    }
    const auto control=std::make_shared<FLibraGpuRibbonPlaybackControl>();
    const auto physical=ReserveLibraGpuRibbonPhysical(control->PhysicalLive);
    if (!physical)
    {
        LastError=TEXT("Private GPU Ribbon physical lifetime budget exhausted; nothing initialized.");
        return false;
    }
    if (!BeginSelectedVerification(false,true,physical))
    {
        return false;
    }
    // Root is explicitly empty and was initialized on RT by BeginSelected...
    control->Source=State->ParticleResources;
    State->GpuRibbonPlayback=control;
    State->PrivateGpuRibbonPlayback.store(true);
    LastError.Reset();
    return true;
}
#endif

#include "LibraGpuRibbonBegin.inc"
#include "LibraGpuRibbonPreviewBegin.inc"

bool ULibraGpuEffectRuntime::SetPrivateRibbonEmitterInputs(
    const FVector3f& position, const FMatrix44f& rows)
{
    check(IsInGameThread());
    const auto control = State ? State->GpuRibbonPlayback : nullptr;
    auto error = FString{};
    if (!State || !State->PrivateGpuRibbonPlayback.load() || !control || !control->Material ||
        position.ContainsNaN() || !IsFiniteAffineDrawTransform(rows) ||
        GetPrivateRibbonFailure(error))
    {
        // A rejected replacement must not leave the previous input/geometry
        // eligible for presentation. Stop preserves actual fence retirement.
        Stop();
        LastError = error.IsEmpty()
            ? TEXT("Private World GPU Ribbon inputs require a live cooked material scope, finite FloatX3 position and finite affine Matrix rows.")
            : error;
        return false;
    }
    // Validate the WHOLE snapshot first. No shared asset/program mutation,
    // generation reset, RT reference to the Host, or implicit local transform.
    control->EmitterPosition = position;
    control->EmitterRows = rows;
    control->bHasEmitterInputs = true;
    LastError.Reset();
    return true;
}

bool ULibraGpuEffectRuntime::RefreshPrivateRibbonPresentation()
{
    check(IsInGameThread());
    auto error = FString{};
    if (GetPrivateRibbonFailure(error) || !State->GpuRibbonPlayback->Material)
    {
        Stop(); // Both consumers close; physical work keeps its real fences.
        LastError = error.IsEmpty()
            ? TEXT("View-only GPU Ribbon regeneration requires the cooked material path, not the frozen PIE diagnostic.")
            : error;
        return false;
    }
    State->GpuRibbonPlayback->RefreshVisibilityOnGameThread();
    LastError.Reset();
    return true;
}

void ULibraGpuEffectRuntime::TickGpuRibbonPlayback(float deltaTime,float emissionDelta)
{
    check(IsInGameThread());
    if (!State || !State->PrivateGpuRibbonPlayback.load())
    {
        return;
    }
    const auto state=State.ToSharedRef();
    const auto control=state->GpuRibbonPlayback;
    const auto scope=liberafx::gpu::captureGeneration(state->ScopeEpoch);
    if (control && control->Preview && (!control->Preview->current() ||
        !control->PreviewSource.IsValid() || !control->PreviewProject.IsValid() ||
        !control->PreviewAuthority.IsValid()))
    {
        control->Failure.store(33);
        control->Admission->close();
        state->ScopeEpoch->close();
    }
    if (control && control->Material && !control->Material->MatchesOnGameThread())
    {
        control->Failure.store(10);
        control->Admission->close();
        state->ScopeEpoch->close();
    }
    auto position=FVector3f::ZeroVector;
    // Sample the actor's default emitter on GT before recording. Neither this
    // default nor a connected input transforms committed World history.
    auto localToWorld = FMatrix44f::Identity;
    auto placementSupported = false;
    if (Owner.IsValid())
    {
        if (state->bCanonicalSimulation)
        {
            localToWorld = bHasDrawTransform
                ? DrawTransform
                : FMatrix44f(Owner->GetActorTransform().ToMatrixWithScale());
            placementSupported = IsFiniteAffineDrawTransform(localToWorld) &&
                FMath::Abs(localToWorld.Determinant()) >= 1.e-8f;
        }
        else
        {
            placementSupported = LibraGpuPrivate::captureWorldRibbonEmitterPosition(
                Owner->GetActorTransform(), position, control && bool(control->Preview));
        }
    }
    if (control && (!placementSupported || ((control->Material || control->Preview) &&
        (!Owner.IsValid() || !Owner->GetWorld() ||
            Owner->GetWorld()->Scene != control->TargetScene ||
            (!state->bCanonicalSimulation && Owner->GetWorld()->OriginLocation != control->TargetWorldOrigin) ||
            (control->Preview && Owner->IsHidden())))))
    {
        control->Failure.store(21);
        control->Admission->close();
        state->ScopeEpoch->close();
    }
    if (!control || !scope.isCurrent() || control->Failure.load()!=0 || !placementSupported || !Owner.IsValid() ||
        !Owner->GetWorld() ||
        !FMath::IsFinite(deltaTime) || deltaTime<0 || !FMath::IsFinite(emissionDelta) || emissionDelta<0)
    {
        LastError=FString::Printf(TEXT("Private GPU Ribbon halted/revoked (failure %u); reapproval/reset required."),
            control ? control->Failure.load() : 1u);
        if (control)
        {
            auto expected = uint32(0);
            control->Failure.compare_exchange_strong(expected, 1);
            control->Admission->close();
            state->ScopeEpoch->close();
        }
        if (!placementSupported)
        {
            LastError=LibraGpuPrivate::worldRibbonPlacementError(control && bool(control->Preview));
        }
        return;
    }
    if (control->InFlight.load()>=2)
    {
        control->Failure.store(3); // Never silently drop a delta then resume with a time gap.
        control->Admission->close();
        state->ScopeEpoch->close();
        LastError=TEXT("Private GPU Ribbon recording backlog exceeded; frame not admitted, reset required.");
        return;
    }
    if (control->bHasEmitterInputs)
    {
        position = control->EmitterPosition;
    }
    const auto emitterRows = control->bHasEmitterInputs ? control->EmitterRows : EmitterTransform;
    const auto rate=DynamicSpawnRate>=0?DynamicSpawnRate:double(SpawnPerSecond);
    const auto time=control->Time+deltaTime;
    const auto amount=control->Remainder+rate*FMath::Min(deltaTime,emissionDelta);
    if (!FMath::IsFinite(rate) || rate<0 || !FMath::IsFinite(time) || time>MAX_flt ||
        !FMath::IsFinite(amount) || position.ContainsNaN() ||
        !IsFiniteAffineDrawTransform(emitterRows) || control->Frame==MAX_uint32)
    {
        LastError=TEXT("Private GPU Ribbon input/clock/count is unsupported; nothing recorded.");
        control->Failure.store(4);
        control->Admission->close();
        state->ScopeEpoch->close();
        return;
    }
    const auto bounded=DynamicSpawnRate>=0?amount:FMath::Min(amount,double(state->Capacity));
    const auto whole=FMath::FloorToDouble(bounded);
    auto count=uint32(FMath::Min(whole,double(state->Capacity)));
    count+=FMath::Min(uint32(state->Capacity)-count,PendingBurst);
    const auto ordinal=control->Frame;
    // Bounds outstanding PHYSICAL generations, including queued retirements
    // and quarantines. CPU command completion is not reusable GPU capacity.
    const auto physical=ReserveLibraGpuRibbonPhysical(control->PhysicalLive);
    if (!physical)
    {
        control->Failure.store(5);
        control->Admission->close();
        state->ScopeEpoch->close();
        LastError=TEXT("Private GPU Ribbon physical lifetime budget exhausted; reset required.");
        return;
    }
    auto frame=FLibraGpuFrame{};
    frame.SpawnStart=control->Cursor; frame.SpawnCount=count; frame.Frame=ordinal;
    frame.Delta=deltaTime; frame.Time=float(time); frame.Seed=uint32(EmitterSeed);
    frame.Position=position; frame.EmitterTransform=emitterRows; // Owned complete input snapshot.
    control->InFlight.fetch_add(1);
    ENQUEUE_RENDER_COMMAND(LibraGpuRibbonPlayback)(
        [state,control,scope,ordinal,frame,physical,localToWorld](FRHICommandListImmediate& commands)
        {
            struct Finish final {
                std::shared_ptr<FLibraGpuRibbonPlaybackControl> control;
                ~Finish() { control->InFlight.fetch_sub(1); }
            } finish{control};
            if (!scope.isCurrent() || control->Failure.load()!=0 || control->RecordedFrame!=ordinal ||
                !control->Source || (control->Material && !control->Material->IsCurrent()))
            {
                auto expected = uint32(0);
                control->Failure.compare_exchange_strong(expected, 1);
                control->Admission->close();
                state->ScopeEpoch->close();
                control->Source.Reset(); // Blank, not an old successful fallback.
                return;
            }
            if (state->bCanonicalSimulation)
            {
                state->DrawTransform = localToWorld;
            }
            auto error=FString{};
            auto next=state->RecordInactiveFrame(commands,frame,error,control->Source,{},true,physical);
            if (!next)
            {
                UE_LOG(LogTemp,Error,TEXT("Private GPU Ribbon producer failed: %s"),*error);
                control->Failure.store(2);
                control->Admission->close();
                state->ScopeEpoch->close();
                control->Source.Reset();
                return;
            }
            if (!scope.isCurrent() || (control->Material && !control->Material->IsCurrent()))
            {
                control->Failure.store(10);
                control->Admission->close();
                state->ScopeEpoch->close();
                control->Source.Reset();
                return; // Local next retains actual producer/source fences on retirement.
            }
            control->Source=next;
            ++control->RecordedFrame; // Descriptor transport ONLY. GPU Guard selects visibility.
        });
    ++control->Frame;
    control->Time=time; control->Remainder=bounded-whole;
    control->Cursor=(control->Cursor+count)%uint32(state->Capacity);
    PendingBurst=0; // Intent recorded; NOT a GPU success/event publication.
    LastError.Reset();
}

bool ULibraGpuEffectRuntime::GetPrivateRibbonFailure(FString& error) const
{
    check(IsInGameThread());
    const auto control = State ? State->GpuRibbonPlayback : nullptr;
    auto position = FVector3f::ZeroVector;
    const auto placementSupported = Owner.IsValid() &&
        LibraGpuPrivate::captureWorldRibbonEmitterPosition(Owner->GetActorTransform(), position,
            control && bool(control->Preview));
    if (!control || (!control->Material && !control->Preview) || control->Failure.load() != 0 ||
        !liberafx::gpu::captureGeneration(State->ScopeEpoch).isCurrent() ||
        (control->Material && !control->Material->MatchesOnGameThread()) ||
        (control->Preview && (!control->Preview->current() || !control->PreviewSource.IsValid() ||
            !control->PreviewProject.IsValid() || !control->PreviewAuthority.IsValid())) || !Owner.IsValid() ||
        !Owner->GetWorld() || Owner->GetWorld()->Scene != control->TargetScene ||
        Owner->GetWorld()->OriginLocation != control->TargetWorldOrigin ||
        (control->Preview && Owner->IsHidden()) || !placementSupported)
    {
        if (!placementSupported)
        {
            error = LibraGpuPrivate::worldRibbonPlacementError(control && bool(control->Preview));
            return true;
        }
        if (control && Owner.IsValid() && Owner->GetWorld() &&
            Owner->GetWorld()->OriginLocation != control->TargetWorldOrigin)
        {
            error = TEXT("GPU Ribbon World origin changed during playback; absolute World particles/Trail are not silently rebased. Stop and explicitly replay with a fresh scope.");
            return true;
        }
        if (control && control->Preview && LastError.IsEmpty())
        {
            switch (control->Failure.load())
            {
            case 14:
            case 30: error = TEXT("GPU PIE vertex-RGBA preview rejected its view/target/feature level or consumer fence; no fallback."); return true;
            case 31: error = TEXT("GPU PIE preview global shader/binding/RHI initialization is unavailable or scope was revoked; no fallback shader."); return true;
            case 32: error = TEXT("GPU PIE preview empty-root recording failed; no old-frame fallback."); return true;
            case 33: error = TEXT("GPU PIE preview source/project/owner approval was revoked or destroyed; explicit replay requires new approval."); return true;
            }
        }
        error = LastError.IsEmpty() ?
            FString::Printf(TEXT("Private GPU Ribbon stopped/revoked/failed (%u); no fallback."),
                control ? control->Failure.load() : 1u) : LastError;
        return true;
    }
    error.Reset();
    return false;
}

bool ULibraGpuEffectRuntime::IsPrivateRibbonMaterialReady() const
{
    check(IsInGameThread());
    return State && State->GpuRibbonPlayback && State->GpuRibbonPlayback->MaterialReady.load() &&
        State->GpuRibbonPlayback->Failure.load() == 0 &&
        liberafx::gpu::captureGeneration(State->ScopeEpoch).isCurrent() &&
        State->GpuRibbonPlayback->Material &&
        State->GpuRibbonPlayback->Material->MatchesOnGameThread();
}

bool ULibraGpuEffectRuntime::IsPrivateRibbonPreviewReady() const
{
    check(IsInGameThread());
    auto failure = FString{};
    return State && State->GpuRibbonPlayback && State->GpuRibbonPlayback->Preview &&
        State->GpuRibbonPlayback->MaterialReady.load() && !GetPrivateRibbonFailure(failure);
}

#if WITH_DEV_AUTOMATION_TESTS
struct FLibraGpuRibbonDrawWork final
{
    TSharedPtr<FLibraGpuParticleResources,ESPMode::ThreadSafe> Owner;
    TRefCountPtr<IPooledRenderTarget> Target;
    TRefCountPtr<IPooledRenderTarget> LegacyTarget;
    FGPUFenceRHIRef Completion;
    TUniquePtr<FRHIGPUBufferReadback> Validation; // Only explicit verification allocates staging.
    TUniquePtr<FRHIGPUBufferReadback> MeshValidation;
    TUniquePtr<FRHIGPUTextureReadback> PixelValidation;
    TUniquePtr<FRHIGPUTextureReadback> LegacyPixelValidation;
    TUniquePtr<FRHIGPUBufferReadback> IndexedArgsValidation;
    TUniquePtr<FRHIGPUBufferReadback> RejectedArgsValidation, RejectedGuardValidation;
    TUniquePtr<FRHIGPUBufferReadback> VertexValidation; // Dev-only actual vertex/duplicate oracle.
    TUniquePtr<FRHIGPUBufferReadback> TrailMetaValidation, TrailSamplesValidation, TrailParticleValidation;
    bool ValidationReady() const
    {
        return !Validation || (Validation->IsReady() && MeshValidation->IsReady() && PixelValidation->IsReady() &&
            LegacyPixelValidation->IsReady() && IndexedArgsValidation->IsReady() &&
            RejectedArgsValidation->IsReady() && RejectedGuardValidation->IsReady() &&
            (!VertexValidation || VertexValidation->IsReady()) &&
            (!TrailMetaValidation || (TrailMetaValidation->IsReady() &&
                TrailSamplesValidation->IsReady() && TrailParticleValidation->IsReady())));
    }
};
static auto LibraGpuRibbonRetentions()
    -> std::array<TSharedPtr<FLibraGpuRibbonDrawWork,ESPMode::ThreadSafe>,8>&
{
    static auto retained=std::array<TSharedPtr<FLibraGpuRibbonDrawWork,ESPMode::ThreadSafe>,8>{};
    return retained; // RT only; unwritten/unknown fences retain the WHOLE cohort.
}
static auto RecordLibraGpuRibbonDraw(FRHICommandListImmediate& commands,
    const TSharedRef<FLibraGpuParticleResources,ESPMode::ThreadSafe>& owner,int32 capacity,
    const FMatrix44f& projection,bool validation) -> TSharedPtr<FLibraGpuRibbonDrawWork,ESPMode::ThreadSafe>
{
    check(IsInRenderingThread());
    if (!owner->RibbonGuard || !owner->RibbonVertices || !owner->RibbonIndices || !owner->RibbonDrawArgs ||
        capacity<=0 || capacity>int32(liberafx::gpu::OrderedRibbonWire::maxCapacity) ||
        !liberafx::gpu::captureGeneration(owner->ScopeEpoch).isCurrent() ||
        !liberafx::gpu::captureGeneration(owner->Epoch).isCurrent())
    {
        return nullptr;
    }
    for (auto row=0;row<4;++row)
    {
        for (auto column=0;column<4;++column)
        {
            if (!FMath::IsFinite(projection.M[row][column]))
            {
                return nullptr;
            }
        }
    }
    auto& retained=LibraGpuRibbonRetentions();
    auto slot=retained.size();
    for (auto index=std::size_t{};index<retained.size();++index)
    {
        if (retained[index] && retained[index]->Completion && retained[index]->Completion->Poll() &&
            retained[index]->ValidationReady())
        {
            retained[index].Reset();
        }
        if (!retained[index])
        {
            slot=index;
        }
    }
    if (slot==retained.size())
    {
        return nullptr;
    }
    const auto work=MakeShared<FLibraGpuRibbonDrawWork,ESPMode::ThreadSafe>();
    retained[slot]=work; // Reserve before GPU work or target allocation.
    work->Owner=owner;
    work->Completion=RHICreateGPUFence(TEXT("LibraGpu.RibbonFinalConsumer"));
    if (!work->Completion)
    {
        return nullptr; // Quarantined; never pretend a missing fence completed.
    }
    FRDGBuilder graph(commands);
    auto target=graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(64,64),PF_R8G8B8A8,
        FClearValueBinding::Transparent,TexCreate_RenderTargetable|TexCreate_ShaderResource),TEXT("LibraGpu.PrivateRibbon"));
    AddClearRenderTargetPass(graph,target,FLinearColor::Transparent);
    AddLibraGpuRibbonScenePass(graph,owner,capacity,projection,FVector3f::ZeroVector,target,FIntRect(0,0,64,64));
    if (validation)
    {
        work->Validation=MakeUnique<FRHIGPUBufferReadback>(TEXT("LibraGpu.RibbonValidationOnly"));
        work->MeshValidation=MakeUnique<FRHIGPUBufferReadback>(TEXT("LibraGpu.RibbonMeshValidationOnly"));
        work->PixelValidation=MakeUnique<FRHIGPUTextureReadback>(TEXT("LibraGpu.RibbonPixelsValidationOnly"));
        work->LegacyPixelValidation=MakeUnique<FRHIGPUTextureReadback>(TEXT("LibraGpu.RibbonLegacyPixelsValidationOnly"));
        work->IndexedArgsValidation=MakeUnique<FRHIGPUBufferReadback>(TEXT("LibraGpu.RibbonIndexedArgsValidationOnly"));
        // DEV-only A/B oracle: legacy triangle-soup command, identical source,
        // projection, viewport and blending. Never a production fallback.
        const auto legacyTarget=graph.CreateTexture(target->Desc,TEXT("LibraGpu.RibbonLegacyComparison"));
        AddClearRenderTargetPass(graph,legacyTarget,FLinearColor::Transparent);
        AddLibraGpuRibbonScenePass(graph,owner,capacity,projection,FVector3f::ZeroVector,
            legacyTarget,FIntRect(0,0,64,64),{},false);
        work->LegacyTarget=graph.ConvertToExternalTexture(legacyTarget);
        AddEnqueueCopyPass(graph,work->LegacyPixelValidation.Get(),legacyTarget);
        AddEnqueueCopyPass(graph,work->IndexedArgsValidation.Get(),
            graph.RegisterExternalBuffer(owner->RibbonDrawArgs),LibraGpuPrivate::ribbonIndexedArgumentWords*sizeof(uint32));
        // Isolated fresh Guard/args, with REAL produced mesh/receipt/selector
        // inputs and an intentionally wrong expected selector. No synthetic
        // receipt and no write to the real immutable owner's Guard/arguments.
        const auto rejectedGuard=graph.CreateBuffer(owner->RibbonGuard->Desc,TEXT("Ribbon.RejectedGuardOracle"));
        const auto rejectedArgs=graph.CreateBuffer(owner->RibbonDrawArgs->Desc,TEXT("Ribbon.RejectedArgsOracle"));
        AddClearUAVPass(graph,graph.CreateUAV(rejectedGuard),0);
        AddClearUAVPass(graph,graph.CreateUAV(rejectedArgs),0);
        auto rejected=graph.AllocParameters<FLibraGpuRibbonGuardCS::FParameters>();
        rejected->MeshState=graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonState));
        rejected->ParticleReceipt=graph.CreateSRV(graph.RegisterExternalBuffer(owner->ParticleReceipt));
        rejected->ParticleSelector=graph.CreateSRV(graph.RegisterExternalBuffer(owner->FrameSelector));
        rejected->PreviousGuard=graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonGuard));
        rejected->PreviousMeshState=rejected->MeshState;
        rejected->PreviousReceipt=rejected->ParticleReceipt;
        rejected->Guard=graph.CreateUAV(rejectedGuard);
        rejected->DrawArgs=graph.CreateUAV(rejectedArgs);
        rejected->ExpectedScopeNonce=FUintVector4(uint32(owner->RecordedScope),uint32(owner->RecordedScope>>32),
            uint32(owner->RecordedNonce),uint32(owner->RecordedNonce>>32));
        rejected->Capacity=capacity;
        const auto selector=(((owner->RecordedSourceSelector>>1)+1)<<1)|((owner->RecordedSourceSelector&1)^1);
        rejected->ExpectedSelector=selector^1u;
        rejected->Bootstrap=1;
        rejected->Planes=owner->RibbonPlanes;
        rejected->Profile=owner->RibbonProfile;
        rejected->TrailPoints=owner->RibbonTrailPoints;
        TShaderMapRef<FLibraGpuRibbonGuardCS> guardShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        FComputeShaderUtils::AddPass(graph,RDG_EVENT_NAME("LibraGpu.RejectedIndexedArgsOracle"),
            guardShader,rejected,FIntVector(1,1,1));
        work->RejectedArgsValidation=MakeUnique<FRHIGPUBufferReadback>(TEXT("Ribbon.RejectedIndexedArgsValidationOnly"));
        work->RejectedGuardValidation=MakeUnique<FRHIGPUBufferReadback>(TEXT("Ribbon.RejectedGuardValidationOnly"));
        AddEnqueueCopyPass(graph,work->RejectedArgsValidation.Get(),rejectedArgs,5*sizeof(uint32));
        AddEnqueueCopyPass(graph,work->RejectedGuardValidation.Get(),rejectedGuard,sizeof(uint32));
        AddEnqueueCopyPass(graph,work->Validation.Get(),graph.RegisterExternalBuffer(owner->RibbonGuard),owner->RibbonPlanes==2 || owner->RibbonProfile || owner->RibbonTrailPoints?48:32);
        // One written edge is enough to check exact duplicate output identity;
        // empty generations never interpret its uninitialized vertex prefix.
        {
            work->VertexValidation=MakeUnique<FRHIGPUBufferReadback>(TEXT("LibraGpu.CrossGeometryValidationOnly"));
            AddEnqueueCopyPass(graph,work->VertexValidation.Get(),graph.RegisterExternalBuffer(owner->RibbonVertices),
                6*owner->RibbonPlanes*(owner->RibbonProfile?16:1)*48);
        }
        if (owner->RibbonTrailPoints)
        {
            work->TrailMetaValidation=MakeUnique<FRHIGPUBufferReadback>(TEXT("LibraGpu.TrailMetaValidationOnly"));
            work->TrailSamplesValidation=MakeUnique<FRHIGPUBufferReadback>(TEXT("LibraGpu.TrailSamplesValidationOnly"));
            work->TrailParticleValidation=MakeUnique<FRHIGPUBufferReadback>(TEXT("LibraGpu.TrailActualParticleValidationOnly"));
            AddEnqueueCopyPass(graph,work->TrailMetaValidation.Get(),graph.RegisterExternalBuffer(owner->RibbonTrailMeta),(capacity+1)*16);
            AddEnqueueCopyPass(graph,work->TrailSamplesValidation.Get(),graph.RegisterExternalBuffer(owner->RibbonTrailSamples),owner->RibbonTrailPoints*32);
            AddEnqueueCopyPass(graph,work->TrailParticleValidation.Get(),graph.RegisterExternalBuffer(owner->Particles),80);
        }
        AddEnqueueCopyPass(graph,work->MeshValidation.Get(),graph.RegisterExternalBuffer(owner->RibbonState),80);
        AddEnqueueCopyPass(graph,work->PixelValidation.Get(),target);
    }
    work->Target=graph.ConvertToExternalTexture(target);
    if (!owner->RegisterConsumer(work->Completion))
    {
        return nullptr;
    }
    graph.Execute();
    commands.WriteGPUFence(work->Completion); // AFTER executed draw and optional validation consumer.
    return work;
}

// DEV-only actual GPU argument and pixel oracle; not part of playback.
static bool ValidateLibraGpuRibbonIndexedDraw(const FLibraGpuRibbonDrawWork& work,uint32 expectedVertices)
{
    if (!work.Completion || !work.Completion->Poll() || !work.ValidationReady())
    {
        return false;
    }
    const auto args=static_cast<const uint32*>(work.IndexedArgsValidation->Lock(5*sizeof(uint32)));
    const auto argsValid=args && args[0]==expectedVertices && args[1]==1 && args[2]==0 && args[3]==0 && args[4]==0;
    if (args)
    {
        work.IndexedArgsValidation->Unlock();
    }
    const auto rejectedArgs=static_cast<const uint32*>(work.RejectedArgsValidation->Lock(5*sizeof(uint32)));
    const auto rejectedGuard=static_cast<const uint32*>(work.RejectedGuardValidation->Lock(sizeof(uint32)));
    const auto rejectValid=rejectedArgs && rejectedGuard && (*rejectedGuard&2u)!=0 && *rejectedGuard!=1u &&
        rejectedArgs[0]==0 && rejectedArgs[1]==0 && rejectedArgs[2]==0 && rejectedArgs[3]==0 && rejectedArgs[4]==0;
    if (rejectedArgs)
    {
        work.RejectedArgsValidation->Unlock();
    }
    if (rejectedGuard)
    {
        work.RejectedGuardValidation->Unlock();
    }
    auto pitch=int32{}, legacyPitch=int32{};
    const auto pixels=static_cast<const uint8*>(work.PixelValidation->Lock(pitch));
    const auto legacy=static_cast<const uint8*>(work.LegacyPixelValidation->Lock(legacyPitch));
    auto equal=pixels && legacy && pitch>=64 && legacyPitch>=64;
    for (auto y=0;equal && y<64;++y)
    {
        equal=FMemory::Memcmp(pixels+y*pitch*4,legacy+y*legacyPitch*4,64*4)==0;
    }
    if (pixels)
    {
        work.PixelValidation->Unlock();
    }
    if (legacy)
    {
        work.LegacyPixelValidation->Unlock();
    }
    auto duplicates=true;
    if (expectedVertices)
    {
        const auto count=6*work.Owner->RibbonPlanes*(work.Owner->RibbonProfile?16u:1u);
        const auto vertices=static_cast<const FVector4f*>(work.VertexValidation->Lock(count*48));
        duplicates=vertices && expectedVertices<=count;
        for (auto index=0u;duplicates && index<expectedVertices;++index)
        {
            duplicates=FMemory::Memcmp(vertices+index*3,
                vertices+LibraGpuPrivate::ribbonQuadVertexIndex(index)*3,48)==0;
        }
        if (vertices)
        {
            work.VertexValidation->Unlock();
        }
    }
    return argsValid && rejectValid && equal && duplicates;
}

// Validation-only staging consumer. Never called by Tick/the Scene pass and
// never feeds a camera, vertex stream, display descriptor or Host publication.
static auto ValidateLibraGpuRibbonDraw(const FLibraGpuRibbonDrawWork& work,int32 capacity,
    bool wave,float capturedTime,const FVector3f& emitterOrigin) -> bool
{
    if (!work.Completion || !work.Completion->Poll() || !work.Validation ||
        !work.ValidationReady())
    {
        return false;
    }
    using Wire=liberafx::gpu::OrderedRibbonWire;
    auto guard=Wire::Guard{};
    const auto* words=work.Validation->Lock(sizeof(guard));
    if (!words)
    {
        return false;
    }
    FMemory::Memcpy(guard.data(),words,sizeof(guard));
    work.Validation->Unlock();
    const auto selector=(((work.Owner->RecordedSourceSelector>>1)+1)<<1) |
        ((work.Owner->RecordedSourceSelector&1)^1);
    const auto key=Wire::DisplayKey{work.Owner->RecordedScope,work.Owner->RecordedNonce,selector,uint32(capacity),work.Owner->RibbonPlanes,work.Owner->RibbonProfile,work.Owner->RibbonTrailPoints};
    auto state=Wire::State{};
    words=work.MeshValidation->Lock(sizeof(state));
    if (!words)
    {
        return false;
    }
    FMemory::Memcpy(state.data(),words,sizeof(state));
    work.MeshValidation->Unlock();
    auto receipt=std::array<uint32,9>{};
    for (auto index=std::size_t{};index<receipt.size();++index)
    {
        receipt[index]=state[index+1];
    }
    auto pitch=int32{};
    const auto* pixels=static_cast<const uint8*>(work.PixelValidation->Lock(pitch));
    auto lit=false;
    if (pixels && pitch>=64)
    {
        for (auto y=0;y<64;++y)
        {
            for (auto x=0;x<64;++x)
            {
                const auto* pixel=pixels+(y*pitch+x)*4;
                lit=lit || pixel[0]!=0 || pixel[1]!=0 || pixel[2]!=0;
            }
        }
    }
    if (pixels)
    {
        work.PixelValidation->Unlock();
    }
    auto crossValid=true;
    auto anchorWidth=FVector4f(emitterOrigin,.1f);
    auto headWidth=FVector4f(emitterOrigin+FVector3f(.25f,0,0),.1f);
    auto anchorColor=FVector4f(1,.7f,.2f,1), headColor=anchorColor;
    if (key.trailPoints)
    {
        const auto meta=static_cast<const uint32*>(work.TrailMetaValidation->Lock((capacity+1)*16));
        const auto samples=static_cast<const FVector4f*>(work.TrailSamplesValidation->Lock(key.trailPoints*32));
        const auto particle=static_cast<const FVector4f*>(work.TrailParticleValidation->Lock(80));
        auto storedTime=float{};
        if (meta)
        {
            FMemory::Memcpy(&storedTime,meta+capacity*4,4);
        }
        crossValid=meta && samples && particle && meta[0]==1 && meta[1]==0 && meta[2]==1 && meta[3]==0 &&
            storedTime==capturedTime; // One true anchor + live head below minDistance1.
        if (samples && particle)
        {
            anchorWidth=samples[0]; anchorColor=samples[1];
            headWidth=FVector4f(particle[0].X,particle[0].Y,particle[0].Z,particle[3].X);
            headColor=particle[2];
            crossValid=crossValid && FVector3f(anchorWidth).Equals(emitterOrigin,1e-6f) &&
                (FVector3f(headWidth)-FVector3f(anchorWidth)).Size()>1e-6f;
        }
        if (meta)
        {
            work.TrailMetaValidation->Unlock();
        }
        if (samples)
        {
            work.TrailSamplesValidation->Unlock();
        }
        if (particle)
        {
            work.TrailParticleValidation->Unlock();
        }
    }
    if (key.planes==2 || key.profile || key.trailPoints)
    {
        const auto historyValid=crossValid;
        crossValid=false;
        if (work.VertexValidation && work.VertexValidation->IsReady())
        {
            const auto vertexBytes=6*key.planes*(key.profile?16:1)*48;
            const auto vertices=static_cast<const FVector4f*>(work.VertexValidation->Lock(vertexBytes));
            const auto args=static_cast<const uint32*>(work.Validation->Lock(48));
            if (vertices && args)
            {
                auto crossGuard=Wire::CrossGuard{};
                FMemory::Memcpy(crossGuard.data(),args,sizeof(crossGuard));
                const auto point=[vertices](uint32 index) { return FVector3f(vertices[index*3].X,vertices[index*3].Y,vertices[index*3].Z); };
                crossValid=historyValid && Wire::indirectGuardMatches(crossGuard,key,state,receipt);
                for (auto segment=0u;segment<(key.profile?16u:1u);++segment)
                {
                    const auto base=segment*6*key.planes;
                    if (key.planes==2)
                    {
                        const auto widthA=point(base+1)-point(base), widthB=point(base+7)-point(base+6);
                        crossValid=crossValid &&
                            (point(base)+point(base+1)).Equals(point(base+6)+point(base+7),1e-5f) &&
                            (point(base+2)+point(base+5)).Equals(point(base+8)+point(base+11),1e-5f) &&
                            FMath::IsNearlyEqual(widthA.Size(),widthB.Size(),1e-5f) &&
                            FMath::Abs(FVector3f::DotProduct(widthA,widthB))<1e-5f;
                        for (auto index=0u;index<6u;++index)
                        {
                            crossValid=crossValid &&
                                vertices[(base+index)*3+1].Equals(vertices[(base+index+6)*3+1],1e-5f) &&
                                FMath::IsNearlyEqual(vertices[(base+index)*3].W,vertices[(base+index+6)*3].W,1e-5f) &&
                                FMath::IsNearlyEqual(vertices[(base+index)*3+2].X,vertices[(base+index+6)*3+2].X,1e-5f);
                        }
                    }
                    if (key.profile || key.trailPoints)
                    {
                        const auto pieces=key.profile?16u:1u;
                        crossValid=crossValid && state[14]==1 && state[15]==pieces*6*key.planes;
                        for (auto endpoint=0u;endpoint<2u;++endpoint)
                        {
                            const auto u=float(segment+endpoint)/float(pieces);
                            const auto a=base+(endpoint?2u:0u), b=base+(endpoint?5u:1u);
                            const auto center=(point(a)+point(b))*.5f;
                            // Explicit white fixture: sizeX=.1, scale2, linear
                            // taper1->0; optional A=.5/F=1/R=1/P=0 at t=.25.
                            const auto multiplier=wave?1+.5f*FMath::Sin(2*PI*(u-capturedTime)):1.f;
                            const auto baseWidth=FMath::Lerp(anchorWidth.W,headWidth.W,u);
                            const auto expected=baseWidth*(key.profile?2*(1-u)*multiplier:1.f);
                            const auto expectedCenter=FMath::Lerp(FVector3f(anchorWidth),FVector3f(headWidth),u);
                            crossValid=crossValid && center.Equals(expectedCenter,1e-5f) &&
                                FMath::IsNearlyEqual((point(b)-point(a)).Size(),expected,1e-5f) &&
                                FMath::IsNearlyEqual(vertices[a*3].W,u,1e-6f) &&
                                (!key.trailPoints || vertices[a*3+1].Equals(FMath::Lerp(anchorColor,headColor,u),1e-5f));
                        }
                    }
                }
            }
            if (vertices)
            {
                work.VertexValidation->Unlock();
            }
            if (args)
            {
                work.Validation->Unlock();
            }
        }
    }
    return pixels && Wire::guardMatches(guard,key) && Wire::matches(state,receipt,selector,uint32(capacity),key.planes,key.profile,key.trailPoints) &&
        state[14]!=0 && lit && crossValid;
}

bool ULibraGpuEffectRuntime::VerifyGpuRibbonPresentation(bool validation, bool cross, bool profile, bool wave, bool trail)
{
    check(IsInGameThread());
    if (!BeginSelectedVerification(false,true))
    {
        return false;
    }
    const auto state=State.ToSharedRef();
    state->RibbonPlanes=cross?2u:1u;
    state->RibbonProfile=profile?1u:0u;
    state->RibbonTrailPoints=trail?8u:0u;
    state->RibbonTrailMinDistance=trail?1.f:0.f;
    if (profile)
    {
        state->RibbonWidthKeys={0,1,0,0,1.f/3,1.f/3,1,3, 1,0,0,0,1.f/3,1.f/3,1,3};
        state->RibbonWidthScale=2;
        state->RibbonWidthWaveEnabled=wave?1u:0u;
        state->RibbonWidthWave=FVector4f(.5f,1,1,0);
    }
    auto completed=false;
    auto error=FString{};
    ENQUEUE_RENDER_COMMAND(LibraGpuPrivateRibbon)(
        [state,validation,wave,trail,&completed,&error](FRHICommandListImmediate& commands)
        {
            auto source=state->ParticleResources;
            if (source->RibbonWidthKeyUpload)
            {
                error=TEXT("Fresh verification scope inherited an old width-key upload.");
                return;
            }
            if (source->RibbonIndices || source->RibbonDrawArgs)
            {
                error=TEXT("Fresh verification scope inherited indexed submission buffers.");
                return;
            }
            auto draws=std::array<TSharedPtr<FLibraGpuRibbonDrawWork,ESPMode::ThreadSafe>,4>{};
            auto firstWidthKeys=std::shared_ptr<const FLibraGpuRibbonWidthKeyUpload>{};
            auto firstIndices=TRefCountPtr<FRDGPooledBuffer>{};
            const auto emitterOrigin=FVector3f::ZeroVector;
            const auto frameCount=trail?4u:2u;
            for (auto index=0u;index<frameCount;++index)
            {
                auto frame=FLibraGpuFrame{};
                frame.SpawnStart=index; frame.SpawnCount=1; frame.Seed=27;
                frame.Time=(wave?.25f:0.f)+(trail?index*.1f:0.f); frame.Delta=trail && index?.1f:0.f;
                // Explicit kernel fixture input, NOT accepted Actor placement.
                frame.Position=FVector3f(index*0.25f,0,0);
                if (trail && index)
                {
                    frame.SpawnCount=0; // SAME particle moves through real Update, not another Chain point.
                }
                if (trail && index==2)
                {
                    frame.Time=(wave?.25f:0.f)+3.1f;
                    frame.Delta=3; // Actual fixture lifetime2: death must clear the track.
                }
                if (trail && index==3)
                {
                    frame.Time=(wave?.25f:0.f)+3.2f;
                    frame.Delta=0; frame.SpawnStart=0; frame.SpawnCount=1;
                    frame.Position=emitterOrigin+FVector3f(.5f,0,0); // Reuse SLOT0, fresh birthID2, no old history.
                }
                auto candidate=state->RecordInactiveFrame(commands,frame,error,source,{},true);
                if (!candidate)
                {
                    return;
                }
                if (!candidate->RibbonIndices || !candidate->RibbonDrawArgs ||
                    (firstIndices && candidate->RibbonIndices!=firstIndices) ||
                    (source->RibbonDrawArgs && candidate->RibbonDrawArgs==source->RibbonDrawArgs))
                {
                    error=TEXT("Index upload must be shared; indexed arguments must belong to each immutable generation.");
                    return;
                }
                firstIndices=candidate->RibbonIndices;
                if (state->RibbonProfile)
                {
                    const auto& keys=candidate->RibbonWidthKeyUpload;
                    if (!keys || !keys->Buffer || !keys->matches(state->RibbonWidthKeys) ||
                        (firstWidthKeys && (keys!=firstWidthKeys ||
                            keys->Buffer.GetReference()!=firstWidthKeys->Buffer.GetReference())))
                    {
                        error=TEXT("Unchanged profile must share its immutable upload across real GPU generations.");
                        return;
                    }
                    if (!firstWidthKeys)
                    {
                        firstWidthKeys=keys;
                        auto changed=state->RibbonWidthKeys;
                        changed[1]+=1.f;
                        if (keys->matches(changed))
                        {
                            error=TEXT("Changed packed profile values must miss the upload cache.");
                            return;
                        }
                        changed=state->RibbonWidthKeys;
                        changed.RemoveAt(changed.Num()-1);
                        if (keys->matches(changed))
                        {
                            error=TEXT("Changed packed profile length must miss the upload cache.");
                            return;
                        }
                        changed=state->RibbonWidthKeys;
                        // Set the bits explicitly, independent of fast-math's
                        // treatment of a floating-point unary minus on zero.
                        const auto negativeZeroBits=0x80000000u;
                        FMemory::Memcpy(changed.GetData(),&negativeZeroBits,sizeof(negativeZeroBits));
                        if (keys->matches(changed) || !keys->matches(state->RibbonWidthKeys))
                        {
                            error=TEXT("Upload keys must be an independent, byte-exact immutable snapshot.");
                            return;
                        }
                    }
                }
                else if (candidate->RibbonWidthKeyUpload)
                {
                    error=TEXT("Profile-less Ribbon must not retain a width-key upload.");
                    return;
                }
                const auto projection=FMatrix44f(trail?FPlane4f(0,0,0,0):FPlane4f(2,0,0,0),
                    trail?FPlane4f(2,0,0,0):FPlane4f(0,0,0,0),
                    FPlane4f(0,4,0,0),FPlane4f(-0.75f-2*(trail?emitterOrigin.Y:emitterOrigin.X),
                        -4*emitterOrigin.Z,0.5f,1));
                draws[index]=RecordLibraGpuRibbonDraw(commands,candidate.ToSharedRef(),state->Capacity,
                    projection,validation);
                if (!draws[index])
                {
                    return;
                }
                source=candidate.ToSharedRef();
            }
            commands.SubmitCommandsAndFlushGPU();
            commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
            const auto deadline=FPlatformTime::Seconds()+5.0;
            while (FPlatformTime::Seconds()<deadline)
            {
                auto allComplete=true;
                for (auto index=0u;index<frameCount;++index)
                {
                    allComplete=allComplete && draws[index]->Completion->Poll();
                }
                if (allComplete)
                {
                    completed=true;
                    break;
                }
                FPlatformProcess::SleepNoStats(0.001f);
            }
            if (completed && validation)
            {
                // First generation is intentionally empty (one point).
                for (auto index=0u;index<frameCount;++index)
                {
                    const auto& draw=draws[index];
                    if (!draw->ValidationReady())
                    {
                        completed=false;
                        break;
                    }
                    const auto* words=static_cast<const uint32*>(draw->Validation->Lock(32));
                    using Wire=liberafx::gpu::OrderedRibbonWire;
                    auto guard=Wire::Guard{};
                    if (words)
                    {
                        FMemory::Memcpy(guard.data(),words,sizeof(guard));
                    }
                    const auto& owner=*draw->Owner;
                    const auto selector=(((owner.RecordedSourceSelector>>1)+1)<<1)|((owner.RecordedSourceSelector&1)^1);
                    const auto matches=words && Wire::guardMatches(guard,
                        Wire::DisplayKey{owner.RecordedScope,owner.RecordedNonce,selector,uint32(state->Capacity),owner.RibbonPlanes,owner.RibbonProfile,owner.RibbonTrailPoints});
                    if (words)
                    {
                        draw->Validation->Unlock();
                    }
                    const auto mesh=static_cast<const uint32*>(draw->MeshValidation->Lock(80));
                    const auto actualVertices=mesh?mesh[15]:0u;
                    const auto hasMesh=mesh!=nullptr;
                    if (mesh)
                    {
                        draw->MeshValidation->Unlock();
                    }
                    completed=completed && matches && hasMesh &&
                        ValidateLibraGpuRibbonIndexedDraw(*draw,actualVertices);
                }
                completed=completed && ValidateLibraGpuRibbonDraw(*draws[1],state->Capacity,wave,
                    (wave?.25f:0.f)+(trail?.1f:0.f),emitterOrigin);
                if (completed && trail)
                {
                    for (auto index=2u;index<4u;++index)
                    {
                        const auto& draw=*draws[index];
                        if (!draw.ValidationReady())
                        {
                            completed=false;
                            break;
                        }
                        const auto meta=static_cast<const uint32*>(draw.TrailMetaValidation->Lock((state->Capacity+1)*16));
                        const auto samples=static_cast<const FVector4f*>(draw.TrailSamplesValidation->Lock(8*32));
                        const auto mesh=static_cast<const uint32*>(draw.MeshValidation->Lock(80));
                        const auto args=static_cast<const uint32*>(draw.Validation->Lock(48));
                        completed=completed && meta && samples && mesh && args && mesh[14]==0 && mesh[15]==0 &&
                            args[8]==0 && args[9]==1 && args[10]==0 && args[11]==0;
                        if (meta && samples)
                        {
                            completed=completed && meta[0]==(index==2?0u:2u) && meta[1]==0 &&
                                meta[2]==(index==2?0u:1u) && meta[3]==0;
                            if (index==2)
                            {
                                for (auto sampleIndex=0u;sampleIndex<16u;++sampleIndex)
                                {
                                    completed=completed && samples[sampleIndex].Equals(FVector4f(0,0,0,0),0);
                                }
                            }
                            else
                            {
                                completed=completed && FVector3f(samples[0]).Equals(emitterOrigin+FVector3f(.5f,0,0),1e-6f);
                            }
                        }
                        if (meta)
                        {
                            draw.TrailMetaValidation->Unlock();
                        }
                        if (samples)
                        {
                            draw.TrailSamplesValidation->Unlock();
                        }
                        if (mesh)
                        {
                            draw.MeshValidation->Unlock();
                        }
                        if (args)
                        {
                            draw.Validation->Unlock();
                        }
                    }
                }
            }
            // Return means GPU COMPLETION (+ optional oracle), never CPU Host adoption.
            // Static retained slots release only after their actual final GPU fence.
            for (auto& held : LibraGpuRibbonRetentions())
            {
                if (held && held->Completion && held->Completion->Poll() &&
                    held->ValidationReady())
                {
                    held.Reset();
                }
            }
        });
    FlushRenderingCommands(); // CPU queue drain; completed is set only by GPU fence Poll above.
    LastError=error;
    return completed;
}
#endif
