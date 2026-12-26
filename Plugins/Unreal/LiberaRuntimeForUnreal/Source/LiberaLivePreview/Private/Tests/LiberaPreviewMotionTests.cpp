#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEditorConnectionComponent.h"
#include "LiberaTestWorld.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"

// #179 preview motion: the editor sends one owner matrix per instance (row-major, column vectors, effect space,
// metres). Instance 0 moves the previewed effect's owner; every further matrix is a copy of the same package playing
// the same time on its own actor. One matrix removes the copies; preview_reset puts the owner back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewMotionInstancesTest, "Libera.Runtime.EditorConnection.PreviewMotionInstances",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaPreviewMotionTest
{
TArray<uint8> Frame(uint16 kind, uint64 sequence, uint64 baseSequence, double time, uint32 flags, TConstArrayView<uint8> payload)
{
    auto bytes = TArray<uint8>{};
    bytes.SetNumZeroed(48 + payload.Num());
    FMemory::Memcpy(bytes.GetData(), "LFXP", 4);
    const uint16 version = 1;
    const double rate = kind == 4 ? 0.0 : 1.0;
    const uint32 length = static_cast<uint32>(payload.Num());
    FMemory::Memcpy(bytes.GetData() + 4, &version, 2);
    FMemory::Memcpy(bytes.GetData() + 6, &kind, 2);
    FMemory::Memcpy(bytes.GetData() + 8, &sequence, 8);
    FMemory::Memcpy(bytes.GetData() + 16, &baseSequence, 8);
    FMemory::Memcpy(bytes.GetData() + 24, &time, 8);
    FMemory::Memcpy(bytes.GetData() + 32, &rate, 8);
    FMemory::Memcpy(bytes.GetData() + 40, &flags, 4);
    FMemory::Memcpy(bytes.GetData() + 44, &length, 4);
    if (payload.Num() > 0) FMemory::Memcpy(bytes.GetData() + 48, payload.GetData(), payload.Num());
    return bytes;
}

TArray<uint8> Motion(TConstArrayView<double> lanes)
{
    auto text = FString(TEXT("{\"type\":\"preview_motion\",\"matrices\":["));
    for (auto index = 0; index < lanes.Num(); ++index)
    {
        if (index > 0) text += TEXT(",");
        text += FString::Printf(TEXT("%.17g"), lanes[index]);
    }
    text += TEXT("]}");
    const auto utf8 = FTCHARToUTF8(*text);
    return Frame(4, 0, 0, 0, 0, TConstArrayView<uint8>(reinterpret_cast<const uint8*>(utf8.Get()), utf8.Length()));
}
}

bool FLiberaPreviewMotionInstancesTest::RunTest(const FString&)
{
    using namespace LiberaPreviewMotionTest;
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaQualityFixture="), directory))
    {
        AddError(TEXT("Supply -LiberaQualityFixture=<isolated compiler-produced fixture directory>."));
        return false;
    }
    auto package = TArray<uint8>{};
    if (!TestTrue(TEXT("Real authored package"), FFileHelper::LoadFileToArray(package,
            *FPaths::Combine(directory, TEXT("AuthoredQuality.lfxp")))))
        return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor, TEXT("Root"));
    actor->SetRootComponent(root);
    root->RegisterComponent();
    const auto base = FVector(30, -40, 50);
    actor->SetActorLocation(base);
    auto* effect = NewObject<ULiberaEffectComponent>(actor);
    effect->bAutoPlay = false;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    auto* connection = NewObject<ULiberaEditorConnectionComponent>(actor);
    connection->Target = effect;
    actor->AddInstanceComponent(connection);
    connection->RegisterComponent();
    if (!TestTrue(TEXT("Socket-less preview starts"), connection->BeginPreviewForTest())) return false;
    auto evaluate = [&]
    {
        connection->TickComponent(0, LEVELTICK_All, nullptr);
    };

    if (!TestTrue(TEXT("Program plays the package"), connection->ApplyMessageForTest(Frame(1, 1, 0, 0.05, 0, package)))) return false;
    evaluate();
    AddInfo(FString::Printf(TEXT("Preview status after the program: %s (result %d, %s)"), *connection->Status,
        static_cast<int32>(connection->LastResult), *effect->LastError));
    const double moved[16] = { 1, 0, 0, -1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    const double turned[16] = { 0, 0, 1, 2, 0, 1, 0, 0.5, -1, 0, 0, -3, 0, 0, 0, 1 };
    auto lanes = TArray<double>{};
    lanes.Append(moved, 16);
    lanes.Append(turned, 16);
    lanes.Append(moved, 16);
    if (!TestTrue(TEXT("Three preview matrices are accepted"), connection->ApplyMessageForTest(Motion(lanes)))) return false;
    evaluate();
    if (!TestEqual(TEXT("Three matrices give three instances"), connection->PreviewInstanceCountForTest(), 3)) return false;
    const auto unitsPerMetre = effect->HostUnitsPerMetre;
    auto* copy = connection->PreviewInstanceForTest(1);
    if (!TestNotNull(TEXT("First copy"), copy) || !TestNotNull(TEXT("Second copy"), connection->PreviewInstanceForTest(2))) return false;
    TestTrue(TEXT("Instance 0 moves the owner one metre from where it stood"),
        FMath::IsNearlyEqual((actor->GetActorLocation() - base).Size(), unitsPerMetre, 1e-3));
    TestTrue(TEXT("Instance 0 keeps its rotation"), FMath::IsNearlyZero(actor->GetActorQuat().GetAngle(), 1e-4));
    TestTrue(TEXT("The copy stands at its own place around the owner's base"),
        FMath::IsNearlyEqual((copy->GetOwner()->GetActorLocation() - base).Size(), unitsPerMetre * FMath::Sqrt(4.0 + 0.25 + 9.0), 1e-2));
    TestTrue(TEXT("The copy is turned a quarter"), FMath::IsNearlyEqual(copy->GetOwner()->GetActorQuat().GetAngle(), UE_HALF_PI, 1e-4));
    TestTrue(TEXT("The copies play the package at the preview time"),
        copy->Package == effect->Package && FMath::IsNearlyEqual(copy->GetEffectTime(), effect->GetEffectTime(), 1e-5) &&
        FMath::IsNearlyEqual(copy->GetEffectTime(), 0.05, 1e-5));

    TestTrue(TEXT("Playback is accepted"), connection->ApplyMessageForTest(Frame(2, 2, 1, 0.1, 0, {})));
    evaluate();
    TestTrue(TEXT("The copies follow the editor time"),
        FMath::IsNearlyEqual(connection->PreviewInstanceForTest(2)->GetEffectTime(), effect->GetEffectTime(), 1e-5) &&
        FMath::IsNearlyEqual(effect->GetEffectTime(), 0.1, 1e-5));

    auto* removed = copy->GetOwner();
    TestTrue(TEXT("One matrix is accepted"), connection->ApplyMessageForTest(Motion(TConstArrayView<double>(moved, 16))));
    TestEqual(TEXT("One matrix removes the copies"), connection->PreviewInstanceCountForTest(), 1);
    TestTrue(TEXT("The copy's actor is gone"), !IsValid(removed) || removed->IsActorBeingDestroyed());
    const auto reset = FTCHARToUTF8(TEXT("{\"type\":\"preview_reset\"}"));
    TestTrue(TEXT("Reset is accepted"), connection->ApplyMessageForTest(
        Frame(4, 0, 0, 0, 0, TConstArrayView<uint8>(reinterpret_cast<const uint8*>(reset.Get()), reset.Length()))));
    TestTrue(TEXT("Reset puts the owner back"), actor->GetActorLocation().Equals(base, 1e-3));
    const double skewed[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1 };
    TestFalse(TEXT("A last row other than 0 0 0 1 is refused"), connection->ApplyMessageForTest(Motion(TConstArrayView<double>(skewed, 16))));
    TestFalse(TEXT("And it ends the connection"), connection->bIsConnected || connection->IsActive());
    TestTrue(TEXT("The owner stands where it stood"), actor->GetActorLocation().Equals(base, 1e-3));
    TestNull(TEXT("The effect has its own package again"), effect->Package.Get());
    connection->DisconnectFromEditor();
    return true;
}
// #179 the copies are real instances: they write and read World Fields together, like game instances. The editor's
// preview scene is not a game world, so the test plays in an editor preview world as the preview session does.
// preview-wind.lfxp (--world-field-fixtures) publishes an always-on box of wind (+y at 3, half size 10 m) tagged
// Libera.Wind, and its Leaf particles read every Libera.Wind Field, their own effect's included: one instance reads 3,
// two instances 2 m apart read both winds (6) in each instance.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewMotionWorldFieldsTest, "Libera.Runtime.EditorConnection.PreviewMotionWorldFields",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPreviewMotionWorldFieldsTest::RunTest(const FString&)
{
    using namespace LiberaPreviewMotionTest;
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaWorldFieldFixtures="), directory))
    {
        AddError(TEXT("Supply -LiberaWorldFieldFixtures=<isolated compiler-produced fixture directory>."));
        return false;
    }
    auto package = TArray<uint8>{};
    auto leafText = FString{};
    auto leaf = FGuid{};
    if (!TestTrue(TEXT("preview-wind fixture"), FFileHelper::LoadFileToArray(package, *FPaths::Combine(directory, TEXT("preview-wind.lfxp"))) &&
            FFileHelper::LoadFileToString(leafText, *FPaths::Combine(directory, TEXT("preview-wind.txt"))) &&
            FGuid::Parse(leafText.TrimStartAndEnd(), leaf)))
        return false;
    auto* world = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num);
    if (!TestNotNull(TEXT("Isolated preview world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor, TEXT("Root"));
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* effect = NewObject<ULiberaEffectComponent>(actor);
    effect->bAutoPlay = false;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    auto* connection = NewObject<ULiberaEditorConnectionComponent>(actor);
    connection->Target = effect;
    actor->AddInstanceComponent(connection);
    connection->RegisterComponent();
    if (!TestTrue(TEXT("Socket-less preview starts"), connection->BeginPreviewForTest())) return false;
    const auto evaluate = [&]
    {
        for (auto tick = 0; tick < 8; ++tick) connection->TickComponent(0, LEVELTICK_All, nullptr);
    };
    // The wind (force y) the Leaf particle 1 of an instance recorded in its colour (g), and its shared frame size.
    const auto wind = [&](ULiberaEffectComponent* instance, int32& batch) -> double
    {
        auto* playback = instance && instance->GetOwner() ? instance->GetOwner()->FindComponentByClass<ULiberaSpawnableComponent>() : nullptr;
        batch = playback ? playback->LastSimulationBatchSize : -1;
        auto count = uint32{};
        if (!playback || playback->ReadCpuParticleCount(leaf, count) != ELiberaRuntimeResult::Ok) return -1;
        for (auto index = uint32{}; index < count; ++index)
        {
            auto id = uint64{};
            double x, y, z, r, g, b, a, sx, sy;
            if (playback->ReadCpuParticleAt(leaf, index, id, x, y, z, r, g, b, a, sx, sy) == ELiberaRuntimeResult::Ok && id == 1) return g;
        }
        return -1;
    };
    if (!TestTrue(TEXT("Program plays the package"), connection->ApplyMessageForTest(Frame(1, 1, 0, 0.1, 0, package)))) return false;
    evaluate();
    auto batch = 0;
    const auto alone = wind(effect, batch);
    AddInfo(FString::Printf(TEXT("One instance: wind %f, shared frame of %d"), alone, batch));
    TestTrue(TEXT("One instance reads its own wind (3)"), FMath::IsNearlyEqual(alone, 3.0, 1e-5));
    TestTrue(TEXT("The previewed effect plays at the preview time"), FMath::IsNearlyEqual(effect->GetEffectTime(), 0.1, 1e-5));

    const double apart[32] = { 1, 0, 0, -1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
                               1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    if (!TestTrue(TEXT("Two preview matrices are accepted"), connection->ApplyMessageForTest(Motion(TConstArrayView<double>(apart, 32))))) return false;
    evaluate();
    auto* copy = connection->PreviewInstanceForTest(1);
    if (!TestEqual(TEXT("Two matrices give two instances"), connection->PreviewInstanceCountForTest(), 2) || !TestNotNull(TEXT("The copy"), copy))
        return false;
    auto copyBatch = 0;
    const auto first = wind(effect, batch);
    const auto second = wind(copy, copyBatch);
    AddInfo(FString::Printf(TEXT("Two instances: wind %f / %f, shared frames of %d / %d"), first, second, batch, copyBatch));
    TestTrue(TEXT("Both instances play at the preview time"),
        FMath::IsNearlyEqual(effect->GetEffectTime(), 0.1, 1e-5) && FMath::IsNearlyEqual(copy->GetEffectTime(), 0.1, 1e-5));
    TestTrue(TEXT("The instances step in one shared frame"), batch == 2 && copyBatch == 2);
    TestTrue(TEXT("Each instance reads both winds (6)"), FMath::IsNearlyEqual(first, 6.0, 1e-5) && FMath::IsNearlyEqual(second, 6.0, 1e-5));
    connection->DisconnectFromEditor();
    return true;
}

// #419 an Effect Warmup (warmup.lfxp of --effect-node-fixtures: 3.5 s) lies before the editor's time: the preview goes on from
// its first frame, forwards and after going back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewWarmupTest, "Libera.Runtime.EditorConnection.PreviewWarmup",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPreviewWarmupTest::RunTest(const FString&)
{
    using namespace LiberaPreviewMotionTest;
    auto directory = FString{};
    auto package = TArray<uint8>{};
    if (!TestTrue(TEXT("warmup.lfxp in -LiberaEffectNodeFixtures="), FParse::Value(FCommandLine::Get(), TEXT("LiberaEffectNodeFixtures="), directory) &&
            FFileHelper::LoadFileToArray(package, *FPaths::Combine(directory, TEXT("warmup.lfxp")))))
        return false;
    auto* world = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num);
    if (!TestNotNull(TEXT("Isolated preview world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* effect = NewObject<ULiberaEffectComponent>(actor);
    actor->SetRootComponent(effect);
    effect->bAutoPlay = false;
    effect->RegisterComponent();
    auto* connection = NewObject<ULiberaEditorConnectionComponent>(actor);
    connection->Target = effect;
    actor->AddInstanceComponent(connection);
    connection->RegisterComponent();
    if (!TestTrue(TEXT("Socket-less preview starts"), connection->BeginPreviewForTest())) return false;
    auto sequence = uint64{1};
    if (!TestTrue(TEXT("Program plays the package"), connection->ApplyMessageForTest(Frame(1, sequence, 0, 0.0, 0, package)))) return false;
    for (const auto time : { 0.05, 0.1, 0.3, 0.2 })
    {
        const auto before = sequence++;
        // The renderer is late, as on a busy PC: the steps of one frame fill the three buffers of a moving texture.
        ENQUEUE_RENDER_COMMAND(LiberaPreviewLateRenderer)([](FRHICommandListImmediate&) { FPlatformProcess::Sleep(0.05f); });
        TestTrue(TEXT("Playback is accepted"), connection->ApplyMessageForTest(Frame(2, sequence, before, time, 0, {})));
        for (auto tick = 0; tick < 8; ++tick) connection->TickComponent(0, LEVELTICK_All, nullptr);
        TestTrue(FString::Printf(TEXT("At %.2f s the preview shows %.4f s, the Warmup of 3.5 s included (state %d, result %d, %s / %s)"), time,
                effect->GetEffectTime(), static_cast<int32>(effect->GetState()), static_cast<int32>(effect->LastResult), *connection->Status, *effect->LastError),
            FMath::IsNearlyEqual(effect->GetEffectTime(), 3.5 + time, 1e-4));
    }
    connection->DisconnectFromEditor();
    return true;
}

// An effect that fails while it is previewed (PreviewFailure.lfxp, a broken program, stops after half a second): the error is told once, and the
// next program plays without it. The same for an effect that fails in its first step.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewAfterFailureTest, "Libera.Runtime.EditorConnection.PreviewAfterFailure",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPreviewAfterFailureTest::RunTest(const FString&)
{
    using namespace LiberaPreviewMotionTest;
    auto fixture = FString{};
    auto good = TArray<uint8>{}, failing = TArray<uint8>{}, failingStart = TArray<uint8>{};
    if (!TestTrue(TEXT("The packages beside -LiberaSignalValueFixture="), FParse::Value(FCommandLine::Get(), TEXT("LiberaSignalValueFixture="), fixture) &&
            FFileHelper::LoadFileToArray(good, *fixture) &&
            FFileHelper::LoadFileToArray(failing, *FPaths::Combine(FPaths::GetPath(fixture), TEXT("PreviewFailure.lfxp"))) &&
            FFileHelper::LoadFileToArray(failingStart, *FPaths::Combine(FPaths::GetPath(fixture), TEXT("PreviewFailureAtStart.lfxp")))))
        return false;
    auto* world = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num);
    if (!TestNotNull(TEXT("Isolated preview world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* effect = NewObject<ULiberaEffectComponent>(actor);
    actor->SetRootComponent(effect);
    effect->bAutoPlay = false;
    effect->RegisterComponent();
    auto* connection = NewObject<ULiberaEditorConnectionComponent>(actor);
    connection->Target = effect;
    actor->AddInstanceComponent(connection);
    connection->RegisterComponent();
    if (!TestTrue(TEXT("Socket-less preview starts"), connection->BeginPreviewForTest())) return false;
    constexpr uint32 kLbPlaying = 1;
    const auto tick = [&](int32 count) { for (auto index = 0; index < count; ++index) connection->TickComponent(0, LEVELTICK_All, nullptr); };

    TestTrue(TEXT("The failing program is taken"), connection->ApplyMessageForTest(Frame(1, 8, 0, 0.0, kLbPlaying, failing)));
    tick(1);
    TestTrue(TEXT("And its time"), connection->ApplyMessageForTest(Frame(2, 9, 8, 1.0, kLbPlaying, {})));
    for (auto index = 0; index < 60 && connection->LastResult == ELiberaRuntimeResult::Ok; ++index) tick(1);
    TestEqual(TEXT("The preview tells the error"), connection->LastResult, ELiberaRuntimeResult::InvalidArgument);
    TestTrue(TEXT("The connection stays"), connection->IsActive());
    connection->LastResult = ELiberaRuntimeResult::Ok;
    tick(3);
    TestEqual(TEXT("The error is told once"), connection->LastResult, ELiberaRuntimeResult::Ok);

    const auto plays = [&](const TCHAR* what, uint64 sequence)
    {
        TestTrue(what, connection->ApplyMessageForTest(Frame(1, sequence, 0, 0.2, kLbPlaying, good)));
        tick(8);
        TestEqual(what, connection->LastResult, ELiberaRuntimeResult::Ok);
        TestTrue(FString::Printf(TEXT("%s: state %d, %.4f s, %s"), what, static_cast<int32>(effect->GetState()), effect->GetEffectTime(), *effect->LastError),
            effect->IsPlaying() && FMath::IsNearlyEqual(effect->GetEffectTime(), 0.2, 1e-4));
    };
    plays(TEXT("The next program plays"), 10);
    static_cast<void>(connection->ApplyMessageForTest(Frame(1, 11, 0, 0.0, kLbPlaying, failingStart)));
    tick(1);
    TestTrue(TEXT("A program that fails in its first step is refused"), connection->LastResult != ELiberaRuntimeResult::Ok);
    plays(TEXT("The program after it plays"), 12);
    connection->DisconnectFromEditor();
    return true;
}
#endif
