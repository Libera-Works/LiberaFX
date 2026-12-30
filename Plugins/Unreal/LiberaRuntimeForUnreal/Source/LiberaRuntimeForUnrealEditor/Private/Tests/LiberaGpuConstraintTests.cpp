#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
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
#include "UObject/UObjectHash.h"

// Constraint System on GPU particles (#108, #193, docs/design/constraints.md) on a real RHI. The fixtures
// (`CommentImageSmokeTests --gpu-constraint-fixtures <new dir>`, GpuConstraintSamples in LiberaFx.Converter.Gpu) spawn
// every particle in one burst (slot = spawn id) and step at 1/60 s through LiberaGpuConstraint.usf, their links from
// the particle's Topology Graph (link topology draws, built in the step they link):
//   gpu-constraint-rope:  4 strands of 8 along +X (0.1 apart, strands 0.5 apart in Z), the first of each pinned,
//                         gravity, a Chain broken past 0.2; after 120 steps the pins are where they spawned, every
//                         link is within 8% of 0.1 and the free ends hang below -0.3.
//   gpu-constraint-cloth: 8 x 8 Custom Topology grid with bend in the XY plane, top row pinned; links within 12%
//                         after 120 steps.
//   gpu-constraint-break: 4 pairs, linked from their birth, the second of each pushed +X at 6 m/s from step 3; the link
//                         breaks in step 3 and after 11 steps the pushed particle is at x = 1.0.
//   gpu-constraint-ball:  a rope of 8 pinned at particle 0 falls over a Sphere shape at (0.2, -0.3, 0), radius 0.15, with
//                         Collide radius 0.02; after 120 steps it lies on it and its links are within 8%.
//   gpu-constraint-two:   the rope of -ball with a second Topology and Constraint below the first, whose Plane shape is a floor at
//                         y = -0.4; after 120 steps the end lies on it and the links are within 10%.
// The managed twin in Converter/Gpu.Tests/ConstraintTests.cs computes the same numbers.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuConstraintTest, "Libera.Runtime.GpuConstraints",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuConstraintTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaGpuConstraintFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaGpuConstraintFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU particles need a real RHI."));
    }
    // Plays a fixture for `steps` frames and reads back the first `count` particles.
    auto play = [&](const TCHAR *file, int32 steps, int32 count, TArray<uint8> &particles) -> bool
    {
        TArray<uint8> bytes;
        if (!TestTrue(FString::Printf(TEXT("Read %s"), file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))))
        {
            return false;
        }
        // Root GPU particles need a manually ended root, as in the GPU fixture test.
        bytes[28] = 0;
        auto *package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        auto init = UWorld::InitializationValues()
                        .AllowAudioPlayback(false)
                        .CreatePhysicsScene(false)
                        .RequiresHitProxies(false)
                        .CreateNavigation(false)
                        .CreateAISystem(false)
                        .ShouldSimulatePhysics(false);
        auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated game world"), world))
        {
            return false;
        }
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
        // Effect axes = host axes, 1 host unit per metre: effect space is world space.
        effect->EffectAxes = FIntVector(1, 2, 3);
        effect->HostUnitsPerMetre = 1;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto prepared = effect->Prewarm();
        const auto played = effect->Play();
        if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        {
            AddInfo(effect->LastError);
            return false;
        }
        for (auto step = 0; step < steps; ++step)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        }
        LiberaTestFrame::End();
        TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());
        ULiberaGpuEffectRuntime *gpu = nullptr;
        TArray<UObject *> objects;
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto *object : objects)
        {
            if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState())
            {
                gpu = runtime;
            }
        }
        FString report;
        if (!TestNotNull(TEXT("GPU runtime"), gpu) || !TestTrue(TEXT("GPU particle readback"), gpu->ReadParticlesForTest(count, particles, report)))
        {
            AddInfo(report);
            return false;
        }
        return true;
    };
    auto position = [](const TArray<uint8> &particles, int32 index)
    {
        const auto particle = liberafx::gpu::readGpuParticle(particles.GetData(), index);
        return FVector3f(particle.position[0], particle.position[1], particle.position[2]);
    };
    auto alive = [](const TArray<uint8> &particles, int32 index)
    {
        return liberafx::gpu::readGpuParticle(particles.GetData(), index).alive;
    };
    auto success = true;
    TArray<uint8> particles;
    if (play(TEXT("gpu-constraint-rope.lfxp"), 120, 32, particles))
    {
        auto worst = 0.0f;
        for (auto strand = 0; strand < 4; ++strand)
        {
            TestTrue(FString::Printf(TEXT("Rope strand %d alive"), strand), alive(particles, strand * 8) && alive(particles, strand * 8 + 7));
            TestTrue(FString::Printf(TEXT("Rope pin %d stays at its spawn position"), strand),
                     FVector3f::Distance(position(particles, strand * 8), FVector3f(0, 0, strand * 0.5f)) < 1e-4f);
            TestTrue(FString::Printf(TEXT("Rope end %d hangs (y %f)"), strand, position(particles, strand * 8 + 7).Y),
                     position(particles, strand * 8 + 7).Y < -0.3f);
            for (auto link = 0; link < 7; ++link)
            {
                const auto length = FVector3f::Distance(position(particles, strand * 8 + link), position(particles, strand * 8 + link + 1));
                worst = FMath::Max(worst, FMath::Abs(length - 0.1f) / 0.1f);
            }
        }
        AddInfo(FString::Printf(TEXT("rope: worst link %.3f%%"), worst * 100));
        TestTrue(FString::Printf(TEXT("Rope links stay within 8%% of rest (worst %.2f%%)"), worst * 100), worst < 0.08f);
        TestTrue(TEXT("Strands do not join"), FMath::Abs(position(particles, 7).Z - position(particles, 8).Z) > 0.4f);
    }
    else
    {
        success = false;
    }
    if (play(TEXT("gpu-constraint-cloth.lfxp"), 120, 64, particles))
    {
        auto worst = 0.0f;
        for (auto index = 0; index < 64; ++index)
        {
            const auto column = index % 8;
            if (index < 8)
            {
                TestTrue(FString::Printf(TEXT("Cloth top row %d stays pinned"), index),
                         FVector3f::Distance(position(particles, index), FVector3f(column * 0.1f, 0, 0)) < 1e-4f);
            }
            if (column < 7)
                worst = FMath::Max(worst, FMath::Abs(FVector3f::Distance(position(particles, index), position(particles, index + 1)) - 0.1f) / 0.1f);
            // The pinned row's vertical links count too: every engine spawns the burst on Play (#224).
            if (index + 8 < 64)
                worst = FMath::Max(worst, FMath::Abs(FVector3f::Distance(position(particles, index), position(particles, index + 8)) - 0.1f) / 0.1f);
        }
        AddInfo(FString::Printf(TEXT("cloth: worst link %.3f%%"), worst * 100));
        TestTrue(FString::Printf(TEXT("Cloth links stay within 12%% of rest (worst %.2f%%)"), worst * 100), worst < 0.12f);
    }
    else
    {
        success = false;
    }
    // Rules (CPU/GPU solver rules): a rope pinned at particle 0 solved with 4 substeps, and particle 4 without a live
    // link (its partner is never born), InvMass 0, drifting +X at 1 m/s: the solver leaves its Update velocity alone
    // (Damping 0.5 would halve it every step).
    if (play(TEXT("gpu-constraint-rules.lfxp"), 30, 5, particles))
    {
        auto worst = 0.0f;
        for (auto link = 0; link < 3; ++link)
            worst = FMath::Max(worst, FMath::Abs(FVector3f::Distance(position(particles, link), position(particles, link + 1)) - 0.1f) / 0.1f);
        const auto lone = liberafx::gpu::readGpuParticle(particles.GetData(), 4);
        AddInfo(FString::Printf(TEXT("rules: worst link %.3f%%, lone particle x %f v (%f, %f, %f)"), worst * 100, lone.position[0], lone.velocity[0], lone.velocity[1], lone.velocity[2]));
        TestTrue(TEXT("Rules pin stays put"), FVector3f::Distance(position(particles, 0), FVector3f(0, 0, 0)) < 1e-4f);
        TestTrue(FString::Printf(TEXT("Substepped rope links stay within 8%% of rest (worst %.2f%%)"), worst * 100), worst < 0.08f);
        TestTrue(FString::Printf(TEXT("A particle without links keeps its Update velocity (%f, %f, %f)"), lone.velocity[0], lone.velocity[1], lone.velocity[2]),
                 FMath::Abs(lone.velocity[0] - 1.0f) < 1e-4f && FMath::Abs(lone.velocity[1]) < 1e-6f && FMath::Abs(lone.velocity[2]) < 1e-6f);
        TestTrue(FString::Printf(TEXT("A particle without links drifts with Update (x %f)"), lone.position[0]), lone.position[0] > 0.45f && lone.position[0] < 0.55f);
    }
    else
    {
        success = false;
    }
    if (play(TEXT("gpu-constraint-ball.lfxp"), 120, 8, particles))
    {
        auto worst = 0.0f;
        auto nearest = MAX_flt;
        for (auto index = 1; index < 8; ++index)
        {
            nearest = FMath::Min(nearest, FVector3f::Distance(position(particles, index), FVector3f(0.2f, -0.3f, 0)) - 0.17f);
            worst = FMath::Max(worst, FMath::Abs(FVector3f::Distance(position(particles, index - 1), position(particles, index)) - 0.1f) / 0.1f);
        }
        AddInfo(FString::Printf(TEXT("ball: nearest %f, worst link %.3f%%"), nearest, worst * 100));
        TestTrue(TEXT("Ball pin stays put"), FVector3f::Distance(position(particles, 0), FVector3f(0, 0, 0)) < 1e-4f);
        TestTrue(FString::Printf(TEXT("The rope lies on the ball (nearest %f)"), nearest), nearest > -1e-3f && nearest < 1e-2f);
        TestTrue(FString::Printf(TEXT("Links over the ball stay within 8%% of rest (worst %.2f%%)"), worst * 100), worst < 0.08f);
    }
    else
    {
        success = false;
    }
    if (play(TEXT("gpu-constraint-two.lfxp"), 120, 8, particles))
    {
        auto worst = 0.0f;
        auto lowest = 0.0f;
        for (auto index = 1; index < 8; ++index)
        {
            lowest = FMath::Min(lowest, position(particles, index).Y);
            worst = FMath::Max(worst, FMath::Abs(FVector3f::Distance(position(particles, index - 1), position(particles, index)) - 0.1f) / 0.1f);
        }
        AddInfo(FString::Printf(TEXT("two: lowest %f, end x %f, worst link %.3f%%"), lowest, position(particles, 7).X, worst * 100));
        TestTrue(TEXT("The pin of two Constraints stays put"), FVector3f::Distance(position(particles, 0), FVector3f(0, 0, 0)) < 1e-4f);
        TestTrue(FString::Printf(TEXT("The floor of the lower Constraint holds the end (y %f, lowest %f)"), position(particles, 7).Y, lowest),
                 lowest > -0.4005f && position(particles, 7).Y < -0.39f);
        TestTrue(FString::Printf(TEXT("Links of two Constraints stay within 10%% of rest (worst %.2f%%)"), worst * 100), worst < 0.1f);
    }
    else
    {
        success = false;
    }
    if (play(TEXT("gpu-constraint-break.lfxp"), 11, 8, particles))
    {
        for (auto pair = 0; pair < 4; ++pair)
        {
            TestTrue(FString::Printf(TEXT("Break pin %d stays put"), pair),
                     FVector3f::Distance(position(particles, pair * 2), FVector3f(0, 0, pair * 0.5f)) < 1e-4f);
            TestTrue(FString::Printf(TEXT("Pair %d broke and moved freely (x %f)"), pair, position(particles, pair * 2 + 1).X),
                     FMath::Abs(position(particles, pair * 2 + 1).X - 1.0f) < 1e-3f);
        }
    }
    else
    {
        success = false;
    }
    return success;
}
#endif
