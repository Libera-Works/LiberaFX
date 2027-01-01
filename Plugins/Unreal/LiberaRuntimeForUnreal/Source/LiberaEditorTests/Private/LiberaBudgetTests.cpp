#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Transport/LiberaQualityContext.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

// #233 budget (docs/design/quality-lod.md §8.3) in Unreal's shared effect world: two quality-lod.lfxp effects
// (draw-order fixtures, -LiberaDrawOrderFixtures=<dir>). With the profile "budgetEffects = 1" exactly one is Hidden,
// steadily, and it builds no render data (its cards are "off", their built count stands still, the #236 Off path);
// with an empty profile (the default: no budget) it comes back and builds again, and with "budgetEffects = unlimited"
// none is hidden.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaBudgetTest, "Libera.Runtime.Budget",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaBudgetTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read quality-lod.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("quality-lod.lfxp")))))
        return false;
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    FString error;
    ON_SCOPE_EXIT { FString ignored; SetLiberaRuntimeProfileText(TEXT(""), ignored); };

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).RequiresHitProxies(false)
                    .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); };

    ULiberaEffectComponent *effects[2] = {};
    for (auto i = 0; i < 2; ++i)
    {
        auto *actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(FVector(i * 3000, 0, 0));
        auto *effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->bSkipUnseenDraws = false; // no view renders here: a running effect builds every frame
        effect->Package = package;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto prepared = effect->Prewarm();
        const auto played = prepared == ELiberaRuntimeResult::Ok ? effect->Play() : prepared;
        if (played != ELiberaRuntimeResult::Ok)
        {
            AddError(FString::Printf(TEXT("Effect %d: %s"), i, *effect->LastError));
            return false;
        }
        effects[i] = effect;
    }
    const auto hidden = [&](int32 i) {
        const auto *host = effects[i]->GetNativeHostForFields();
        return host && host->budgetHidden();
    };
    const auto tick = [&](int32 frames) {
        for (auto frame = 0; frame < frames; ++frame)
        {
            world->TimeSeconds += 1.0 / 60;
            for (auto *effect : effects) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            world->SendAllEndOfFrameUpdates();
            LiberaTestFrame::End();
        }
    };
    const auto built = [&](int32 i) {
        int64 value = 0, skipped = 0;
        int32 skipping = 0;
        effects[i]->GetPlay()->GetDrawVisibility(value, skipped, skipping);
        return value;
    };
    const auto off = [&](int32 i) {
        TArray<FLiberaNativePrimitiveSortInfo> primitives;
        effects[i]->GetNativePrimitiveSortInfo(primitives);
        auto any = primitives.Num() > 0;
        for (const auto &primitive : primitives) any = any && primitive.Visibility == TEXT("off (quality/LOD)");
        return any;
    };

    world->SendAllEndOfFrameUpdates(); // both are drawn once before one of them is hidden
    TestTrue(TEXT("Profile with budgetEffects = 1"), SetLiberaRuntimeProfileText(TEXT("[limits]\nbudgetEffects = 1\n"), error));
    tick(10);
    const auto first = hidden(0);
    TestTrue(TEXT("budgetEffects = 1 hides exactly one effect"), first != hidden(1));
    tick(20);
    TestTrue(TEXT("The same effect stays hidden"), hidden(0) == first && hidden(1) != first);
    const auto gone = first ? 0 : 1, kept = 1 - gone;
    const int64 before[2] = {built(0), built(1)};
    tick(10);
    AddInfo(FString::Printf(TEXT("Hidden effect built %lld -> %lld, running effect built %lld -> %lld"), before[gone],
        built(gone), before[kept], built(kept)));
    TestEqual(TEXT("The hidden effect builds no render data"), built(gone), before[gone]);
    TestTrue(TEXT("The hidden effect's cards are off"), off(gone));
    TestTrue(TEXT("The running effect builds render data"), built(kept) > before[kept]);

    TestTrue(TEXT("Empty profile"), SetLiberaRuntimeProfileText(TEXT(""), error));
    const auto hiddenBuilt = built(gone);
    tick(2);
    TestTrue(TEXT("Without a budget none is hidden"), !hidden(0) && !hidden(1));
    TestTrue(TEXT("The effect that comes back builds again"), built(gone) > hiddenBuilt);
    TestTrue(TEXT("Unlimited profile"), SetLiberaRuntimeProfileText(TEXT("[limits]\nbudgetEffects = unlimited\n"), error));
    tick(5);
    TestTrue(TEXT("With budgetEffects = unlimited none is hidden"), !hidden(0) && !hidden(1));
    for (auto *effect : effects) effect->Stop();
    return true;
}
#endif
