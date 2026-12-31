#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaQualityContext.h"
#include "Render/LiberaGraphics.h"
#include "LiberaQualityLibrary.h"
#include "LiberaTestRenderer.h"
#include "LiberaTestWorld.h"
#include "Async/Async.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Scalability.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaRendererInUseTest, "Libera.Runtime.RendererInUse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// #391: the renderer it reports to Core, by its id in the engine definition, is the one that run-ue-tests.py started (--renderer);
// the test project uses Deferred. A run whose setting did not arrive is red here, and does not pass in Deferred unseen.
bool FLiberaRendererInUseTest::RunTest(const FString&)
{
    const auto wanted = LiberaTestRenderer::Wanted();
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("A world as every test makes it"), world)) return false;
    TestEqual(TEXT("Renderer of a new world"), FString(UTF8_TO_TCHAR(LiberaRendererId(world).c_str())), wanted);
    if (FParse::Param(FCommandLine::Get(), TEXT("sm5"))) // #543: run-ue-tests.py --sm5
        TestEqual(TEXT("Shader Model of a new world"), int32(world->GetFeatureLevel()), int32(ERHIFeatureLevel::SM5));
    LiberaTestWorld::Destroy(world);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaQualitySnapshotTest, "Libera.Runtime.Quality.GameThreadSnapshot",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #146: the tier comes from the game (ULiberaQualityLibrary / libera.QualityTier); the engine's Effects Quality is not
// read. Not provided = the profile's defaultTier (none in the test project) = Unprovided, which graphs read as High.
bool FLiberaQualitySnapshotTest::RunTest(const FString&)
{
    using liberafx::Result;
    const auto previousTier = ULiberaQualityLibrary::GetLiberaQualityTier();
    const auto previousOverride = GetLiberaQualityOverride();
    const auto previousEffects = Scalability::GetQualityLevels().EffectsQuality;
    SetLiberaQualityOverride(-1);

    ULiberaQualityLibrary::SetLiberaQualityTier(-1);
    auto snapshot = liberafx::HostQualitySnapshot{};
    TestEqual(TEXT("Read without a game tier"), ReadLiberaQualitySnapshot(72, snapshot), Result::Ok);
    TestEqual(TEXT("Not provided"), snapshot.availability, liberafx::HostQualityAvailability::Unprovided);

    // Changing the engine's Effects Quality must not change the LIBERA tier.
    auto levels = Scalability::GetQualityLevels();
    levels.EffectsQuality = 0;
    Scalability::SetQualityLevels(levels, true);
    TestEqual(TEXT("Read after an engine quality change"), ReadLiberaQualitySnapshot(73, snapshot), Result::Ok);
    TestEqual(TEXT("Engine Effects Quality is not read"), snapshot.availability,
        liberafx::HostQualityAvailability::Unprovided);

    ULiberaQualityLibrary::SetLiberaQualityTier(3);
    TestEqual(TEXT("Read the game tier"), ReadLiberaQualitySnapshot(74, snapshot), Result::Ok);
    TestEqual(TEXT("Known"), snapshot.availability, liberafx::HostQualityAvailability::Known);
    TestEqual(TEXT("Game tier"), static_cast<int32>(snapshot.tier), 3);
    TestEqual(TEXT("Game provenance"), snapshot.source, liberafx::HostQualitySource::HostPolicy);
    TestEqual(TEXT("Preserve frame boundary"), snapshot.frameSerial, uint64{74});

    IConsoleManager::Get().FindConsoleVariable(TEXT("libera.QualityTier"))->Set(1, ECVF_SetByCode);
    TestEqual(TEXT("Console variable sets the tier"), ULiberaQualityLibrary::GetLiberaQualityTier(), 1);
    ULiberaQualityLibrary::SetLiberaQualityTier(9);
    TestEqual(TEXT("Out of range = not provided"), ULiberaQualityLibrary::GetLiberaQualityTier(), -1);

    ULiberaQualityLibrary::SetLiberaQualityTier(2);
    SetLiberaQualityOverride(4);
    ReadLiberaQualitySnapshot(75, snapshot);
    TestEqual(TEXT("Editor preview override wins"), static_cast<int32>(snapshot.tier), 4);
    SetLiberaQualityOverride(-1);

    auto workerSnapshot = liberafx::HostQualitySnapshot{};
    auto worker = Async(EAsyncExecution::Thread, [&] { return ReadLiberaQualitySnapshot(76, workerSnapshot); });
    TestEqual(TEXT("Do not read on a worker"), worker.Get(), Result::Busy);
    TestEqual(TEXT("Worker gets no partial data"), workerSnapshot.availability,
        liberafx::HostQualityAvailability::Unprovided);

    levels.EffectsQuality = previousEffects;
    Scalability::SetQualityLevels(levels, true);
    ULiberaQualityLibrary::SetLiberaQualityTier(previousTier);
    SetLiberaQualityOverride(previousOverride);
    return true;
}
#endif
