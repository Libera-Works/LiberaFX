#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "RHIGlobals.h"
#include "UObject/UObjectHash.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// World Field (#82 W2) in a real Unreal world: two actors, two packages, one
// shared EffectWorld. The Crystal (origin) collects the Aura's Ki particles;
// the Aura (actor at +3 X) reads the Crystal's attractor. The fixtures come
// from `CommentImageSmokeTests --world-field-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaWorldFieldTest, "Libera.Runtime.WorldField",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaWorldFieldTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaWorldFieldFixtures="), directory))
    {
        AddWarning(TEXT("World Field fixtures not supplied; pass -LiberaWorldFieldFixtures=<dir> to execute this test."));
        return true;
    }
    TArray<FString> lines;
    if (!TestTrue(TEXT("Read world-field.txt"),
                  FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("world-field.txt")))) ||
        !TestEqual(TEXT("Two fixtures"), lines.Num(), 2))
    {
        return false;
    }
    struct FFixture
    {
        ULiberaSpawnableAsset *Package = nullptr;
        FGuid System;
        ULiberaSpawnableComponent *Effect = nullptr;
    };
    FFixture fixtures[2];
    for (auto i = 0; i < 2; ++i)
    {
        TArray<FString> parts;
        lines[i].ParseIntoArrayWS(parts);
        TArray<uint8> bytes;
        if (!TestEqual(TEXT("Fixture line has name, file and system"), parts.Num(), 3) ||
            !TestTrue(TEXT("System id parses"), FGuid::Parse(parts[2], fixtures[i].System)) ||
            !TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, parts[1]))))
        {
            return false;
        }
        // Root GPU particles (the Crystal's, W6-1) need a manually ended root, as in the GPU fixture test.
        bytes[24] = 0;
        fixtures[i].Package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept package"), fixtures[i].Package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        {
            return false;
        }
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
    auto *material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->BlendMode = BLEND_Additive;
    material->TwoSided = true;
    material->SetShadingModel(MSM_Unlit);
    auto *texture = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    texture->ParameterName = TEXT("Texture");
    texture->Texture =
        LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    material->GetExpressionCollection().AddExpression(texture);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, texture);
    material->GetEditorOnlyData()->Opacity.Connect(4, texture);
    auto needsRecompile = false;
    material->SetMaterialUsage(needsRecompile, MATUSAGE_InstancedStaticMeshes);
    material->PostEditChange();
    auto *alphaMaterial = DuplicateObject<UMaterial>(material, GetTransientPackage());
    alphaMaterial->BlendMode = BLEND_Translucent;
    alphaMaterial->PostEditChange();
    for (auto i = 0; i < 2; ++i)
    {
        auto *actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        // Effect axes = host axes, 1 host unit per metre: actor (3,0,0) is effect +3 X. The fixtures wire
        // Owner Matrix into each system's Draw Matrix, which places it in the World Field (#92).
        actor->SetActorLocation(FVector(i == 0 ? 0 : 3, 0, 0));
        auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = fixtures[i].Package;
        effect->EffectAxes = FIntVector(1, 2, 3);
        effect->HostUnitsPerMetre = 1;
        auto *camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        effect->EffectCameraOverride = camera;
        effect->AssetBindings.Add({TEXT("builtin:cpu-particle-additive"), material});
        effect->AssetBindings.Add({TEXT("builtin:cpu-particle-alpha"), alphaMaterial});
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto prepared = effect->PrewarmEffect();
        const auto played = effect->Play();
        AddInfo(FString::Printf(TEXT("World Field effect %d prepare=%d play=%d detail=%s"), i,
                                static_cast<int32>(prepared), static_cast<int32>(played), *effect->LastError));
        if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) ||
            !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        fixtures[i].Effect = effect;
    }
    for (auto step = 0; step < 3; ++step)
    {
        for (auto &fixture : fixtures)
        {
            fixture.Effect->TickComponent(1.0f / 60, LEVELTICK_All, &fixture.Effect->PrimaryComponentTick);
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    for (auto &fixture : fixtures)
    {
        TestEqual(TEXT("Both effects share one frame"), fixture.Effect->LastSimulationBatchSize, 2);
        TestEqual(TEXT("Shared advance succeeded"), fixture.Effect->LastResult, ELiberaRuntimeResult::Ok);
    }
    const auto color = [&](const FFixture &fixture, uint64 id, FVector4 &out) -> bool
    {
        uint32 count = 0;
        if (fixture.Effect->ReadCpuParticleCount(fixture.System, count) != ELiberaRuntimeResult::Ok)
        {
            return false;
        }
        for (uint32 index = 0; index < count; ++index)
        {
            uint64 particle = 0;
            double x, y, z, r, g, b, a, sx, sy;
            if (fixture.Effect->ReadCpuParticleAt(fixture.System, index, particle, x, y, z, r, g, b, a, sx, sy) ==
                    ELiberaRuntimeResult::Ok &&
                particle == id)
            {
                out = FVector4(r, g, b, a);
                return true;
            }
        }
        return false;
    };
    const auto closeTo = [](double value, double expected) { return FMath::Abs(value - expected) < 1e-6; };
    FVector4 ki, closer, farther;
    if (!TestTrue(TEXT("Crystal particle 1 alive"), color(fixtures[0], 1, ki)) ||
        !TestTrue(TEXT("Aura particle 1 alive"), color(fixtures[1], 1, closer)) ||
        !TestTrue(TEXT("Aura particle 2 alive"), color(fixtures[1], 2, farther)))
    {
        return false;
    }
    AddInfo(FString::Printf(TEXT("Crystal Ki %s; Aura pull %s / %s"), *ki.ToString(), *closer.ToString(),
                            *farther.ToString()));
    TestTrue(TEXT("Crystal sees the nearest Aura particle 4 away"),
             closeTo(ki.X, 1 - 4 / 4.5) && closeTo(ki.Y, 1) && closeTo(ki.Z, 4) && closeTo(ki.W, 1));
    TestTrue(TEXT("Near Aura particle is pulled with weight 0.6"),
             closeTo(closer.X, -1.2) && closeTo(closer.Y, 0) && closeTo(closer.W, .6));
    TestTrue(TEXT("Far Aura particle is pulled with weight 0.5"), closeTo(farther.X, -1) && closeTo(farther.W, .5));

    // W6-1: the Crystal's GPU particle (effect origin) reads Ki on the GPU through the packed
    // bindings and writes the same influence, inside, distance and count; Size.x = nearest x.
    if (!GUsingNullRHI)
    {
        TArray<UObject *> objects;
        GetObjectsWithOuter(fixtures[0].Effect->GetOwner(), objects, false);
        ULiberaGpuEffectRuntime *gpu = nullptr;
        for (auto *object : objects)
        {
            if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState())
            {
                gpu = runtime;
            }
        }
        TArray<uint8> bytes;
        FString report;
        if (TestNotNull(TEXT("The Crystal runs its GPU particles"), gpu) &&
            TestTrue(TEXT("GPU particle readback"), gpu->ReadParticlesForTest(4, bytes, report)))
        {
            auto found = false;
            for (auto index = 0; index < 4; ++index)
            {
                const auto *particle = reinterpret_cast<const float *>(bytes.GetData() + index * 80);
                uint32 alive = 0;
                FMemory::Memcpy(&alive, bytes.GetData() + index * 80 + 68, sizeof(alive));
                if (alive == 0)
                {
                    continue;
                }
                found = true;
                const FVector4 gpuColor(particle[8], particle[9], particle[10], particle[11]);
                AddInfo(FString::Printf(TEXT("GPU Ki %s, nearest x %f; CPU Ki %s"), *gpuColor.ToString(), particle[12],
                                        *ki.ToString()));
                const auto gpuClose = [](double value, double expected) { return FMath::Abs(value - expected) < 1e-4; };
                TestTrue(TEXT("GPU and CPU read the same Ki"), gpuClose(gpuColor.X, ki.X) && gpuClose(gpuColor.Y, ki.Y) &&
                                                                  gpuClose(gpuColor.Z, ki.Z) && gpuClose(gpuColor.W, ki.W));
                TestTrue(TEXT("GPU Ki nearest point is the Aura particle at x = 4"), gpuClose(particle[12], 4));
                // Field kinds (docs/design/field-kinds.md): Size.y = Force x of Kinds = (Noise x Bounds) + Slope,
                // as the CPU computes it (world-field-kinds.txt). Noise is float on both sides: 1e-3.
                FString kindsText;
                if (TestTrue(TEXT("Read world-field-kinds.txt"),
                        FFileHelper::LoadFileToString(kindsText, *FPaths::Combine(directory, TEXT("world-field-kinds.txt")))))
                {
                    const auto kindsExpected = FCString::Atod(*kindsText.TrimStartAndEnd());
                    AddInfo(FString::Printf(TEXT("GPU Kinds force x %f; CPU %f"), particle[13], kindsExpected));
                    TestTrue(TEXT("GPU reads the Field kinds as the CPU does"), FMath::Abs(particle[13] - kindsExpected) < 1e-3);
                }
                break;
            }
            TestTrue(TEXT("A GPU particle is alive"), found);
        }
        else
        {
            AddInfo(report);
        }
    }
    for (auto &fixture : fixtures)
    {
        fixture.Effect->Stop();
    }
    return !HasAnyErrors();
}
#endif
