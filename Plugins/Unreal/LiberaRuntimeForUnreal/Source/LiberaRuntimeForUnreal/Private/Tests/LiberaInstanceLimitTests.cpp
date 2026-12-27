#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaEffectComponent.h"
#include "Components/LiberaEditorConnectionStatistics.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbEffectMemory.h"
#include "LiberaTestSkip.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RHI.h"

// #376: a fast weapon with more instances than its limit (Tests/InstanceLimitFixtures.cs). The effect goes on, says once
// which Spawnable Group is at which limit, and spawns again when there is room.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaInstanceLimitTest,
    "Libera.Runtime.Spawnable.InstanceLimit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaInstanceLimitTest::RunTest(const FString&)
{
    constexpr auto kLimit = 4;
    auto fixture = FString{};
    auto packageBytes = TArray<uint8>{};
    auto containerBytes = TArray<uint8>{};
    auto containerId = FGuid{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaInstanceLimitFixture="), fixture) ||
        !FFileHelper::LoadFileToArray(packageBytes, *fixture) ||
        !FFileHelper::LoadFileToArray(containerBytes, *FPaths::ChangeExtension(fixture, TEXT("container"))) ||
        containerBytes.Num() != 16 ||
        !FGuid::ParseExact(BytesToHex(containerBytes.GetData(), 16), EGuidFormats::Digits, containerId))
    {
        AddError(TEXT("Supply -LiberaInstanceLimitFixture=<compiler-produced InstanceLimit.lfxp> with its sibling .container."));
        return false;
    }
    auto asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("The package is accepted"), asset->SetPackageBytes(packageBytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaInstanceLimitWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("World"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto component = actor ? NewObject<ULiberaEffectComponent>(actor) : nullptr;
    if (!TestNotNull(TEXT("Effect component"), component))
    {
        world->DestroyWorld(false);
        return false;
    }
    component->bAutoPlay = false;
    component->Package = asset;
    component->MaxActivePerTemplate = kLimit;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    // Exactly one warning, with the group, the limit and the setting.
    AddExpectedMessage(TEXT("the Spawnable Group 'Shot' left out [0-9]+ new instance\\(s\\), over its limit of 4 live instances.*")
        TEXT("lowered by Max Active Per Template on the component, or by maxActivePerTemplate"), ELogVerbosity::Warning,
        EAutomationExpectedMessageFlags::Contains, 1);

    const auto frame = [&](int32 shots)
    {
        for (auto shot = 0; shot < shots; ++shot)
            TestEqual(TEXT("A shot over the limit is no error"), component->SendSignal(TEXT("fire")), ELiberaRuntimeResult::Ok);
        component->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60.0f);
    };
    const auto alive = [&]
    {
        auto count = 0;
        for (auto instanceId = int64{1}; instanceId <= 64; ++instanceId)
        {
            auto generation = int64{0};
            if (component->GetInstanceTarget(containerId, instanceId, generation) == ELiberaRuntimeResult::Ok) ++count;
        }
        return count;
    };
    const auto rejected = [&]
    {
        auto groups = TArray<FLiberaGroupLimit>{};
        component->ReadGroupLimits(groups);
        return groups.Num() == 1 && groups[0].Id == containerId && groups[0].Name == TEXT("Shot") && !groups[0].bMemory &&
            groups[0].Limit == kLimit ? int32(groups[0].Rejected) : groups.IsEmpty() ? 0 : -1;
    };

    if (TestEqual(TEXT("The weapon plays"), component->Play(), ELiberaRuntimeResult::Ok))
    {
        frame(kLimit);
        TestEqual(TEXT("As many shots as the limit live"), alive(), kLimit);
        TestEqual(TEXT("Nothing is left out yet"), rejected(), 0);
        for (auto index = 0; index < 4; ++index) frame(2);
        TestEqual(TEXT("The limit holds"), alive(), kLimit);
        TestEqual(TEXT("The shots over it are counted"), rejected(), 8);
        auto statistics = FLiberaPreviewStatistics{};
        statistics.Read({component});
        if (TestEqual(TEXT("The editor gets the group"), int32(statistics.View.groupCount), 1))
        {
            const auto& group = statistics.View.groups[0];
            TestEqual(TEXT("Its id"), FString(UTF8_TO_TCHAR(group.id)), containerId.ToString(EGuidFormats::DigitsWithHyphensLower));
            TestEqual(TEXT("Its name"), FString(UTF8_TO_TCHAR(group.name)), FString(TEXT("Shot")));
            TestTrue(TEXT("Its numbers"), group.rejected == 8 && group.limit == uint64(kLimit) && group.memory == 0);
        }
        for (auto index = 0; index < 30; ++index) frame(0);
        TestEqual(TEXT("Every shot ended after its quarter of a second"), alive(), 0);
        frame(2);
        TestEqual(TEXT("There is room again"), alive(), 2);
        TestEqual(TEXT("Shots with room are not counted"), rejected(), 8);
        frame(5);
        TestEqual(TEXT("The limit holds again"), alive(), kLimit);
        TestEqual(TEXT("The count goes on"), rejected(), 11);
    }
    component->Stop();
    world->DestroyWorld(false);
    return true;
}

// #376: more events wait than the host's queue holds, so the frame's advance is refused until they are read. The frame
// is not lost: every shot spawned, the effect plays on, and its time moved by the whole frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFullEventQueueTest,
    "Libera.Runtime.Spawnable.FullEventQueue",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFullEventQueueTest::RunTest(const FString&)
{
    constexpr auto kShots = 8;
    constexpr auto kDelta = 1.0f / 60.0f;
    auto fixture = FString{};
    auto packageBytes = TArray<uint8>{};
    auto containerBytes = TArray<uint8>{};
    auto containerId = FGuid{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaInstanceLimitFixture="), fixture) ||
        !FFileHelper::LoadFileToArray(packageBytes, *fixture) ||
        !FFileHelper::LoadFileToArray(containerBytes, *FPaths::ChangeExtension(fixture, TEXT("container"))) ||
        containerBytes.Num() != 16 ||
        !FGuid::ParseExact(BytesToHex(containerBytes.GetData(), 16), EGuidFormats::Digits, containerId))
    {
        AddError(TEXT("Supply -LiberaInstanceLimitFixture=<compiler-produced InstanceLimit.lfxp> with its sibling .container."));
        return false;
    }
    auto asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("The package is accepted"), asset->SetPackageBytes(packageBytes), ELiberaRuntimeResult::Ok)) return false;
    for (const auto shared : {false, true})
    {
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
            .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
            .ShouldSimulatePhysics(false).SetTransactional(false);
        auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaFullEventQueueWorld")),
            nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("World"), world)) return false;
        auto actor = world->SpawnActor<AActor>();
        auto component = NewObject<ULiberaSpawnableComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        component->EventCapacity = 2;
        component->bUseSharedSimulation = shared;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        const auto name = FString(shared ? TEXT(" (shared)") : TEXT(" (alone)"));
        const auto frame = [&]
        {
            component->TickComponent(kDelta, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, kDelta);
        };
        // The host's own call: the component's reads the events at once, and nothing would wait.
        const auto fire = [&]
        {
            for (auto shot = 0; shot < kShots; ++shot)
                TestTrue(TEXT("A shot is taken") + name,
                    component->RenderHost()->fireGameSignal("fire") == liberafx::Result::Ok);
        };
        const auto alive = [&]
        {
            auto count = 0;
            for (auto instanceId = int64{1}; instanceId <= 64; ++instanceId)
            {
                auto generation = int64{0};
                if (component->GetInstanceTarget(containerId, instanceId, generation) == ELiberaRuntimeResult::Ok) ++count;
            }
            return count;
        };
        if (TestEqual(TEXT("The weapon plays") + name, component->Play(), ELiberaRuntimeResult::Ok))
        {
            frame();
            // So many shots do make the host refuse. It may refuse only once until events are read, so this is asked
            // apart from the frame below, which must meet a refusal of its own.
            fire();
            TestTrue(TEXT("The host refuses to advance while the events wait") + name,
                component->RenderHost()->advance(component->RealTimeSeconds, 0) == liberafx::Result::QueueRejected);
            frame();
            TestEqual(TEXT("The first shots spawned") + name, alive(), kShots);
            const auto before = component->RealTimeSeconds;
            fire();
            frame();
            TestTrue(TEXT("The effect plays on") + name, component->bIsPlaying && component->LastResult == ELiberaRuntimeResult::Ok);
            TestEqual(TEXT("Every shot spawned") + name, alive(), 2 * kShots);
            TestEqual(TEXT("The time moved by the whole frame") + name, component->RealTimeSeconds, before + double(kDelta), 1e-9);
            TestEqual(TEXT("So did the host's") + name, component->RenderHost()->timeSnapshot().realTime, before + double(kDelta), 1e-9);
            // Parameters set while paused advance by no time at all, and also read the events first.
            component->SetPaused(true);
            fire();
            TestEqual(TEXT("Parameters are taken with a full queue") + name, component->SetNodeParameters(nullptr, 0), ELiberaRuntimeResult::Ok);
            TestEqual(TEXT("Those shots spawned too") + name, alive(), 3 * kShots);
        }
        component->Stop();
        world->DestroyWorld(false);
    }
    return true;
}

// #394: about two hundred shots show one model. It is there once, so it counts once against the 512 MiB of an effect, and not at
// all when the last shot ended; two rounds.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSharedModelMemoryTest,
    "Libera.Runtime.Spawnable.SharedModelMemory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSharedModelMemoryTest::RunTest(const FString&)
{
    constexpr auto kShots = 199;
    constexpr auto kDelta = 1.0f / 60.0f;
    auto fixture = FString{};
    auto packageBytes = TArray<uint8>{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaInstanceLimitFixture="), fixture) ||
        !FFileHelper::LoadFileToArray(packageBytes, *(FPaths::GetPath(fixture) / TEXT("SharedModel.lfxp"))))
    {
        AddError(TEXT("Supply -LiberaInstanceLimitFixture=<compiler-produced InstanceLimit.lfxp> with its sibling SharedModel.lfxp."));
        return false;
    }
    auto asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("The package is accepted"), asset->SetPackageBytes(packageBytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaSharedModelWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("World"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto component = NewObject<ULiberaSpawnableComponent>(actor);
    component->bAutoPlay = false;
    component->Package = asset;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    const auto frame = [&](int32 shots)
    {
        for (auto shot = 0; shot < shots; ++shot)
            TestTrue(TEXT("A shot is taken"), component->RenderHost()->fireGameSignal("fire") == liberafx::Result::Ok);
        component->TickComponent(kDelta, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, kDelta);
    };
    if (TestEqual(TEXT("The weapon plays"), component->Play(), ELiberaRuntimeResult::Ok))
    {
        frame(0);
        const auto before = component->GetRetainedRenderBytes();
        for (auto round = 0; round < 2 && component->bIsPlaying; ++round)
        {
            frame(1);
            const auto one = component->GetRetainedRenderBytes() - before;
            TestTrue(TEXT("The shots would not fit with a model each"), one * kShots > liberafx::kLbEffectMemoryBytes);
            for (auto index = 0; index < 3 && component->bIsPlaying; ++index) frame(66);
            TestTrue(TEXT("The effect plays on"), component->bIsPlaying && component->LastResult == ELiberaRuntimeResult::Ok);
            TestEqual(TEXT("Every shot is drawn"), component->GetRenderObjectCount(), kShots);
            TestEqual(TEXT("The shared model counts once"), component->GetRetainedRenderBytes() - before, one);
            for (auto index = 0; index < 30 && component->bIsPlaying; ++index) frame(0);
            TestEqual(TEXT("Every shot ended"), component->GetRenderObjectCount(), 0);
            TestEqual(TEXT("Nothing is counted any more"), component->GetRetainedRenderBytes(), before);
        }
    }
    component->Stop();
    world->DestroyWorld(false);
    return true;
}

// Fluids are counted by their memory and not by their number: twenty shots with two small ones each play. A shot with a large one
// holds 144 MiB, so the fourth does not fit into the 512 MiB of an effect: the effect stops and says why.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFluidMemoryTest,
    "Libera.Runtime.Spawnable.FluidMemory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFluidMemoryTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaInstanceLimitFixture="), fixture))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaInstanceLimitFixture"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("Fluids need a real RHI."));
    const auto* expected = TEXT("The effect 'Weapon' needs 144 MiB more graphics memory. It holds 432 MiB, and one effect may hold 512 MiB");
    AddExpectedMessagePlain(expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    struct FCase { const TCHAR* File; int32 Shots; bool bFits; };
    for (const auto& item : {FCase{TEXT("ManyFluids"), 20, true}, FCase{TEXT("LargeFluid"), 3, true}, FCase{TEXT("LargeFluid"), 4, false}})
    {
        const auto name = FString::Printf(TEXT("%d shots of %s"), item.Shots, item.File);
        auto packageBytes = TArray<uint8>{};
        if (!TestTrue(name + TEXT(": read"), FFileHelper::LoadFileToArray(packageBytes, *(FPaths::GetPath(fixture) / item.File + TEXT(".lfxp"))))) return false;
        auto asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(name + TEXT(": accepted"), asset->SetPackageBytes(packageBytes), ELiberaRuntimeResult::Ok)) return false;
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
            .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
            .ShouldSimulatePhysics(false).SetTransactional(false);
        auto world = UWorld::CreateWorld(EWorldType::Game, false, MakeUniqueObjectName(nullptr, UWorld::StaticClass(), TEXT("LiberaFluidMemoryWorld")),
            nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("World"), world)) return false;
        auto named = FActorSpawnParameters{};
        named.Name = TEXT("Weapon");
        auto actor = world->SpawnActor<AActor>(named);
#if WITH_EDITOR
        actor->SetActorLabel(TEXT("Weapon")); // a label goes before the name
#endif
        auto component = NewObject<ULiberaSpawnableComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        if (TestEqual(name + TEXT(": plays"), component->Play(), ELiberaRuntimeResult::Ok))
        {
            for (auto shot = 0; shot < item.Shots; ++shot)
                TestTrue(TEXT("A shot is taken"), component->RenderHost()->fireGameSignal("fire") == liberafx::Result::Ok);
            component->TickComponent(1.0f / 60, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            TestEqual(FString::Printf(TEXT("%s: goes on (%s)"), *name, *component->LastError), bool(component->bIsPlaying), item.bFits);
            if (!item.bFits) TestTrue(TEXT("It says why: ") + component->LastError, component->LastError.Contains(expected));
        }
        component->Stop();
        world->DestroyWorld(false);
    }
    return !HasAnyErrors();
}

#endif
