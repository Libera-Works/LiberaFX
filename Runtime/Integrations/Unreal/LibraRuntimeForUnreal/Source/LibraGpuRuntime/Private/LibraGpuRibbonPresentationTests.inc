// Included in the existing WITH_DEV_AUTOMATION_TESTS section after fixture helpers.
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonMaterialCacheRevisionTest,
    "Libra.GPU.Ribbon.MaterialUniformCacheRevision",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonMaterialCacheRevisionTest::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("LibraGpuRibbonMaterialBindingsRHI")))
    {
        AddInfo(TEXT("Opt-in live-cache predicate fixture skipped; no recache/draw acceptance established."));
        return true;
    }
    if (!GDynamicRHI || GDynamicRHI->GetInterfaceType() != ERHIInterfaceType::D3D12)
    {
        AddError(TEXT("Live-cache predicate fixture requires initialized DX12 RHI."));
        return false;
    }
    const auto parent = UMaterial::GetDefaultMaterial(MD_Surface);
    if (!TestNotNull(TEXT("Engine default material supplies a valid parent proxy"), parent) ||
        !TestNotNull(TEXT("Parent proxy exists"), parent->GetRenderProxy()))
    {
        return false;
    }
    const auto parentProxy = parent->GetRenderProxy();
    auto checks = std::array<bool, 10>{};
    ENQUEUE_RENDER_COMMAND(LibraGpuRibbonMaterialCacheRevision)(
        [&checks, parentProxy](FRHICommandListImmediate& commands)
        {
            // Only this local proxy is evaluated/invalidated. No global
            // recache, CVar edits, asset mutation or material draw.
            auto proxy = FColoredMaterialRenderProxy(parentProxy, FLinearColor::White);
            const auto featureLevel = GMaxRHIFeatureLevel;
            const auto resource = proxy.UpdateUniformExpressionCacheIfNeeded(commands, featureLevel);
            const auto map = resource ? resource->GetRenderingThreadShaderMap() : nullptr;
            if (!resource || !map)
            {
                return;
            }
            auto material = FLibraGpuRibbonMaterialScope{};
            material.Proxy = &proxy;
            material.Resource = const_cast<FMaterial*>(resource);
            material.ShaderMap = const_cast<FMaterialShaderMap*>(map);
            const auto& cache = proxy.UniformExpressionCache[featureLevel];
            material.UniformBuffer = cache.UniformBuffer;
            material.UniformBufferVS = cache.UniformBufferVS;
            // Predicate fixture ONLY: this is not a GPU Ribbon shader or a
            // successful actual-material approval/CaptureOnRenderThread.
            material.Approval.Epoch = CreatePrivateRibbonApprovalEpoch(1);
            material.Approval.Revision = 1;
            checks[0] = material.UniformBuffer && material.CanDraw(featureLevel);
            const auto serial = proxy.GetExpressionCacheSerialNumber();
            proxy.InvalidateUniformExpressionCache(false);
            checks[1] = cache.UniformBuffer == material.UniformBuffer &&
                cache.UniformBufferVS == material.UniformBufferVS;
            checks[2] = proxy.GetExpressionCacheSerialNumber() != serial;
            checks[3] = !material.CanDraw(featureLevel); // Pending/uncached map still rejected.
            checks[4] = proxy.UpdateUniformExpressionCacheIfNeeded(commands, featureLevel) == resource &&
                material.CanDraw(featureLevel) && proxy.GetExpressionCacheSerialNumber() != serial;
            proxy.InvalidateUniformExpressionCache(false);
            checks[5] = proxy.UpdateUniformExpressionCacheIfNeeded(commands, featureLevel) == resource &&
                cache.UniformBuffer == material.UniformBuffer &&
                cache.UniformBufferVS == material.UniformBufferVS && material.CanDraw(featureLevel);
            checks[6] = !material.CanDraw(ERHIFeatureLevel::Num); // Rejected before indexing the cache.
            proxy.InvalidateUniformExpressionCache(true);
            checks[7] = !cache.UniformBuffer && !material.CanDraw(featureLevel);
            checks[8] = proxy.UpdateUniformExpressionCacheIfNeeded(commands, featureLevel) == resource &&
                cache.UniformBuffer && cache.UniformBuffer != material.UniformBuffer &&
                !material.CanDraw(featureLevel);
            checks[9] = material.UniformBuffer && material.ShaderMap.GetReference() == map;
            // Test-only CPU RHI command completion while local owners exist.
            // Does not wait for GPU completion or prove old/new sampler pixels.
            commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
        });
    FlushRenderingCommands(); // Test-only CPU RT completion.
    TestTrue(TEXT("Initialized populated live cache passes the draw predicate"), checks[0]);
    TestTrue(TEXT("No-recreate invalidation keeps both uniform buffer identities"), checks[1]);
    TestTrue(TEXT("UE cache serial really changes"), checks[2]);
    TestTrue(TEXT("Unevaluated cache still fails closed"), checks[3]);
    TestTrue(TEXT("Completed same-buffer recache passes despite its changed serial"), checks[4]);
    TestTrue(TEXT("A second completed same-buffer recache does not permanently stop the scope"), checks[5]);
    TestTrue(TEXT("Wrong feature level remains rejected"), checks[6]);
    TestTrue(TEXT("Buffer-recreating invalidation remains rejected"), checks[7]);
    TestTrue(TEXT("A different replacement buffer is not implicitly approved"), checks[8]);
    TestTrue(TEXT("Old captured UB/shader-map refs survive local cache replacement"), checks[9]);
    return !HasAnyErrors(); // No PIE, Ribbon shader/draw, pixels or GPU-retirement proof.
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonDraftImportTest,
    "Libra.GPU.Ribbon.RejectUnsupportedSerializedDraft",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonDraftImportTest::RunTest(const FString&)
{
    auto text=FString{};
    if (!FFileHelper::LoadFileToString(text,*LibraGpuFixturePath(TEXT("white-emitter.lfxgpu"))))
    {
        AddError(TEXT("Missing canonical GPU fixture."));
        return false;
    }
    for (auto location=0;location<5;++location)
    {
        TSharedPtr<FJsonObject> root;
        auto reader=TJsonReaderFactory<>::Create(text);
        if (!FJsonSerializer::Deserialize(reader,root) || !root)
        {
            return false;
        }
        if (location==0)
        {
            root->SetObjectField(TEXT("topology"),MakeShared<FJsonObject>());
        }
        else if (location==1 || location==2)
        {
            root->GetObjectField(TEXT("metadata"))->SetObjectField(
                location==1?TEXT("ribbon"):TEXT("futureUnsupportedField"),MakeShared<FJsonObject>());
        }
        else if (location==3)
        {
            root->GetObjectField(TEXT("metadata"))->GetArrayField(TEXT("flow"))[0]->AsObject()
                ->SetObjectField(TEXT("topology"),MakeShared<FJsonObject>());
        }
        else
        {
            root->GetArrayField(TEXT("rendererBindings"))[0]->AsObject()
                ->SetObjectField(TEXT("ribbon"),MakeShared<FJsonObject>());
        }
        auto modified=FString{};
        auto writer=TJsonWriterFactory<>::Create(&modified);
        FJsonSerializer::Serialize(root.ToSharedRef(),writer);
        const auto asset=NewObject<ULibraGpuEffectAsset>();
        auto error=FString{};
        TestFalse(TEXT("Unsupported external snapshot draft cannot become billboard playback"),
            asset->ImportBundle(modified,error));
        TestTrue(TEXT("Reader diagnoses unsupported draft instead of silently ignoring it"),
            error.Contains(TEXT("Topology/Ribbon")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonBudgetTest,
    "Libra.GPU.Ribbon.PrivatePhysicalAdmission",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonBudgetTest::RunTest(const FString&)
{
    const auto live=std::make_shared<std::atomic<uint32>>(0);
    auto tickets=std::array<std::shared_ptr<FLibraGpuRibbonPhysicalBudget>,
        LibraGpuPrivate::retirementCapacity>{};
    for (auto& ticket : tickets)
    {
        ticket=ReserveLibraGpuRibbonPhysical(live);
        TestTrue(TEXT("Whole physical cohort reserves bounded capacity"),bool(ticket));
    }
    TestFalse(TEXT("Ninth physical owner is rejected BEFORE allocation"),
        bool(ReserveLibraGpuRibbonPhysical(live)));
    TestEqual(TEXT("Rejected reservation changes no capacity"),live->load(),uint32(tickets.size()));
    tickets[0].reset();
    TestEqual(TEXT("Live ticket, not CPU command completion, owns capacity"),
        live->load(),uint32(tickets.size()-1));
    tickets[0]=ReserveLibraGpuRibbonPhysical(live);
    TestTrue(TEXT("Released reservation can be acquired again"),bool(tickets[0]));
    for (auto& ticket : tickets)
    {
        ticket.reset();
    }
    return TestEqual(TEXT("All reservations released"),live->load(),0u);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonPlaybackTest,
    "Libra.GPU.Ribbon.PrivateBoundedKernelPlaybackRasterStop",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonPlaybackTest::RunTest(const FString&)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel<ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required; this is not a synthetic receipt test."));
        return false;
    }
    auto error=FString{};
    const auto asset=LibraGpuReadFixture(TEXT("white-emitter"),error);
    if (!asset)
    {
        AddError(error);
        return false;
    }
    auto init=UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    const auto world=UWorld::CreateWorld(EWorldType::Game,false,FName(TEXT("LibraGpuRibbonPrivateWorld")),
        nullptr,true,ERHIFeatureLevel::Num,&init);
    if (!world)
    {
        return false;
    }
    const auto actor=world->SpawnActor<AActor>();
    if (!actor)
    {
        world->DestroyWorld(false);
        return false;
    }
    // A movable root is needed for the negative live-placement check below.
    const auto sceneRoot=NewObject<USceneComponent>(actor);
    sceneRoot->SetMobility(EComponentMobility::Movable);
    actor->SetRootComponent(sceneRoot);
    sceneRoot->RegisterComponent();
    const auto runtime=NewObject<ULibraGpuEffectRuntime>(actor);
    runtime->Initialize(actor);
    auto ok=runtime->SetEffect(asset) && runtime->Play();
    auto state=runtime->State;
    if (ok && state)
    {
        // TEST WORKLOAD ONLY: capacity-independent validated interpreter kernels
        // are bound to 64 slots BEFORE any GPU initialization. The shipped
        // white-emitter metadata has 4096 slots and is NOT accepted as Ribbon.
        // This is NOT compiler/authoring descriptor or package-reader coverage.
        FlushRenderingCommands();
        state->Capacity=64;
        ok=runtime->BeginGpuRibbonPlaybackVerification();
    }
    if (!ok || !state)
    {
        AddError(runtime->LastError);
        runtime->Stop();
        world->DestroyWorld(false);
        return false;
    }
    const auto root=std::atomic_load(&state->Selected);
    const auto control=state->GpuRibbonPlayback;
    auto held=TSharedPtr<FLibraGpuRibbonDrawWork,ESPMode::ThreadSafe>{};
    for (auto frame=0;frame<12 && ok;++frame)
    {
        runtime->QueueBurst(1);
        // Keep Actor identity. Fixture velocity=(0,3,0) with gravity separates
        // successive births through actual Update, not Actor translation.
        runtime->Tick(.01f,0); // No continuous emission, exactly one queued birth.
        FlushRenderingCommands(); // Test-only CPU recording cadence, never a GPU success proof.
        ok=TestTrue(TEXT("Origin-only public Tick records actual particle movement"),
            control->Failure.load()==0 && control->RecordedFrame==uint32(frame+1)) && ok;
        const auto validation=frame==11;
        auto completed=false;
        ENQUEUE_RENDER_COMMAND(LibraGpuRibbonPlaybackOracle)(
            [state,control,validation,&held,&completed](FRHICommandListImmediate& commands)
            {
                if (!control->Source || control->Failure.load()!=0)
                {
                    return;
                }
                const auto projection=FMatrix44f(FPlane4f(0,0,0,0),FPlane4f(2,0,0,0),
                    FPlane4f(0,4,0,0),FPlane4f(-0.75f,0,0.5f,1));
                held=RecordLibraGpuRibbonDraw(commands,control->Source.ToSharedRef(),
                    state->Capacity,projection,validation);
                if (!held)
                {
                    return;
                }
                // Explicit verification MAY wait. Production Tick/Scene and the
                // asynchronous retirement service do not use this oracle.
                LibraGpuPrivate::pollRetirements();
                commands.SubmitCommandsAndFlushGPU();
                commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
                const auto deadline=FPlatformTime::Seconds()+5.0;
                while (!held->Completion->Poll() && FPlatformTime::Seconds()<deadline)
                {
                    FPlatformProcess::SleepNoStats(0.001f);
                }
                completed=held->Completion->Poll();
                if (completed && validation)
                {
                    completed=ValidateLibraGpuRibbonDraw(*held,state->Capacity,false,0,FVector3f::ZeroVector);
                }
                LibraGpuPrivate::pollRetirements(); // Nonblocking physical-budget collection.
            });
        FlushRenderingCommands();
        ok=TestTrue(TEXT("Actual GPU chain/raster completed; only final frame downloads validation"),completed) && ok;
    }
    TestTrue(TEXT("Twelve recorded generations keep the CPU Host root and accepted clock unadvanced"),
        ok && std::atomic_load(&state->Selected)==root && runtime->GetSimulationTime()==0 &&
        runtime->FrameIndex==0 && runtime->SpawnCursor==0);
    if (ok)
    {
        TestTrue(TEXT("Completed old draw is still admitted BEFORE Stop"),
            held && liberafx::gpu::captureGeneration(held->Owner->ScopeEpoch).isCurrent());
    }
    runtime->Stop();
    TestTrue(TEXT("Retained old draw is physically pinned but has no new scope admission"),
        !held || (held->Owner && !liberafx::gpu::captureGeneration(held->Owner->ScopeEpoch).isCurrent()));
    if (held)
    {
        auto rejected=false;
        ENQUEUE_RENDER_COMMAND(LibraGpuRibbonStoppedAdmission)(
            [held,&rejected](FRHICommandListImmediate& commands)
            {
                rejected=!RecordLibraGpuRibbonDraw(commands,held->Owner.ToSharedRef(),64,
                    FMatrix44f::Identity,false);
            });
        FlushRenderingCommands();
        TestTrue(TEXT("Stopped old owner rejects new draw before target/staging allocation"),rejected);
    }
    if (ok)
    {
        // Separate fresh scope: backlog failure must not make the Stop check
        // above vacuous by revoking it before Stop was exercised.
        ok=runtime->SetEffect(asset) && runtime->Play();
        auto fresh=runtime->State;
        if (ok && fresh)
        {
            FlushRenderingCommands();
            fresh->Capacity=64; // Same explicitly test-only kernel binding.
            ok=runtime->BeginGpuRibbonPlaybackVerification();
            if (ok)
            {
                const auto pending=fresh->GpuRibbonPlayback;
                pending->InFlight.store(2); // CPU admission injection, NOT GPU Ready evidence.
                runtime->Tick(0.01f);
                pending->InFlight.store(0);
                TestTrue(TEXT("Backpressure halts/revokes; no skipped-delta resume"),
                    pending->Failure.load()==3 && pending->Frame==0 &&
                    !liberafx::gpu::captureGeneration(pending->Admission).isCurrent() &&
                    !liberafx::gpu::captureGeneration(fresh->ScopeEpoch).isCurrent());
            }
        }
        runtime->Stop();
    }
    if (ok)
    {
        ok=runtime->SetEffect(asset) && runtime->Play();
        const auto fresh=runtime->State;
        if (ok && fresh)
        {
            FlushRenderingCommands();
            fresh->Capacity=64; // Same test-only workload, no imported approval.
            ok=runtime->BeginGpuRibbonPlaybackVerification();
            if (ok)
            {
                const auto pending=fresh->GpuRibbonPlayback;
                const auto moved=actor->SetActorLocation(FVector(2097152,0,0));
                TestTrue(TEXT("Negative placement fixture really reaches the finite large coordinate"),moved);
                runtime->QueueBurst(1);
                runtime->Tick(0,0);
                TestTrue(TEXT("Finite non-origin placement closes admission before recording any birth/frame"),
                    pending->Failure.load()==21 && pending->Frame==0 &&
                    !liberafx::gpu::captureGeneration(pending->Admission).isCurrent() &&
                    !liberafx::gpu::captureGeneration(fresh->ScopeEpoch).isCurrent() &&
                    runtime->LastError.Contains(TEXT("precision-safe relative storage")));
                actor->SetActorLocation(FVector::ZeroVector);
            }
        }
        runtime->Stop();
    }
    held.Reset(); // Static staging retention still requires its actual final GPU fence.
    state.Reset();
    FlushRenderingCommands();
    world->DestroyWorld(false);
    return ok;
}
