#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "LiberaLibraryAsset.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuVerification.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectHash.h"
#include "RenderingThread.h"

// Point Sets on GPU particles (#103, docs/design/point-sets-attributes.md) on a real RHI: 64 GPU
// particles spawn on the surface of the procedural unit Sphere of the Attribute Graph. Each
// particle writes the Point Set Position and Color = (Normal, triangle count), so the readback
// shows the block Core packs after the World Fields reaching the interpreter (ops 57-59).
// gpu-point-set-weighted.lfxp puts a Point Set Weight (Position.y masked at 0.01) in between: only the upper half emits.
// gpu-point-set-curve.lfxp (#105) spawns on a closed Procedural Spline (radius 2, XZ plane) and writes Color =
// (Tangent.x, Tangent.z, global u, length): the curve module of PointSet.lsl (header words 21-23).
// gpu-point-set-attributes.lfxp (#106) colours the Sphere with Point Attributes (noise, noise, 1, 1) and writes Color =
// the point's Color: the colour Core packs after running the rule.
// Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPointSetGpuTest, "Libera.Runtime.PointSetGpu",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPointSetGpuTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU particles need a real RHI."));
    }
    enum class Mode { Sphere, Weighted, Curve, Attributes };
    // #244: soft = the .lfxpts bound to the soft package's slot; scale = the radius of the sphere it holds.
    auto run = [&](const TCHAR *file, Mode mode, const TCHAR *soft = nullptr, float scale = 1) -> bool
    {
        TArray<uint8> bytes;
        if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))))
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
        auto *camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        camera->SetWorldLocation(FVector(0, -10, 1));
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        // #215/#244 soft Point Set library: the effect does not start until its slot is bound to a loaded library asset.
        ULiberaLibraryAsset *library = nullptr;
        ON_SCOPE_EXIT
        {
            if (library) library->RemoveFromRoot();
        };
        if (soft)
        {
            if (!TestEqual(TEXT("Waits for its soft library"), effect->Play(), ELiberaRuntimeResult::Ok) ||
                !TestTrue(TEXT("It is Loading"), effect->GetState() == ELiberaEffectState::Loading))
            {
                return false;
            }
            // The message names the library and its id.
            TestTrue(FString::Printf(TEXT("Unbound slot named (%s)"), *effect->LastError),
                     effect->LastError.Contains(TEXT("'Shapes' (")) && effect->LastError.Contains(TEXT("output 'Sphere'")));
            TArray<uint8> libraryBytes;
            library = NewObject<ULiberaLibraryAsset>();
            library->AddToRoot();
            FString error;
            if (!TestTrue(TEXT("Read library"), FFileHelper::LoadFileToArray(libraryBytes, *FPaths::Combine(directory, soft))) ||
                !TestEqual(TEXT("Accept library"), library->SetLibraryBytes(libraryBytes), ELiberaRuntimeResult::Ok) ||
                !TestTrue(TEXT("Library registered"), library->IsRegistered()) ||
                !TestTrue(FString::Printf(TEXT("Bind library (%s)"), *error), package->SetSoftLibrary(0, library, error)))
            {
                return false;
            }
        }
        const auto prepared = effect->Prewarm();
        const auto played = effect->Play();
        if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        {
            AddInfo(effect->LastError);
            return false;
        }
        auto findGpu = [&]() -> ULiberaGpuEffectRuntime *
        {
            TArray<UObject *> objects;
            GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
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
        if (!TestNotNull(TEXT("GPU runtime"), gpu) || !TestTrue(TEXT("GPU particle readback"), FLiberaGpuVerification::ReadParticles(*gpu, count, particles, report)))
        {
            AddInfo(report);
            return false;
        }
        auto alive = 0, onSphere = 0, outward = 0, triangles = 0;
        auto lowestY = 1e9f, highestY = -1e9f;
        auto onCurve = 0, roundTangent = 0, curveU = 0, curveLength = 0;
        auto coloured = 0;
        auto palest = 1e9f, reddest = -1e9f;
        int quadrants[4] = {};
        // The uniform pick spreads the 64 of the burst at global u = k / 64, one particle a slot.
        int spread[64] = {};
        for (auto index = 0; index < count; ++index)
        {
            const auto particle = liberafx::gpu::readGpuParticle(particles.GetData(), index);
            if (!particle.alive)
            {
                continue;
            }
            ++alive;
            const auto position = FVector3f(particle.position[0], particle.position[1], particle.position[2]);
            const auto normal = FVector3f(particle.color[0], particle.color[1], particle.color[2]);
            if (mode == Mode::Curve)
            {
                const auto ring = FMath::Sqrt(position.X * position.X + position.Z * position.Z);
                onCurve += FMath::Abs(ring - 2) < 0.03f && FMath::Abs(position.Y) < 1e-3f ? 1 : 0;
                roundTangent += FMath::Abs(particle.color[0] * position.X + particle.color[1] * position.Z) < 0.1f &&
                                        FMath::Abs(particle.color[0] * particle.color[0] + particle.color[1] * particle.color[1] - 1) < 1e-3f
                                    ? 1
                                    : 0;
                const auto angle = FMath::Fmod(FMath::Atan2(position.Z, position.X) / (2 * PI) + 1, 1.0f);
                const auto around = FMath::Abs(angle - particle.color[2]);
                curveU += FMath::Min(around, 1 - around) < 0.01f ? 1 : 0;
                curveLength += FMath::Abs(particle.color[3] - particle.color[2] * 12.5118885f) < 0.01f ? 1 : 0;
                ++quadrants[(position.X >= 0 ? 0 : 1) + (position.Z >= 0 ? 0 : 2)];
                const auto slot = particle.color[2] * 64;
                const auto nearest = FMath::RoundToInt(slot);
                if (FMath::Abs(slot - nearest) < 0.02f && nearest >= 0)
                {
                    ++spread[nearest % 64];
                }
                if (index < 2)
                {
                    AddInfo(FString::Printf(TEXT("particle %d: position %s, color %f %f %f %f"), index, *position.ToString(), particle.color[0],
                                            particle.color[1], particle.color[2], particle.color[3]));
                }
                continue;
            }
            if (mode == Mode::Attributes)
            {
                const auto red = particle.color[0];
                coloured += red >= -1e-4f && red <= 1.0001f && FMath::Abs(red - particle.color[1]) < 1e-4f && FMath::Abs(particle.color[2] - 1) < 1e-4f &&
                                    FMath::Abs(particle.color[3] - 1) < 1e-4f
                                ? 1
                                : 0;
                palest = FMath::Min(palest, red);
                reddest = FMath::Max(reddest, red);
                onSphere += position.Size() > 0.95f && position.Size() < 1.001f ? 1 : 0;
                if (index < 2)
                {
                    AddInfo(FString::Printf(TEXT("particle %d: position %s, color %f %f %f %f"), index, *position.ToString(), particle.color[0],
                                            particle.color[1], particle.color[2], particle.color[3]));
                }
                continue;
            }
            const auto radius = position.Size() / scale;
            onSphere += radius > 0.95f && radius < 1.001f ? 1 : 0;
            outward += FMath::Abs(normal.Size() - 1) < 1e-3f && FVector3f::DotProduct(position, normal) > 0.9f * radius * scale ? 1 : 0;
            triangles += particle.color[3] > 100 ? 1 : 0;
            lowestY = FMath::Min(lowestY, position.Y);
            highestY = FMath::Max(highestY, position.Y);
            if (index < 2)
            {
                AddInfo(FString::Printf(TEXT("particle %d: position %s, normal %s, triangles %f"), index, *position.ToString(),
                                        *normal.ToString(), particle.color[3]));
            }
        }
        TestEqual(TEXT("Every particle is alive"), alive, count);
        if (mode == Mode::Curve)
        {
            AddInfo(FString::Printf(TEXT("on curve %d, tangent %d, u %d, length %d, quadrants %d %d %d %d"), onCurve, roundTangent, curveU,
                                    curveLength, quadrants[0], quadrants[1], quadrants[2], quadrants[3]));
            TestEqual(TEXT("Every particle lies on the circle"), onCurve, count);
            TestEqual(TEXT("Every tangent runs round the circle"), roundTangent, count);
            TestEqual(TEXT("Global u follows the angle"), curveU, count);
            TestEqual(TEXT("Length = global u x curve length"), curveLength, count);
            TestTrue(TEXT("Particles go round the circle"), FMath::Min(FMath::Min(quadrants[0], quadrants[1]), FMath::Min(quadrants[2], quadrants[3])) >= 4);
            auto evenSlots = 0;
            for (const auto slotCount : spread)
            {
                evenSlots += slotCount == 1 ? 1 : 0;
            }
            TestEqual(TEXT("The uniform pick puts one particle at every k / 64"), evenSlots, 64);
            effect->Stop();
            return true;
        }
        if (mode == Mode::Attributes)
        {
            AddInfo(FString::Printf(TEXT("on sphere %d, coloured %d, red %f .. %f"), onSphere, coloured, palest, reddest));
            TestEqual(TEXT("Every particle lies on the unit Sphere"), onSphere, count);
            TestEqual(TEXT("Every particle has the Point Attributes colour (noise, noise, 1, 1)"), coloured, count);
            TestTrue(TEXT("The noise colour varies over the Sphere"), reddest - palest > 0.1f);
            effect->Stop();
            return true;
        }
        AddInfo(FString::Printf(TEXT("alive %d, on sphere %d, outward %d, y %f .. %f"), alive, onSphere, outward, lowestY, highestY));
        TestEqual(TEXT("Every particle lies on the unit Sphere"), onSphere, count);
        TestEqual(TEXT("Every normal is unit length and points outward"), outward, count);
        TestEqual(TEXT("Point Set Info counts the Sphere's triangles"), triangles, count);
        if (mode == Mode::Weighted)
        {
            // Point Set Weight (Position.y masked at 0.01): only the upper half emits.
            TestTrue(TEXT("Weighted particles stay on the upper half"), lowestY >= -1e-3f && highestY > 0.3f);
        }
        else
        {
            TestTrue(TEXT("Particles spread over the Sphere"), lowestY < -0.3f * scale && highestY > 0.3f * scale);
        }
        effect->Stop();
        return true;
    };
    const auto plain = run(TEXT("gpu-point-set.lfxp"), Mode::Sphere);
    const auto weighted = run(TEXT("gpu-point-set-weighted.lfxp"), Mode::Weighted);
    const auto curve = run(TEXT("gpu-point-set-curve.lfxp"), Mode::Curve);
    // #116: the same circle as the second of three curves in one set, named by number 4.
    const auto curves = run(TEXT("gpu-point-set-curves.lfxp"), Mode::Curve);
    // #215: the same Sphere from a Point Set library, hard (in the package) and soft (a registered library asset).
    // Soft first: a playing hard effect's package holds the same content (content-addressed), which a soft reader finds.
    const auto softLibrary = run(TEXT("gpu-point-set-library-soft.lfxp"), Mode::Sphere, TEXT("gpu-point-set-library.lfxpts"));
    // #244 swap: another library of the same output (a sphere of radius 0.5) bound to the same slot.
    const auto swapped = run(TEXT("gpu-point-set-library-soft.lfxp"), Mode::Sphere, TEXT("gpu-point-set-library-small.lfxpts"), 0.5f);
    const auto library = run(TEXT("gpu-point-set-library.lfxp"), Mode::Sphere);
    return run(TEXT("gpu-point-set-attributes.lfxp"), Mode::Attributes) && plain && weighted && curve && curves && library && softLibrary && swapped;
}
#endif
