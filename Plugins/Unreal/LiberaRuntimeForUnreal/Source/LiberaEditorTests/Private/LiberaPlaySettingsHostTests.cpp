#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Components/DirectionalLightComponent.h"
#include "Components/LiberaEffectPlayPrivate.h"
#include "Components/SplineComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "LiberaSceneLight.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/PointSets/LbPointSet.h"

// As Libera.Runtime.SettingsWhilePlaying, for what the component gives to the host: the limits and budgets, the topology backend and the
// prepared hosts count from the next Play, the splines of a slot and the light of a fluid in the next frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPlayHostSettingsTest, "Libera.Runtime.HostSettingsWhilePlaying",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPlayHostSettingsTest::RunTest(const FString&)
{
    using namespace LiberaGameApiTest;
    auto weapon = FString{}, points = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaInstanceLimitFixture="), weapon)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaInstanceLimitFixture"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), points)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto scene = FGameScene{*this};
    scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(scene.World);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(scene.World);
        GEngine->DestroyWorldContext(scene.World);
    };
    auto* shots = scene.Read(weapon);
    auto* rail = scene.Read(FPaths::Combine(points, TEXT("engine-spline.lfxp")));
    if (!shots || !rail) return false;

    // ---- Limits and budgets: every shot is an instance of one Spawnable Group ----
    AddExpectedMessage(TEXT("the Spawnable Group 'Shot' left out"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
    constexpr auto kShots = 8;
    const auto leftOut = [&](bool memory)
    {
        for (auto shot = 0; shot < kShots; ++shot) TestEqual(TEXT("Fire"), scene.Effect->SendSignal(TEXT("fire")), kLbOk);
        scene.Step();
        auto groups = TArray<FLiberaGroupLimit>{};
        scene.Effect->ReadGroupLimits(groups);
        return groups.Num() == 1 && groups[0].bMemory == memory ? int32(groups[0].Rejected) : groups.IsEmpty() ? 0 : -1;
    };
    const auto restart = [&] { return TestEqual(*FString::Printf(TEXT("Restart %s"), *scene.Effect->LastError), scene.Effect->Restart(), kLbOk); };

    scene.Place(shots);
    if (!scene.Play()) return false;
    scene.Effect->MaxActivePerTemplate = 3;
    TestEqual(TEXT("Max Active Per Template waits for the next Play"), leftOut(false), 0);
    if (!restart()) return false;
    TestEqual(TEXT("Max Active Per Template counts"), leftOut(false), kShots - 3);

    scene.Place(shots);
    if (!scene.Play()) return false;
    scene.Effect->MemoryBudgetBytesPerTemplate = 1;
    TestEqual(TEXT("Memory Budget Bytes Per Template waits for the next Play"), leftOut(true), 0);
    if (!restart()) return false;
    const auto refused = leftOut(true);
    TestTrue(*FString::Printf(TEXT("Memory Budget Bytes Per Template counts (%d left out)"), refused), refused > 0);

    // The host's own call: the component's reads the events at once, and nothing would wait.
    const auto advances = [&]
    {
        auto& host = *scene.Effect->GetPlay()->RenderHost();
        for (auto shot = 0; shot < kShots; ++shot) TestTrue(TEXT("A shot is taken"), host.fireGameSignal("fire") == liberafx::Result::Ok);
        return host.advance(scene.Effect->GetSteppedSeconds(), 0);
    };
    scene.Place(shots);
    if (!scene.Play()) return false;
    scene.Step();
    scene.Effect->EventCapacity = 2;
    TestTrue(TEXT("Event Capacity waits for the next Play"), advances() == liberafx::Result::Ok);
    if (!restart()) return false;
    scene.Step();
    TestTrue(TEXT("Event Capacity counts"), advances() == liberafx::Result::QueueRejected);

    scene.Place(shots);
    if (!scene.Play()) return false;
    scene.Effect->PackageInstructionBudget = 1;
    TestEqual(TEXT("Package Instruction Budget waits for the next Play"), scene.Effect->SendSignal(TEXT("fire")), kLbOk);
    auto over = scene.Effect->Restart();
    if (over == kLbOk) over = scene.Effect->SendSignal(TEXT("fire"));
    TestEqual(TEXT("Package Instruction Budget counts"), over, ELiberaRuntimeResult::InstructionBudgetExceeded);

    // ---- The topology backend ----
    scene.Place(shots);
    scene.Effect->TopologyBackend = ELiberaTopologyBackendChoice::Parent;
    if (!scene.Play()) return false;
    scene.Effect->TopologyBackend = ELiberaTopologyBackendChoice::ComputeOnly;
    scene.Step();
    TestTrue(TEXT("Topology Backend waits for the next Play"), scene.Effect->GetTopologyBackendInUse() == ELiberaTopologyBackend::Parent);
    if (!restart()) return false;
    TestTrue(TEXT("Topology Backend counts"), scene.Effect->GetTopologyBackendInUse() == ELiberaTopologyBackend::ComputeOnly);

    // ---- Prepared hosts ----
    scene.Place(shots);
    scene.Effect->PreparedHostCapacity = 4;
    if (!scene.Play()) return false;
    TestFalse(TEXT("No host was prepared for these settings"), scene.Effect->UsesPreparedStorage());
    TestEqual(TEXT("Prewarm"), scene.Effect->Prewarm(), kLbOk);
    if (!restart()) return false;
    TestTrue(TEXT("A prepared host plays"), scene.Effect->UsesPreparedStorage());
    scene.Effect->bUsePreparedHosts = false;
    scene.Step();
    TestTrue(TEXT("Use Prepared Hosts waits for the next Play"), scene.Effect->UsesPreparedStorage());
    if (!restart()) return false;
    TestFalse(TEXT("Use Prepared Hosts counts when it is switched off"), scene.Effect->UsesPreparedStorage());
    scene.Effect->bUsePreparedHosts = true;
    scene.Step();
    TestFalse(TEXT("Switched on it waits for the next Play too"), scene.Effect->UsesPreparedStorage());
    if (!restart()) return false;
    TestTrue(TEXT("Use Prepared Hosts counts when it is switched on"), scene.Effect->UsesPreparedStorage());
    // A pool is found by its settings, so a play with another capacity finds none.
    scene.Effect->PreparedHostCapacity = 5;
    scene.Step();
    TestTrue(TEXT("Prepared Host Capacity waits for the next Play"), scene.Effect->UsesPreparedStorage());
    if (!restart()) return false;
    TestFalse(TEXT("Prepared Host Capacity counts"), scene.Effect->UsesPreparedStorage());

    // ---- The splines of a slot, in the next frame: the length in metres of the curve that the effect has ----
    const auto line = [&](AActor& owner, double length)
    {
        auto* spline = NewObject<USplineComponent>(&owner);
        spline->ClearSplinePoints(false);
        for (const auto x : {0.0, length * 100}) spline->AddSplinePoint(FVector(x, 0, 0), ESplineCoordinateSpace::Local, false);
        spline->UpdateSpline();
        return spline;
    };
    const auto length = [&]
    {
        auto set = liberafx::point_set::PointSet{};
        return scene.Effect->GetPlay()->RenderHost()->pointSet({}, 0, set) == liberafx::Result::Ok ? set.curveLength() : -1.0;
    };
    scene.Place(rail);
    line(*scene.Actor, 4);
    if (!scene.Play()) return false;
    scene.Step();
    TestEqual(TEXT("Without a slot: the spline of the actor"), length(), 4.0, 0.01);
    auto slot = FLiberaPointSetSplineSlot{};
    slot.Slot = TEXT("Rail");
    slot.Splines.Add(line(*scene.World->SpawnActor<AActor>(), 2));
    scene.Effect->SplineSlots = {slot};
    scene.Step();
    TestEqual(TEXT("Spline Slots count in the next frame"), length(), 2.0, 0.01);
    scene.Effect->SplineSlots.Reset();
    scene.Step();
    TestEqual(TEXT("Without the slot again"), length(), 4.0, 0.01);

    // ---- The light of a fluid, which the renderer asks for in each frame ----
    const auto shine = [&](float intensity)
    {
        auto* light = scene.World->SpawnActor<ADirectionalLight>();
        light->GetLightComponent()->SetIntensity(intensity);
        return light;
    };
    shine(10);
    auto* dim = shine(1);
    auto settings = liberafx::gpu::Fluid3DSettings{};
    settings.light.source = 1;
    const auto sun = [&]
    {
        const auto found = LiberaFluidSceneLight(*scene.Effect->GetPlay(), settings);
        return found ? found->sun[1] : -1.0f;
    };
    const auto brightest = sun();
    TestTrue(*FString::Printf(TEXT("Without a choice: the brightest light (%f)"), brightest), brightest > 0);
    scene.Effect->FluidLight = dim;
    TestEqual(TEXT("Fluid Light counts at once"), sun(), brightest / 10, brightest / 1000);
    scene.Effect->FluidLight = nullptr;
    TestEqual(TEXT("Without the choice again"), sun(), brightest, brightest / 1000);
    scene.Effect->Stop();
    return true;
}
#endif
