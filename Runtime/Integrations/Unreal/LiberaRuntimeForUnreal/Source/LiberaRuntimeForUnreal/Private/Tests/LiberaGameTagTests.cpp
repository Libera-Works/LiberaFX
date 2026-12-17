#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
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
#include "liberafx/LbSpawnableHost.h"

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
    for (auto* effect : all) effect->Stop();
    return true;
}
#endif
