#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHIGlobals.h"
#include "UObject/UObjectHash.h"

// #465 particles that stay until the effect ends in a real Unreal world, same expectations as Godot's particle_stay_smoke and
// Unity's LiberaParticleStayVerification: two CPU and two GPU systems whose particles stay (the Age stops at 0.6 and at 1 of
// the Lifetime) play beside a CPU and a GPU system whose particles disappear. Finish plays the rest of the life.
// Particle n lives 0.05 + 0.05 n s; its Color is (Age, Age / Lifetime, Lifetime). GPU slot n - 1 is CPU particle n.
// Fixtures: `LiberaFx.Tests --particle-stay-fixtures <dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaParticleStayTest, "Libera.Runtime.ParticleStay",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaParticleStayTest
{
constexpr auto kLbCount = 8;
constexpr auto kLbNear = 1e-4;

double Life(int32 id) { return 0.05 + 0.05 * id; }

// Id -> Age of the living particles of a CPU system, when its GPU twin has the same ones with the same values.
bool Compare(FAutomationTestBase &test, AActor *actor, ULiberaSpawnableComponent *effect, const TCHAR *role, const FGuid &system,
             int32 capacity, TMap<int32, double> &ages)
{
    ages.Reset();
    uint32 count = 0;
    if (!test.TestEqual(TEXT("Count the CPU particles"), effect->ReadCpuParticleCount(system, count), ELiberaRuntimeResult::Ok)) return false;
    for (uint32 index = 0; index < count; ++index)
    {
        uint64 id = 0;
        double x, y, z, r, g, b, a, sx, sy;
        if (!test.TestEqual(TEXT("Read a CPU particle"), effect->ReadCpuParticleAt(system, index, id, x, y, z, r, g, b, a, sx, sy), ELiberaRuntimeResult::Ok))
            return false;
        ages.Add(static_cast<int32>(id), r);
    }
    TArray<UObject *> objects;
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    for (auto *object : objects)
    {
        auto *runtime = Cast<ULiberaGpuEffectRuntime>(object);
        if (!runtime || !runtime->HasRuntimeState()) continue;
        TArray<uint8> state;
        FString report;
        if (!runtime->ReadParticlesForTest(1024, state, report))
        {
            test.AddError(report);
            return false;
        }
        if (state.Num() != capacity * static_cast<int32>(liberafx::gpu::kLbGpuFullParticleBytes)) continue; // another system
        auto same = true;
        for (auto slot = 0; slot < capacity; ++slot)
        {
            const auto particle = liberafx::gpu::readGpuParticle(state.GetData(), slot);
            const auto *age = ages.Find(slot + 1);
            same = same && particle.alive == (age != nullptr) &&
                   (!age || (FMath::Abs(particle.color[0] - *age) < kLbNear && particle.color[1] < 1));
        }
        return test.TestTrue(*FString::Printf(TEXT("%s: the GPU has the particles of the CPU, %u, with their Age"), role, count), same);
    }
    test.AddError(FString::Printf(TEXT("%s: no GPU system of %d particles"), role, capacity));
    return false;
}
} // namespace LiberaParticleStayTest

bool FLiberaParticleStayTest::RunTest(const FString &)
{
    using namespace LiberaParticleStayTest;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaParticleStayFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaParticleStayFixtures"));
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required for the check of particles that stay."));
        return false;
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read particle-stay.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("particle-stay.txt")))) ||
        !TestTrue(TEXT("Read particle-stay.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("particle-stay.lfxp")))))
    {
        return false;
    }
    TMap<FString, FGuid> ids;
    for (const auto &line : lines)
    {
        FString role, text;
        FGuid id;
        if (line.TrimStartAndEnd().Split(TEXT(" "), &role, &text) && FGuid::Parse(text, id)) ids.Add(role, id);
    }
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Six systems"), ids.Num(), 6) ||
        !TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->Prewarm();
    if (prepared != ELiberaRuntimeResult::Ok || effect->Play() != ELiberaRuntimeResult::Ok)
    {
        AddError(TEXT("Play: ") + effect->LastError);
        return false;
    }
    const auto step = [&](int32 count) {
        for (auto index = 0; index < count; ++index)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        }
    };
    const auto compare = [&](const TCHAR *role, int32 capacity, TMap<int32, double> &ages) {
        return Compare(*this, actor, effect, role, ids[FString(TEXT("cpu-")) + role], capacity, ages);
    };
    TMap<int32, double> ages;
    step(40);
    for (const auto part : {true, false})
    {
        const auto *role = part ? TEXT("part") : TEXT("full");
        if (!compare(role, part ? 8 : 16, ages)) return false;
        TestEqual(*FString::Printf(TEXT("%s: all stay"), role), ages.Num(), kLbCount);
        for (const auto &[id, age] : ages)
            TestTrue(*FString::Printf(TEXT("%s: the Age of particle %d stops at %f"), role, id, age), FMath::Abs(age - (part ? 0.6 : 1.0) * Life(id)) < kLbNear);
    }
    if (!compare(TEXT("short"), 32, ages)) return false;
    TestEqual(TEXT("Without the setting they disappear in the same effect"), ages.Num(), 0);

    TestEqual(TEXT("Finish"), effect->Finish(), ELiberaRuntimeResult::Ok);
    step(5);
    if (!compare(TEXT("part"), 8, ages)) return false;
    TestTrue(*FString::Printf(TEXT("After Finish the rest of the life plays: %d live"), ages.Num()),
             ages.Num() == 5 && effect->GetState() != ELiberaEffectState::Finished);
    for (const auto &[id, age] : ages)
        TestTrue(*FString::Printf(TEXT("The Age of particle %d goes on to %f"), id, age), FMath::Abs(age - 0.6 * Life(id) - 5.0 / 60) < kLbNear);
    if (!compare(TEXT("full"), 16, ages)) return false;
    TestEqual(TEXT("With the stop at 1 nothing is left to play"), ages.Num(), 0);
    auto frames = 5;
    for (; effect->GetState() != ELiberaEffectState::Finished && frames < 60; ++frames) step(1);
    TestTrue(*FString::Printf(TEXT("Finish waits for the longest life a GPU particle can have, 0.45 s: %d frames"), frames),
             frames >= 26 && frames <= 32);
    return true;
}
#endif
