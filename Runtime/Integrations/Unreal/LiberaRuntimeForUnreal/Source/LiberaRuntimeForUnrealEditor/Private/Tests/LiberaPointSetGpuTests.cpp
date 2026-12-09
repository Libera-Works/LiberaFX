#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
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
#include "UObject/UObjectHash.h"

// Point Sets on GPU particles (#103, docs/design/point-sets-attributes.md) on a real RHI: 64 GPU
// particles spawn on the surface of the procedural unit Sphere of the Attribute Graph. Each
// particle writes the Point Set Position and Color = (Normal, triangle count), so the readback
// shows the block Core packs after the World Fields reaching the interpreter (ops 57-59).
// gpu-point-set-weighted.lfxp puts a Point Set Weight (Position.y masked at 0.01) in between: only the upper half emits.
// Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPointSetGpuTest, "Libera.Runtime.PointSetGpu",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPointSetGpuTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        AddWarning(TEXT("Point Set fixtures not supplied; pass -LiberaPointSetFixtures=<dir> to execute this test."));
        return true;
    }
    if (GUsingNullRHI)
    {
        AddWarning(TEXT("GPU particles need a real RHI."));
        return true;
    }
    auto run = [&](const TCHAR *file, bool weighted) -> bool
    {
        TArray<uint8> bytes;
        if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))))
        {
            return false;
        }
        // Root GPU particles need a manually ended root, as in the GPU fixture test.
        bytes[24] = 0;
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
            world->DestroyWorld(false);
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
        auto *camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        camera->SetWorldLocation(FVector(0, -10, 1));
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto prepared = effect->PrewarmEffect();
        const auto played = effect->Play();
        if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        {
            AddInfo(effect->LastError);
            return false;
        }
        auto findGpu = [&]() -> ULiberaGpuEffectRuntime *
        {
            TArray<UObject *> objects;
            GetObjectsWithOuter(actor, objects, false);
            for (auto *object : objects)
            {
                if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState())
                {
                    return runtime;
                }
            }
            return nullptr;
        };
        for (auto step = 0; step < 10; ++step)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        }
        FlushRenderingCommands();
        TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());
        auto *gpu = findGpu();
        TArray<uint8> particles;
        FString report;
        constexpr auto count = 64;
        if (!TestNotNull(TEXT("GPU runtime"), gpu) || !TestTrue(TEXT("GPU particle readback"), gpu->ReadParticlesForTest(count, particles, report)))
        {
            AddInfo(report);
            return false;
        }
        auto alive = 0, onSphere = 0, outward = 0, triangles = 0;
        auto lowestY = 1e9f, highestY = -1e9f;
        for (auto index = 0; index < count; ++index)
        {
            const auto *particle = reinterpret_cast<const float *>(particles.GetData() + index * 80);
            uint32 flag = 0;
            FMemory::Memcpy(&flag, particles.GetData() + index * 80 + 68, sizeof(flag));
            if (flag == 0)
            {
                continue;
            }
            ++alive;
            const auto position = FVector3f(particle[0], particle[1], particle[2]);
            const auto normal = FVector3f(particle[8], particle[9], particle[10]);
            const auto radius = position.Size();
            onSphere += radius > 0.95f && radius < 1.001f ? 1 : 0;
            outward += FMath::Abs(normal.Size() - 1) < 1e-3f && FVector3f::DotProduct(position, normal) > 0.9f * radius ? 1 : 0;
            triangles += particle[11] > 100 ? 1 : 0;
            lowestY = FMath::Min(lowestY, position.Y);
            highestY = FMath::Max(highestY, position.Y);
            if (index < 2)
            {
                AddInfo(FString::Printf(TEXT("particle %d: position %s, normal %s, triangles %f"), index, *position.ToString(),
                                        *normal.ToString(), particle[11]));
            }
        }
        AddInfo(FString::Printf(TEXT("alive %d, on sphere %d, outward %d, y %f .. %f"), alive, onSphere, outward, lowestY, highestY));
        TestEqual(TEXT("Every particle is alive"), alive, count);
        TestEqual(TEXT("Every particle lies on the unit Sphere"), onSphere, count);
        TestEqual(TEXT("Every normal is unit length and points outward"), outward, count);
        TestEqual(TEXT("Point Set Info counts the Sphere's triangles"), triangles, count);
        if (weighted)
        {
            // Point Set Weight (Position.y masked at 0.01): only the upper half emits.
            TestTrue(TEXT("Weighted particles stay on the upper half"), lowestY >= -1e-3f && highestY > 0.3f);
        }
        else
        {
            TestTrue(TEXT("Particles spread over the Sphere"), lowestY < -0.3f && highestY > 0.3f);
        }
        effect->Stop();
        return true;
    };
    const auto plain = run(TEXT("gpu-point-set.lfxp"), false);
    return run(TEXT("gpu-point-set-weighted.lfxp"), true) && plain;
}
#endif
