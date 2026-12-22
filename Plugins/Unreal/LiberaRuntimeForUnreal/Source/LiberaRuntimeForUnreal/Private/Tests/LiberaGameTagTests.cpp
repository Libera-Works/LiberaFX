#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "LiberaEffectComponent.h"
#include "LiberaGameTagsLibrary.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "LiberaTestSkip.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

// #289 game tags and the time source (docs/design/instance-tags-and-time.md) with -LiberaThreadFixture=<batch dir>:
// CpuFountain-100.lfxp effects tagged "Battle.Enemy", "Field" and none, and CpuPool-gameio.lfxp (an input Signal
// "trigger") tagged "Battle". ULiberaGameTagsLibrary hides the enemy while its time goes on, HideAndFreeze stands its
// time still, Show brings both back, Find returns the matches, and Stop(Battle, "trigger") signals the listener and
// releases the enemy at once. Use Real Time advances by the world's real delta when the game delta is 0 (paused or
// dilated to 0); an owner's Custom Time Dilation scales the game delta.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGameTagTest, "Libera.Runtime.GameTags",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGameTagTest::RunTest(const FString&)
{
    auto folder = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaThreadFixture="), folder))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaThreadFixture"));
    auto load = [&](const TCHAR* name) -> ULiberaSpawnableAsset*
    {
        TArray<uint8> bytes;
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), name), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(folder, name))))
            return nullptr;
        auto* asset = NewObject<ULiberaSpawnableAsset>();
        return TestEqual(TEXT("Accept package"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok) ? asset : nullptr;
    };
    auto* fountain = load(TEXT("CpuFountain-100.lfxp"));
    auto* gameio = load(TEXT("CpuPool-gameio.lfxp"));
    if (!fountain || !gameio) return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    auto spawn = [&](ULiberaSpawnableAsset* asset, TArray<FString> tags) -> ULiberaSpawnableComponent*
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->bUseSharedSimulation = false; // ticked here one by one
        effect->Package = asset;
        effect->GameTags = MoveTemp(tags);
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        return TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok) ? effect : nullptr;
    };
    auto* enemy = spawn(fountain, {TEXT("Battle.Enemy")});
    auto* field = spawn(fountain, {TEXT("Field")});
    auto* plain = spawn(fountain, {});
    auto* listener = spawn(gameio, {TEXT("Battle")});
    if (!enemy || !field || !plain || !listener) return false;
    TArray<ULiberaSpawnableComponent*> all{enemy, field, plain, listener};
    auto frames = [&](int32 count, double realDelta = 1.0 / 60)
    {
        for (auto index = 0; index < count; ++index)
        {
            world->DeltaRealTimeSeconds = realDelta;
            for (auto* effect : all)
                if (effect->GetGameTagHost())
                {
                    const auto dilation = effect->GetOwner()->CustomTimeDilation;
                    effect->TickComponent(dilation / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                }
        }
    };
    auto timeOf = [](ULiberaSpawnableComponent* effect)
    {
        auto* host = effect->GetGameTagHost();
        return host ? host->timeSnapshot().effectTime : -1.0;
    };
    frames(5);
    const TArray<FString> battle{TEXT("Battle")}, none;

    TestEqual(TEXT("An excluded tag never matches"), ULiberaGameTagsLibrary::HideEffectsByGameTags(world, battle, false, battle), 0);
    TestEqual(TEXT("Hide(Battle) matches the two Battle effects"), ULiberaGameTagsLibrary::HideEffectsByGameTags(world, battle, false, none), 2);
    auto mark = timeOf(enemy);
    frames(5);
    TestTrue(TEXT("Hide(Battle) hides the enemy, not the field"),
        enemy->GetGameTagHost()->displayHidden() && !field->GetGameTagHost()->displayHidden());
    TestTrue(TEXT("A hidden effect's time goes on"), timeOf(enemy) > mark);

    TestEqual(TEXT("HideAndFreeze(Battle.Enemy)"),
        ULiberaGameTagsLibrary::HideAndFreezeEffectsByGameTags(world, {TEXT("Battle.Enemy")}, false, none), 1);
    frames(1);
    mark = timeOf(enemy);
    auto fieldMark = timeOf(field);
    frames(5);
    TestEqual(TEXT("A frozen effect's time stands still"), timeOf(enemy), mark);
    TestTrue(TEXT("Freezing Battle.Enemy leaves Field running"), timeOf(field) > fieldMark);

    TestEqual(TEXT("bMatchAll of Battle and Field matches nothing"),
        ULiberaGameTagsLibrary::ShowEffectsByGameTags(world, {TEXT("Battle"), TEXT("Field")}, true, none), 0);
    TestEqual(TEXT("Show(Battle)"), ULiberaGameTagsLibrary::ShowEffectsByGameTags(world, battle, false, none), 2);
    mark = timeOf(enemy);
    frames(5);
    TestTrue(TEXT("Show(Battle) shows and thaws the enemy"), !enemy->GetGameTagHost()->displayHidden() && timeOf(enemy) > mark);

    const auto found = ULiberaGameTagsLibrary::FindEffectsByGameTags(world, battle, false, none);
    TestTrue(TEXT("Find(Battle) returns the two Battle effects"), found.Num() == 2 && found.Contains(enemy) && found.Contains(listener));
    TestEqual(TEXT("A child query tag does not match its parent"),
        ULiberaGameTagsLibrary::FindEffectsByGameTags(world, {TEXT("Field.Boss")}, false, none).Num(), 0);

    auto stopped = ULiberaGameTagsLibrary::StopEffectsByGameTags(world, battle, TEXT("trigger"), false, none);
    TestTrue(*FString::Printf(TEXT("Stop(Battle, trigger): %d matched, %d signalled, %d killed"), stopped.Matched,
                 stopped.Signalled, stopped.Killed),
        stopped.Matched == 2 && stopped.Signalled == 1 && stopped.Killed == 1);
    TestTrue(TEXT("The effect without a trigger Signal is released at once"), !enemy->bIsPlaying && !enemy->GetGameTagHost());
    TestTrue(TEXT("The listening effect is signalled, not killed"), listener->GetGameTagHost() != nullptr);
    stopped = ULiberaGameTagsLibrary::StopEffectsByGameTags(world, battle, TEXT("trigger"), false, none);
    TestTrue(TEXT("A repeated Stop does nothing"), stopped.Signalled == 0 && stopped.Killed == 0);
    ULiberaGameTagsLibrary::StopEffectsByGameTags(world, battle, FString(), false, none);
    TestTrue(TEXT("An empty Signal name stops at once"), listener->GetGameTagHost() == nullptr);

    // Time source: the game delta is 0 (paused or dilated to 0); Use Real Time advances by the real delta.
    field->bUseRealTime = true;
    field->GetOwner()->CustomTimeDilation = 0;
    plain->GetOwner()->CustomTimeDilation = 0;
    frames(1);
    fieldMark = timeOf(field);
    const auto plainMark = timeOf(plain);
    frames(5);
    TestEqual(TEXT("A game delta of 0 stands an ordinary effect still"), timeOf(plain), plainMark);
    TestTrue(TEXT("Use Real Time advances by the real delta"), timeOf(field) > fieldMark);
    plain->GetOwner()->CustomTimeDilation = 0.5f;
    const auto halfMark = timeOf(plain);
    frames(6);
    TestTrue(TEXT("The owner's Custom Time Dilation scales the game delta"), FMath::IsNearlyEqual(timeOf(plain) - halfMark, 0.05, 1e-4));

    // #290: the effect a query finds keeps the time scale the game gives it, also under the placed (outer) component,
    // which has a Play Rate of its own: the latest change of either wins.
    auto* outerActor = world->SpawnActor<AActor>();
    auto* outer = NewObject<ULiberaEffectComponent>(outerActor);
    outer->bAutoPlay = false;
    outer->bUseSharedSimulation = false;
    outer->Package = fountain;
    outerActor->SetRootComponent(outer);
    outer->RegisterComponent();
    TestEqual(TEXT("The outer component plays"), outer->Play(), ELiberaRuntimeResult::Ok);
    ULiberaSpawnableComponent* handle = nullptr;
    for (auto* effect : ULiberaGameTagsLibrary::FindEffectsByGameTags(world, none, false, none))
        if (effect->GetOwner() == outerActor) handle = effect;
    if (!TestNotNull(TEXT("Find returns the outer component's effect"), handle)) return false;
    auto outerFrames = [&](int32 count)
    {
        const auto before = timeOf(handle);
        for (auto index = 0; index < count; ++index) outer->TickComponent(1.0f / 60, LEVELTICK_All, &outer->PrimaryComponentTick);
        return timeOf(handle) - before;
    };
    TestTrue(TEXT("It runs at its Play Rate of 1"), FMath::IsNearlyEqual(outerFrames(6), 0.1, 1e-4));
    TestEqual(TEXT("Set the found effect's time scale"), handle->SetTimeScale(0.5), ELiberaRuntimeResult::Ok);
    const auto half = outerFrames(6);
    TestTrue(*FString::Printf(TEXT("The found effect's time scale lasts (%f)"), half), FMath::IsNearlyEqual(half, 0.05, 1e-4));
    outer->PlayRate = 2;
    const auto twice = outerFrames(6);
    TestTrue(*FString::Printf(TEXT("The outer component's Play Rate still applies (%f)"), twice), FMath::IsNearlyEqual(twice, 0.2, 1e-4));
    outer->Stop();

    // #290: an individually paused effect is a match like any other, and what an operation does to it shows although it
    // does not tick. It stays paused.
    auto* paused = spawn(fountain, {TEXT("Cutscene")});
    if (!paused) return false;
    const TArray<FString> cutscene{TEXT("Cutscene")};
    for (auto index = 0; index < 5; ++index) paused->TickComponent(1.0f / 60, LEVELTICK_All, &paused->PrimaryComponentTick);
    paused->Pause();
    auto draws = [&](bool off)
    {
        auto primitives = TArray<FLiberaNativePrimitiveSortInfo>{};
        paused->GetNativePrimitiveSortInfo(primitives);
        auto count = 0;
        for (const auto& primitive : primitives) count += primitive.Visibility.StartsWith(TEXT("off")) == off ? 1 : 0;
        return count;
    };
    const auto pausedTime = paused->TimeSeconds;
    TestTrue(TEXT("A paused effect is still drawn"), draws(false) > 0 && draws(true) == 0);
    TestEqual(TEXT("Hide matches a paused effect"), ULiberaGameTagsLibrary::HideEffectsByGameTags(world, cutscene, false, none), 1);
    TestTrue(TEXT("Hide hides a paused effect now"), paused->GetNativeHostForFields()->displayHidden() && draws(false) == 0);
    TestEqual(TEXT("Show matches a paused effect"), ULiberaGameTagsLibrary::ShowEffectsByGameTags(world, cutscene, false, none), 1);
    TestTrue(TEXT("Show draws a paused effect now"), !paused->GetNativeHostForFields()->displayHidden() && draws(false) > 0);
    TestTrue(TEXT("Find returns a paused effect"),
        ULiberaGameTagsLibrary::FindEffectsByGameTags(world, cutscene, false, none).Contains(paused));
    TestTrue(TEXT("It stays paused"), !paused->bIsPlaying && paused->TimeSeconds == pausedTime);
    stopped = ULiberaGameTagsLibrary::StopEffectsByGameTags(world, cutscene, FString(), false, none);
    TestTrue(TEXT("Stop stops a paused effect"), stopped.Matched == 1 && stopped.Killed == 1 && !paused->GetNativeHostForFields());
    paused->Stop();
    for (auto* effect : all) effect->Stop();
    return true;
}
// #289 a really paused game world (a pauser set on the World Settings; the world's own Tick runs the tick functions
// and skips the pausable ones): an effect with Use Real Time keeps advancing; an ordinary effect stands still and is
// still drawn (its render objects stay), and advances again once the game resumes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGamePauseTest, "Libera.Runtime.GamePause",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGamePauseTest::RunTest(const FString&)
{
    auto folder = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaThreadFixture="), folder))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaThreadFixture"));
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read CpuFountain-100.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(folder, TEXT("CpuFountain-100.lfxp")))))
        return false;
    auto* asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    // No game mode here: initialize the actors and begin play the way a game world does, so the world's own Tick (and
    // its pause rule) drives the components' tick functions.
    world->InitializeActorsForPlay(FURL());
    world->GetWorldSettings()->NotifyBeginPlay();
    TestTrue(TEXT("The isolated world has begun play"), world->HasBegunPlay());
    auto spawn = [&](bool realTime) -> ULiberaSpawnableComponent*
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->bUseRealTime = realTime;
        effect->Package = asset;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        return TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok) ? effect : nullptr;
    };
    auto* ordinary = spawn(false);
    auto* realTime = spawn(true);
    if (!ordinary || !realTime) return false;
    auto timeOf = [](ULiberaSpawnableComponent* effect)
    {
        auto* host = effect->GetGameTagHost();
        return host ? host->timeSnapshot().effectTime : -1.0;
    };
    auto frames = [&](int32 count)
    {
        for (auto index = 0; index < count; ++index)
        {
            // A tick function runs once per engine frame: step the frame counter the way the engine loop does.
            ++GFrameCounter;
            world->Tick(LEVELTICK_All, 1.0f / 60);
            world->SendAllEndOfFrameUpdates();
        }
    };
    frames(10);
    TestTrue(*FString::Printf(TEXT("Both effects advance before the pause (%f, %f)"), timeOf(ordinary), timeOf(realTime)),
        timeOf(ordinary) > 0.1 && timeOf(realTime) > 0);

    auto* pauser = world->SpawnActor<APlayerState>();
    world->GetWorldSettings()->SetPauserPlayerState(pauser);
    if (!TestTrue(TEXT("The world is paused"), world->IsPaused())) return false;
    frames(2);
    const auto ordinaryMark = timeOf(ordinary);
    const auto realMark = timeOf(realTime);
    frames(10);
    TestEqual(TEXT("Paused: the ordinary effect stands still"), timeOf(ordinary), ordinaryMark);
    TestTrue(TEXT("Paused: it is still drawn"), ordinary->GetRenderObjectCount() > 0 && !ordinary->GetGameTagHost()->displayHidden());
    TestTrue(*FString::Printf(TEXT("Paused: Use Real Time keeps advancing (%f -> %f)"), realMark, timeOf(realTime)), timeOf(realTime) > realMark);

    world->GetWorldSettings()->SetPauserPlayerState(nullptr);
    frames(5);
    TestTrue(*FString::Printf(TEXT("Unpaused: the ordinary effect advances again (%f -> %f)"), ordinaryMark, timeOf(ordinary)),
        timeOf(ordinary) > ordinaryMark);
    ordinary->Stop();
    realTime->Stop();
    return true;
}
#endif
