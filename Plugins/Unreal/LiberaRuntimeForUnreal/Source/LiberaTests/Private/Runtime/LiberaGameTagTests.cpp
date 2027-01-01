#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaGameTagsLibrary.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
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
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto spawn = [&](ULiberaSpawnableAsset* asset, TArray<FString> tags) -> ULiberaEffectComponent*
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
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
    TArray<ULiberaEffectComponent*> all{enemy, field, plain, listener};
    auto frames = [&](int32 count, double realDelta = 1.0 / 60)
    {
        for (auto index = 0; index < count; ++index)
        {
            world->DeltaRealTimeSeconds = realDelta;
            for (auto* effect : all)
                if (effect->GetPlay()->GetGameTagHost())
                {
                    const auto dilation = effect->GetOwner()->CustomTimeDilation;
                    effect->TickComponent(dilation / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                }
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        }
    };
    auto timeOf = [](ULiberaEffectComponent* effect)
    {
        auto* host = effect->GetPlay()->GetGameTagHost();
        return host ? host->timeSnapshot().effectTime : -1.0;
    };
    frames(5);
    const TArray<FString> battle{TEXT("Battle")}, none;

    TestEqual(TEXT("An excluded tag never matches"), ULiberaGameTagsLibrary::HideEffectsByGameTags(world, battle, false, battle), 0);
    TestEqual(TEXT("Hide(Battle) matches the two Battle effects"), ULiberaGameTagsLibrary::HideEffectsByGameTags(world, battle, false, none), 2);
    auto mark = timeOf(enemy);
    frames(5);
    TestTrue(TEXT("Hide(Battle) hides the enemy, not the field"),
        enemy->GetPlay()->GetGameTagHost()->displayHidden() && !field->GetPlay()->GetGameTagHost()->displayHidden());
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
    TestTrue(TEXT("Show(Battle) shows and thaws the enemy"), !enemy->GetPlay()->GetGameTagHost()->displayHidden() && timeOf(enemy) > mark);

    auto stopped = ULiberaGameTagsLibrary::StopEffectsByGameTags(world, battle, TEXT("trigger"), false, none);
    TestTrue(*FString::Printf(TEXT("Stop(Battle, trigger): %d matched, %d signalled, %d killed"), stopped.Matched,
                 stopped.Signalled, stopped.Killed),
        stopped.Matched == 2 && stopped.Signalled == 1 && stopped.Killed == 1);
    TestTrue(TEXT("The effect without a trigger Signal is released at once"), !enemy->IsPlaying() && !enemy->GetPlay()->GetGameTagHost());
    TestTrue(TEXT("The listening effect is signalled, not killed"), listener->GetPlay()->GetGameTagHost() != nullptr);
    stopped = ULiberaGameTagsLibrary::StopEffectsByGameTags(world, battle, TEXT("trigger"), false, none);
    TestTrue(TEXT("A repeated Stop does nothing"), stopped.Signalled == 0 && stopped.Killed == 0);
    ULiberaGameTagsLibrary::StopEffectsByGameTags(world, battle, FString(), false, none);
    TestTrue(TEXT("An empty Signal name stops at once"), listener->GetPlay()->GetGameTagHost() == nullptr);

    // Time source: the game delta is 0 (paused or dilated to 0); Use Real Time advances by the real delta.
    field->bUseRealTime = true;
    TestEqual(TEXT("Start with Use Real Time"), field->Restart(), ELiberaRuntimeResult::Ok);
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

    // #290: Find gives the game the component it placed, playing or paused, and that one's time scale holds.
    auto* outerActor = world->SpawnActor<AActor>();
    auto* outer = NewObject<ULiberaEffectComponent>(outerActor);
    outer->bAutoPlay = false;
    outer->Package = fountain;
    outer->GameTags = {TEXT("Battle.Boss")};
    outerActor->SetRootComponent(outer);
    outer->RegisterComponent();
    TestEqual(TEXT("The placed component plays"), outer->Play(), ELiberaRuntimeResult::Ok);
    const auto found = ULiberaGameTagsLibrary::FindEffectsByGameTags(world, battle, false, none);
    if (!TestTrue(TEXT("Find(Battle) returns the placed component"), found.Num() == 1 && found[0] == outer)) return false;
    TestEqual(TEXT("A child query tag does not match its parent"),
        ULiberaGameTagsLibrary::FindEffectsByGameTags(world, {TEXT("Battle.Boss.Arm")}, false, none).Num(), 0);
    auto outerFrames = [&](int32 count)
    {
        const auto before = outer->GetEffectTime();
        for (auto index = 0; index < count; ++index)
        {
            outer->TickComponent(1.0f / 60, LEVELTICK_All, &outer->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        }
        return outer->GetEffectTime() - before;
    };
    TestTrue(TEXT("It runs at a time scale of 1"), FMath::IsNearlyEqual(outerFrames(6), 0.1, 1e-4));
    TestEqual(TEXT("Set the found effect's time scale"), found[0]->SetTimeScale(0.5), ELiberaRuntimeResult::Ok);
    const auto half = outerFrames(6);
    TestTrue(*FString::Printf(TEXT("The time scale lasts (%f)"), half), FMath::IsNearlyEqual(half, 0.05, 1e-4));
    outer->SetPaused(true);
    TestTrue(TEXT("Find returns a paused effect"),
        ULiberaGameTagsLibrary::FindEffectsByGameTags(world, battle, false, none).Contains(outer));
    outer->Stop();
    TestEqual(TEXT("Find does not return a stopped effect"),
        ULiberaGameTagsLibrary::FindEffectsByGameTags(world, battle, false, none).Num(), 0);

    // #290: an individually paused effect is a match like any other, and what an operation does to it shows although it
    // does not tick. It stays paused.
    auto* paused = spawn(fountain, {TEXT("Cutscene")});
    if (!paused) return false;
    const TArray<FString> cutscene{TEXT("Cutscene")};
    for (auto index = 0; index < 5; ++index)
    {
        paused->TickComponent(1.0f / 60, LEVELTICK_All, &paused->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    paused->SetPaused(true);
    auto draws = [&](bool off)
    {
        world->SendAllEndOfFrameUpdates(); // a call is drawn with the frame
        auto primitives = TArray<FLiberaNativePrimitiveSortInfo>{};
        paused->GetNativePrimitiveSortInfo(primitives);
        auto count = 0;
        for (const auto& primitive : primitives) count += primitive.Visibility.StartsWith(TEXT("off")) == off ? 1 : 0;
        return count;
    };
    const auto pausedTime = paused->GetEffectTime();
    TestTrue(TEXT("A paused effect is still drawn"), draws(false) > 0 && draws(true) == 0);
    TestEqual(TEXT("Hide matches a paused effect"), ULiberaGameTagsLibrary::HideEffectsByGameTags(world, cutscene, false, none), 1);
    TestTrue(TEXT("Hide hides a paused effect now"), paused->GetNativeHostForFields()->displayHidden() && draws(false) == 0);
    TestEqual(TEXT("Show matches a paused effect"), ULiberaGameTagsLibrary::ShowEffectsByGameTags(world, cutscene, false, none), 1);
    TestTrue(TEXT("Show draws a paused effect now"), !paused->GetNativeHostForFields()->displayHidden() && draws(false) > 0);
    TestTrue(TEXT("It stays paused"), paused->IsPaused() && paused->GetEffectTime() == pausedTime);
    stopped = ULiberaGameTagsLibrary::StopEffectsByGameTags(world, cutscene, FString(), false, none);
    TestTrue(TEXT("Stop stops a paused effect"), stopped.Matched == 1 && stopped.Killed == 1 && !paused->GetNativeHostForFields());
    paused->Stop();
    for (auto* effect : all) effect->Stop();

    // #574: a Stop whose Signal ends a paused effect inside the call. It does not tick while paused, and its next frame tells the end.
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFixedStepFixtures="), folder))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFixedStepFixtures"));
    auto* forced = load(TEXT("playback-forced.lfxp"));
    auto* ending = forced ? spawn(forced, {TEXT("Forced")}) : nullptr;
    if (!ending) return false;
    all = {ending};
    frames(1);
    TestEqual(TEXT("Pause"), ending->SetPaused(true), ELiberaRuntimeResult::Ok);
    TestFalse(TEXT("A paused effect does not tick"), ending->IsComponentTickEnabled());
    stopped = ULiberaGameTagsLibrary::StopEffectsByGameTags(world, {TEXT("Forced")}, TEXT("Go"), false, none);
    TestTrue(TEXT("Stop signals the paused effect"), stopped.Matched == 1 && stopped.Signalled == 1 && stopped.Killed == 0);
    TestTrue(TEXT("The Signal has ended it: it ticks once more"),
        ending->GetState() == ELiberaEffectState::Ending && ending->IsComponentTickEnabled());
    if (ending->IsComponentTickEnabled()) ending->TickComponent(1.0f / 60, LEVELTICK_All, &ending->PrimaryComponentTick);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    TestTrue(TEXT("The next frame tells the end"), ending->GetState() == ELiberaEffectState::Finished && !ending->IsComponentTickEnabled());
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
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    // No game mode here: initialize the actors and begin play the way a game world does, so the world's own Tick (and
    // its pause rule) drives the components' tick functions.
    world->InitializeActorsForPlay(FURL());
    world->GetWorldSettings()->NotifyBeginPlay();
    TestTrue(TEXT("The isolated world has begun play"), world->HasBegunPlay());
    auto spawn = [&](bool realTime) -> ULiberaEffectComponent*
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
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
    auto timeOf = [](ULiberaEffectComponent* effect)
    {
        auto* host = effect->GetPlay()->GetGameTagHost();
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
    TestTrue(TEXT("Paused: it is still drawn"), ordinary->GetRenderObjectCount() > 0 && !ordinary->GetPlay()->GetGameTagHost()->displayHidden());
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
