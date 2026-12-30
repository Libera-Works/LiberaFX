#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHIGlobals.h"

// #283 (docs/design/time-determinism.md, "Attached effects") in a real Unreal world, the same check as Godot's
// owner_follow_smoke and Unity's LiberaOwnerFollowVerification. Fixture owner-follow.lfxp (written with the fixed-step
// fixtures): a 30 Hz effect whose "cpu" sprites draw at Owner Matrix x Translate(0, 2, 0) and whose "gpu" sprites draw at
// Owner Matrix. The actor moves 20 m/s and turns 90 deg/s at 144 fps, so most frames run no step. With render
// interpolation on, the Draw Matrices the renderers read are the actor's present pose (times the offset) every frame;
// with it off they lag behind on the frames without a step. "world" (emitted at the owner, drawn in the world) is the
// control: its particles are the same either way.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaOwnerFollowTest, "Libera.Runtime.OwnerFollow",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FOwnerFollowRun
{
    double Worst = 0;   // largest distance between a drawn Draw Matrix and the actor's present pose (offset point, axes)
    int32 Lagging = 0;  // frames where it is more than 5 cm away
    TMap<uint64, FVector> World; // the world system's particles at the end
};

FTransform OwnerAt(double t)
{
    return FTransform(FRotator(0, 90 * t, 0), FVector(100 + 20 * t, 50, 3));
}

bool PlayOwnerFollow(FAutomationTestBase &test, const TArray<uint8> &bytes, const TArray<TArray<FGuid>> &groups,
    const FGuid &worldSystem, bool bInterpolate, FOwnerFollowRun &out)
{
    auto *package = NewObject<ULiberaSpawnableAsset>();
    auto copy = bytes;
    copy[28] = 0; // root GPU particles need a manually ended root, as in the other package checks
    if (!test.TestEqual(TEXT("Accept package"), package->SetPackageBytes(copy), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    root->SetMobility(EComponentMobility::Movable);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorTransform(OwnerAt(0));
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    auto *camera = NewObject<UCameraComponent>(actor);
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
    auto tick = [&](float delta)
    {
        effect->TickComponent(delta, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
    };
    constexpr auto kLbFps = 144;
    const FVector local[2] = {FVector(0, 2, 0), FVector::ZeroVector};
    auto elapsed = 0.0;
    for (auto frame = 1; frame <= kLbFps / 2; ++frame)
    {
        elapsed += double(1.0f / kLbFps);
        actor->SetActorTransform(OwnerAt(elapsed));
        tick(1.0f / kLbFps);
        if (!test.TestEqual(TEXT("Advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok))
        {
            test.AddInfo(effect->LastError);
            return false;
        }
        const auto origin = effect->EffectOriginHost();
        const auto owner = actor->GetActorTransform();
        auto farthest = 0.0;
        for (auto group = 0; group < groups.Num(); ++group)
        {
            double m[16];
            for (auto row = 0; row < 4; ++row)
            {
                FVector4 value;
                int32 width = 0;
                if (!test.TestEqual(TEXT("Read a Draw Matrix row"), effect->ReadRootValue(groups[group][row], value, width),
                        ELiberaRuntimeResult::Ok) || !test.TestEqual(TEXT("Rows have four values"), width, 4))
                    return false;
                m[row * 4 + 0] = value.X;
                m[row * 4 + 1] = value.Y;
                m[row * 4 + 2] = value.Z;
                m[row * 4 + 3] = value.W;
            }
            // Effect space is host space here (axes 1 2 3, one unit a metre), relative to the origin O.
            const auto drawnPoint = FVector(m[3], m[7], m[11]) + origin;
            const auto drawnX = FVector(m[0], m[4], m[8]), drawnY = FVector(m[1], m[5], m[9]);
            farthest = FMath::Max(farthest, FVector::Distance(drawnPoint, owner.TransformPosition(local[group])));
            farthest = FMath::Max(farthest, FVector::Distance(drawnX, owner.TransformVector(FVector::XAxisVector)));
            farthest = FMath::Max(farthest, FVector::Distance(drawnY, owner.TransformVector(FVector::YAxisVector)));
        }
        out.Worst = FMath::Max(out.Worst, farthest);
        out.Lagging += farthest > 0.05;
    }
    // The world system's particles as simulated (interpolation off: the reads give the last step).
    if (!test.TestEqual(TEXT("Turn interpolation off"), effect->SetRenderInterpolation(false), ELiberaRuntimeResult::Ok)) return false;
    uint32 total = 0;
    if (effect->ReadCpuParticleCount(worldSystem, total) != ELiberaRuntimeResult::Ok) return false;
    for (auto index = 0u; index < total; ++index)
    {
        uint64 particle = 0;
        double x, y, z, r, g, b, a, sx, sy;
        if (effect->ReadCpuParticleAt(worldSystem, index, particle, x, y, z, r, g, b, a, sx, sy) != ELiberaRuntimeResult::Ok) return false;
        out.World.Add(particle, FVector(x, y, z));
    }
    return true;
}
} // namespace

bool FLiberaOwnerFollowTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFixedStepFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFixedStepFixtures"));
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required for the GPU sprites of the owner-follow fixture."));
        return false;
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read owner-follow.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("owner-follow.txt")))) ||
        !TestTrue(TEXT("Read owner-follow.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("owner-follow.lfxp")))))
        return false;
    TArray<TArray<FGuid>> groups;
    FGuid worldSystem;
    for (const auto &line : lines)
    {
        TArray<FString> words;
        line.ParseIntoArrayWS(words);
        if (words.Num() == 5 && words[0] == TEXT("draw"))
        {
            auto &group = groups.AddDefaulted_GetRef();
            for (auto row = 1; row <= 4; ++row) FGuid::Parse(words[row], group.AddDefaulted_GetRef());
        }
        else if (words.Num() == 2 && words[0] == TEXT("world"))
            FGuid::Parse(words[1], worldSystem);
    }
    if (!TestEqual(TEXT("owner-follow.txt names the cpu and gpu Draw Matrices"), groups.Num(), 2) ||
        !TestTrue(TEXT("owner-follow.txt names the world system"), worldSystem.IsValid()))
        return false;
    FOwnerFollowRun following, lagging;
    if (!PlayOwnerFollow(*this, bytes, groups, worldSystem, true, following) ||
        !PlayOwnerFollow(*this, bytes, groups, worldSystem, false, lagging))
        return false;
    AddInfo(FString::Printf(TEXT("Interpolating: farthest %.6f m; not interpolating: farthest %.4f m, %d of 72 frames over 5 cm"),
        following.Worst, lagging.Worst, lagging.Lagging));
    TestTrue(TEXT("Interpolating, the attached Draw Matrices are the actor's present pose every frame (1 mm)"), following.Worst < 1e-3);
    TestTrue(TEXT("Not interpolating, they lag the actor on the frames without a step"), lagging.Lagging > 0);
    auto sameWorld = following.World.Num() > 0 && following.World.Num() == lagging.World.Num();
    for (const auto &particle : following.World)
    {
        const auto *other = lagging.World.Find(particle.Key);
        sameWorld = sameWorld && other && *other == particle.Value;
    }
    TestTrue(TEXT("The simulation is the same either way (the world system's particles, bit for bit)"), sameWorld);
    return true;
}
#endif
