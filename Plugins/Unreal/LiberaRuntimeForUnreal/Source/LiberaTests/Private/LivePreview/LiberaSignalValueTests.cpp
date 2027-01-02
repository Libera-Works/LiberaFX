#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaEffectComponent.h"
#include "LiberaTestWorld.h"
#include "LiberaEditorConnectionStatistics.h"
#include "LiberaQualityContext.h"
#include "LiberaSpawnableAsset.h"
#include "Engine/World.h"
#include "RenderingThread.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

// #196 (docs/design/signal-values.md): signals that carry a value per firing, through the public Blueprint facade.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSignalValueTest,
    "Libera.Runtime.Spawnable.SignalValues",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSignalValueTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSignalValueFixture="), fixture) || fixture.IsEmpty())
    {
        AddError(TEXT("Supply -LiberaSignalValueFixture=<compiler-produced SignalValueGameIo.lfxp>; its sibling .container identity is required."));
        return false;
    }
    constexpr auto usual = uint64{liberafx::kLbDefaultValuedSignalFiringsPerFrame};
    if (const auto limit = LiberaRuntimeProfileLimit(static_cast<int32>(liberafx::profile::Limit::SignalValuesPerFrame), usual); limit != usual)
    {
        AddError(FString::Printf(TEXT("The profile of this project (Config/LiberaFx.lfxprofile, or one that a game or a test has set) has signalValuesPerFrame = %llu. "
            "This test needs the default, %llu: take the line out of the profile."), limit, usual));
        return false;
    }
    auto packageBytes = TArray<uint8>{};
    auto containerBytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Signal value package and container identity load"),
        FFileHelper::LoadFileToArray(packageBytes, *fixture) &&
        FFileHelper::LoadFileToArray(containerBytes, *FPaths::ChangeExtension(fixture, TEXT("container"))) &&
        containerBytes.Num() == 16))
        return false;
    auto containerId = FGuid{};
    if (!TestTrue(TEXT("Container identity parses"),
        FGuid::ParseExact(BytesToHex(containerBytes.GetData(), 16), EGuidFormats::Digits, containerId)))
        return false;
    auto asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Engine package asset accepts the fixture"), asset->SetPackageBytes(packageBytes),
        ELiberaRuntimeResult::Ok))
        return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaSignalValueWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated signal value world"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto component = actor ? NewObject<ULiberaEffectComponent>(actor) : nullptr;
    if (!TestNotNull(TEXT("Effect component"), component))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }
    component->bAutoPlay = false;
    component->Package = asset;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    const auto finish = [&](bool passed)
    {
        component->Stop();
        LiberaTestWorld::Destroy(world);
        return passed;
    };
    if (!TestEqual(TEXT("The package plays"), component->Play(), ELiberaRuntimeResult::Ok)) return finish(false);

    // Two firings in one frame, each with its own world location in centimetres.
    TestEqual(TEXT("First hit fires at a location"),
        component->SendSignalLocation(TEXT("hit"), FVector(100, 200, 300)), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Second hit fires in the same frame"),
        component->SendSignalLocation(TEXT("hit"), FVector(400, 500, 600)), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("A valued signal needs its value"),
        component->SendSignal(TEXT("hit")), ELiberaRuntimeResult::InvalidValueType);
    TestEqual(TEXT("A value needs the signal's width"),
        component->SendSignalValues(TEXT("hit"), {1.0, 2.0}), ELiberaRuntimeResult::InvalidValueType);
    TestEqual(TEXT("A plain signal takes no value"),
        component->SendSignalFloat(TEXT("plain"), 1.0), ELiberaRuntimeResult::InvalidValueType);
    TestEqual(TEXT("A Float signal fires with a number"),
        component->SendSignalFloat(TEXT("ping"), 1.5), ELiberaRuntimeResult::Ok);

    component->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60.0f);
    FlushRenderingCommands();

    auto targets = TArray<TPair<int64, int64>>{};
    for (auto instanceId = int64{1}; instanceId <= 64; ++instanceId)
    {
        auto generation = int64{0};
        if (component->GetInstanceTarget(containerId, instanceId, generation) == ELiberaRuntimeResult::Ok)
            targets.Emplace(instanceId, generation);
    }
    if (!TestEqual(TEXT("Each firing spawned one instance"), targets.Num(), 2)) return finish(false);
    // Unreal (X forward, Z up, cm) -> effect (X right = Unreal Y, Y up = Unreal Z, Z forward = Unreal X, metres).
    const double expected[2][3]{{2, 3, 1}, {5, 6, 4}};
    for (auto index = 0; index < 2; ++index)
    {
        auto values = TArray<double>{};
        TestEqual(TEXT("Read the spawned instance's value"), component->GetInstanceProperty(targets[index].Value,
            containerId, targets[index].Key, TEXT("at"), values), ELiberaRuntimeResult::Ok);
        if (!TestEqual(TEXT("The value has three lanes"), values.Num(), 3)) return finish(false);
        for (auto lane = 0; lane < 3; ++lane)
            TestEqual(TEXT("Each instance keeps its own firing's value, converted from cm once"),
                values[lane], expected[index][lane], 1e-6);
    }

    // An Instance Input Signal with a value; the plain overload is refused.
    TestEqual(TEXT("Instance signal with a value"), component->FireInstanceSignalWithValues(targets[0].Value,
        containerId, targets[0].Key, TEXT("kick"), {7.0}), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("A valued instance signal needs its value"), component->FireInstanceSignal(targets[0].Value,
        containerId, targets[0].Key, TEXT("kick")), ELiberaRuntimeResult::InvalidValueType);

    // #263: firings past the per-frame limit are dropped and counted; the editor connection's "statistics" message
    // carries the count and the limit (the editor shows them as a warning).
    auto rejected = 0;
    for (auto index = 0; index < 1000; ++index)
        if (component->SendSignalFloat(TEXT("ping"), 1.0) != ELiberaRuntimeResult::Ok) ++rejected;
    TestTrue(TEXT("Some firings past the limit were dropped"), rejected > 0);
    auto statistics = FLiberaPreviewStatistics{};
    statistics.Read({component});
    const auto& view = statistics.View;
    const auto* counter = MakeArrayView(view.counters, static_cast<int32>(view.counterCount))
        .FindByPredicate([](const auto& item) { return FCStringAnsi::Strcmp(item.id, "signalValueRejects") == 0; });
    TestTrue(TEXT("The editor gets the count of the dropped firings"), view.playing == 1 && counter && counter->value == uint64(rejected));
    const auto limit = static_cast<int32>(view.signalValuesPerFrame);
    TestTrue(TEXT("And the per-frame limit, which the accepted firings stay within"),
        limit > 0 && 1000 - rejected <= limit && 1000 - rejected >= limit - 4);
    const auto report = [&view] { return view.reportCount == 1 ? FString(UTF8_TO_TCHAR(view.reports[0])) : FString{}; };
    TestTrue(TEXT("#352: the sent Output Signals are counted: ") + report(), report().StartsWith(TEXT("{\"signals\":[{\"node\":\"")));

    // #581: an effect that divides by 0 after half a second plays on, and the message names the node.
    auto wrongBytes = TArray<uint8>{};
    auto wrong = FString{};
    const auto folder = FPaths::GetPath(fixture);
    if (!TestTrue(TEXT("The package with the wrong value loads"), FFileHelper::LoadFileToArray(wrongBytes, *(folder / TEXT("PreviewWrongValue.lfxp"))) &&
            FFileHelper::LoadFileToString(wrong, *(folder / TEXT("PreviewWrongValue.node")))))
        return finish(false);
    component->Stop();
    auto wrongAsset = NewObject<ULiberaSpawnableAsset>();
    TestEqual(TEXT("The package with the wrong value is taken"), wrongAsset->SetPackageBytes(wrongBytes), ELiberaRuntimeResult::Ok);
    component->Package = wrongAsset;
    component->bKeepsPreviewReport = true; // as the editor connection does
    if (!TestEqual(TEXT("The package with the wrong value starts"), component->Play(), ELiberaRuntimeResult::Ok)) return finish(false);
    for (auto step = 0; step < 64; ++step) // steps that a float adds up without an error, so that the time is 0.5 once
    {
        component->TickComponent(1.0f / 64, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 64);
    }
    statistics.Read({component});
    TestTrue(FString::Printf(TEXT("The message names %s: %s"), *wrong, *report()),
        report().StartsWith(TEXT("{\"values\":[{\"note\":\"Divide\",\"nodes\":[\"") + wrong));
    return finish(true);
}

#endif
