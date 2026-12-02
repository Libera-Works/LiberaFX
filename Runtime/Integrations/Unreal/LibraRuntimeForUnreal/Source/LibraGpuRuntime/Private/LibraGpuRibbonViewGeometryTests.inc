// Included in the runtime TU under WITH_DEV_AUTOMATION_TESTS. Descriptor/GT
// policy only: no shader dispatch, readback, acceptance or pixel evidence.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonPausedPresentationTest,
    "Libra.GPU.Ribbon.PausedPresentationIntent",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonPausedPresentationTest::RunTest(const FString&)
{
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    const auto world = UWorld::CreateWorld(EWorldType::Game, false,
        FName(TEXT("LibraGpuRibbonPresentationIntentWorld")), nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!world)
    {
        AddError(TEXT("Could not create an isolated transient world."));
        return false;
    }
    const auto actor = world->SpawnActor<AActor>();
    if (!actor)
    {
        world->DestroyWorld(false);
        AddError(TEXT("Could not create the isolated owner."));
        return false;
    }
    const auto root = NewObject<USceneComponent>(actor);
    root->SetMobility(EComponentMobility::Movable);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto control = FLibraGpuRibbonPlaybackControl{};
    control.TargetOwner = actor;
    control.Time = 6.5;
    control.Remainder = .75;
    control.Cursor = 7;
    control.Frame = 13;
    control.EmitterPosition = FVector3f(1, 2, 3);
    const auto epoch = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto source = MakeShared<FLibraGpuParticleResources, ESPMode::ThreadSafe>(epoch);
    source->RecordedRibbonTime = 6.5f;
    source->RecordedSourceSelector = 17;
    control.Source = source; // Descriptor only; deliberately no GPU allocation/receipt.
    const auto admission = liberafx::gpu::captureGeneration(control.Admission);
    control.RefreshVisibilityOnGameThread();
    TestTrue(TEXT("A visible owner admits presentation intent"), control.Visible.load());
    actor->SetActorHiddenInGame(true);
    control.RefreshVisibilityOnGameThread();
    TestFalse(TEXT("Actor hide suppresses both consumers' shared presentation intent"), control.Visible.load());
    TestTrue(TEXT("Hide is not material/scope revocation"), admission.isCurrent());
    actor->SetActorHiddenInGame(false);
    root->SetVisibility(false);
    control.RefreshVisibilityOnGameThread();
    TestFalse(TEXT("Root visibility also suppresses presentation"), control.Visible.load());
    root->SetVisibility(true);
    root->SetHiddenInGame(true);
    control.RefreshVisibilityOnGameThread();
    TestFalse(TEXT("Root HiddenInGame also suppresses presentation"), control.Visible.load());
    root->SetHiddenInGame(false);
    actor->SetActorLocation(FVector(100, 200, 300));
    for (auto refresh = 0; refresh < 4; ++refresh)
    {
        control.RefreshVisibilityOnGameThread();
    }
    TestTrue(TEXT("Unhide reuses the same presentation intent"), control.Visible.load());
    TestEqual(TEXT("Refresh never advances recorded time"), control.Time, 6.5);
    TestEqual(TEXT("Refresh never consumes spawn remainder"), control.Remainder, .75);
    TestEqual(TEXT("Refresh never allocates a birth slot"), control.Cursor, uint32{7});
    TestEqual(TEXT("Refresh never records a producer frame"), control.Frame, uint32{13});
    TestTrue(TEXT("Owner movement never rewrites the staged emitter input"),
        control.EmitterPosition == FVector3f(1, 2, 3));
    TestTrue(TEXT("Refresh never replaces the source descriptor"), control.Source.Get() == &source.Get());
    TestEqual(TEXT("Frozen width/wave intent stays at the source time"), source->RecordedRibbonTime, 6.5f);
    TestEqual(TEXT("Refresh never advances the selector descriptor"), source->RecordedSourceSelector, uint32{17});
    control.Admission->close();
    epoch->close();
    const auto sibling = FLibraGpuRibbonPlaybackControl{};
    const auto siblingAdmission = liberafx::gpu::captureGeneration(sibling.Admission);
    control.RefreshVisibilityOnGameThread();
    TestFalse(TEXT("Visibility changes cannot resurrect revoked admission"), admission.isCurrent());
    TestFalse(TEXT("Refresh cannot resurrect a retired source scope"),
        liberafx::gpu::captureGeneration(epoch).isCurrent());
    TestTrue(TEXT("A retired scope does not revoke a sibling admission"), siblingAdmission.isCurrent());
    TestEqual(TEXT("Visibility refresh reports no synthetic GPU success/failure"), control.Failure.load(), uint32{0});
    world->DestroyWorld(false);
    return !HasAnyErrors();
}
