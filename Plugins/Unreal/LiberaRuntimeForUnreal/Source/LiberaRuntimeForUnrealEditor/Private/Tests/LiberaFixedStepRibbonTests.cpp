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

// #277 GPU ribbons between two fixed steps (docs/design/time-determinism.md, "GPU ribbons between two steps"), the same
// check as Godot's fixed_step_ribbon_smoke and Unity's LiberaFixedStepRibbonVerification. The fixture (`LiberaFx.Tests
// --fixed-step-fixtures <dir>`) runs at 60 Hz: GPU "ribbons" (one particle born in every second step, the last step too) is
// drawn as a Chain, a Trail, a Shortest Path and a Custom Topology; its Chain is also a Point Set that GPU "reader" reads
// every step. Played for 1 s at 144 fps with render interpolation off and on. On: every point of the ribbons is a drawn
// particle (a trail: its newest point), the strips join as many points and segments, and the simulation is the same bit for
// bit: both systems' particles and the published ribbon.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFixedStepRibbonTest, "Libera.Runtime.FixedStepRibbon",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaFixedStepRibbonTestsDetail
{
constexpr auto kLbRibbonCapacity = 64;
constexpr auto kLbReaderCapacity = 16;
constexpr auto kLbLive = 33; // 3 at once and 30 per second for 1 s
constexpr auto kLbTrails = kLbLive - 1; // the one born in the last step has one trail point: no strip yet

struct FDraw
{
    TArray<uint32> Counters;
    TArray<FVector4f> Points;
};

struct FRun
{
    TArray<uint8> Ribbons, Reader, Previous, Drawn;
    TArray<uint32> Region;
    TArray<FDraw> Draws;
    bool bBlended = false;
    float Blend = -1;
};

bool Play(FAutomationTestBase& test, const TArray<uint8>& bytes, int32 drawCount, bool bInterpolate, FRun& out)
{
    auto* package = NewObject<ULiberaSpawnableAsset>();
    auto copy = bytes;
    copy[28] = 0; // root GPU particles need a manually ended root, as in the other package checks
    if (!test.TestEqual(TEXT("Accept package"), package->SetPackageBytes(copy), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).RequiresHitProxies(false)
                    .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->Prewarm();
    const auto played = prepared == ELiberaRuntimeResult::Ok ? effect->Play() : prepared;
    if (played != ELiberaRuntimeResult::Ok)
    {
        test.AddError(FString::Printf(TEXT("prepare=%d play=%d: %s"), int32(prepared), int32(played), *effect->LastError));
        return false;
    }
    if (!test.TestEqual(TEXT("Set render interpolation"), effect->SetRenderInterpolation(bInterpolate), ELiberaRuntimeResult::Ok))
        return false;
    // 1 s of frames, then a quarter step more (as Libera.Runtime.FixedStep): 60 steps.
    for (auto frame = 0; frame <= 144; ++frame)
    {
        const auto delta = frame < 144 ? 1.0f / 144 : 1.0f / 240;
        effect->TickComponent(delta, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
    }
    if (!test.TestEqual(TEXT("Advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok))
    {
        test.AddInfo(effect->LastError);
        return false;
    }
    TArray<UObject*> objects;
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    ULiberaGpuEffectRuntime* ribbons = nullptr;
    ULiberaGpuEffectRuntime* reader = nullptr;
    for (auto* object : objects)
        if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState())
            (runtime->GetTopologyCount() > 0 ? ribbons : reader) = runtime;
    if (!test.TestNotNull(TEXT("The effect runs the ribbons"), ribbons) || !test.TestNotNull(TEXT("The effect runs their reader"), reader))
        return false;
    out.Blend = effect->ReadRenderBlend();
    FString report;
    auto read = test.TestEqual(TEXT("Topology draws"), ribbons->GetTopologyCount(), drawCount) &&
        ribbons->ReadParticlesForTest(kLbRibbonCapacity, out.Ribbons, report) &&
        reader->ReadParticlesForTest(kLbReaderCapacity, out.Reader, report) &&
        (!bInterpolate || ribbons->ReadRenderBlendForTest(kLbRibbonCapacity, out.Previous, out.Drawn, out.bBlended, report));
    for (auto index = 0; read && index < drawCount; ++index)
    {
        auto& draw = out.Draws.AddDefaulted_GetRef();
        read = ribbons->ReadTopologyForTest(index, 256, draw.Counters, draw.Points, report);
        if (read) draw.Points.SetNum(FMath::Min(draw.Points.Num(), int32(draw.Counters[0]) * 3)); // only what was built
    }
    if (read)
    {
        TArray<uint8> particles;
        FDraw published;
        TArray<uint32> segments;
        read = ribbons->ReadPointSetPublishForTest(0, out.Region, particles, published.Points, segments, published.Counters, report);
    }
    if (!read) test.AddError(TEXT("Readback: ") + report);
    return read;
}

TArray<FVector3f> Positions(const TArray<uint8>& particles)
{
    TArray<FVector3f> found;
    for (auto slot = 0; slot < static_cast<int32>(liberafx::gpu::gpuParticleCount(particles.Num())); ++slot)
        if (const auto p = liberafx::gpu::readGpuParticle(particles.GetData(), slot); p.alive)
            found.Emplace(p.position[0], p.position[1], p.position[2]);
    return found;
}

bool Near(const FVector3f& at, const TArray<FVector3f>& list)
{
    return list.ContainsByPredicate([&at](const FVector3f& other) { return FVector3f::Distance(at, other) < 1e-5f; });
}

TArray<FVector3f> Built(const TArray<FVector4f>& points)
{
    TArray<FVector3f> found;
    for (auto index = 0; index + 2 < points.Num(); index += 3) found.Emplace(points[index].X, points[index].Y, points[index].Z);
    return found;
}

// How many of `items` are at one of `places`.
int32 Found(const TArray<FVector3f>& items, const TArray<FVector3f>& places)
{
    auto count = 0;
    for (const auto& item : items) count += Near(item, places);
    return count;
}

template <class T>
bool SameBits(const TArray<T>& a, const TArray<T>& b)
{
    return a.Num() == b.Num() && a.Num() > 0 && FMemory::Memcmp(a.GetData(), b.GetData(), a.Num() * sizeof(T)) == 0;
}
}

bool FLiberaFixedStepRibbonTest::RunTest(const FString&)
{
    using namespace LiberaFixedStepRibbonTestsDetail;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFixedStepFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFixedStepFixtures"));
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required for the GPU ribbons."));
        return false;
    }
    TArray<FString> lines, rules;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read fixed-step-ribbon.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("fixed-step-ribbon.txt")))) ||
        !TestTrue(TEXT("Read fixed-step-ribbon.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("fixed-step-ribbon.lfxp")))))
        return false;
    for (const auto& line : lines)
    {
        FString key, value;
        if (line.Split(TEXT(" "), &key, &value) && key == TEXT("draw")) rules.Add(value.TrimStartAndEnd());
    }
    if (!TestEqual(TEXT("Five topology draws"), rules.Num(), 5)) return false;
    FRun off, on;
    if (!Play(*this, bytes, rules.Num(), false, off) || !Play(*this, bytes, rules.Num(), true, on)) return false;
    TestTrue(TEXT("Interpolating, the alpha lies between 0 and 1"), on.Blend > 0 && on.Blend < 1 && on.bBlended);
    TestTrue(TEXT("The ribbons' particles are the same bit for bit"), SameBits(on.Ribbons, off.Ribbons));
    TestTrue(TEXT("The reader's particles are the same bit for bit"), SameBits(on.Reader, off.Reader));
    TestTrue(TEXT("The published Point Set is the same bit for bit"), SameBits(on.Region, off.Region));
    const auto last = Positions(off.Ribbons), drawn = Positions(on.Drawn);
    TestEqual(TEXT("Live particles"), last.Num(), kLbLive);
    for (auto index = 0; index < rules.Num(); ++index)
    {
        const auto& rule = rules[index];
        const auto& a = off.Draws[index];
        const auto& b = on.Draws[index];
        AddInfo(FString::Printf(TEXT("%s: points %u / %u, segments %u / %u (off / on)"), *rule, a.Counters[0], b.Counters[0], a.Counters[1], b.Counters[1]));
        TestTrue(rule + TEXT(" joins what it joined in the last step"),
                 a.Counters[0] > 10 && a.Counters[0] == b.Counters[0] && a.Counters[1] == b.Counters[1]);
        const auto plain = Built(a.Points), blended = Built(b.Points);
        if (rule == TEXT("published")) TestTrue(TEXT("The published ribbon's points are the last step's bit for bit"), SameBits(a.Points, b.Points));
        else if (rule == TEXT("trail"))
        {
            TestEqual(TEXT("Trail without interpolation: the newest points are the last step's"), Found(last, plain), kLbTrails);
            TestEqual(TEXT("Trail: every newest point is its drawn particle"), Found(drawn, blended), kLbTrails);
        }
        else
        {
            TestEqual(rule + TEXT(" without interpolation: every point is a particle of the last step"), Found(plain, last), plain.Num());
            TestEqual(rule + TEXT(": every point is a drawn particle"), Found(blended, drawn), blended.Num());
        }
    }
    return true;
}
#endif
