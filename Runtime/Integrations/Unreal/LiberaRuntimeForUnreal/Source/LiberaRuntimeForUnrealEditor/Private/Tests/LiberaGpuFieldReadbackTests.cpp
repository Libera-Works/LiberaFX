#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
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
#include "RHIGlobals.h"

// GPU particles as World Field sources (#82 W6-3) on a real RHI: a GPU-only effect tagged
// Ki.Spark at +2 X keeps four GPU particles at its origin; the Crystal (CPU, origin) collects
// Ki within 4.5. The GPU reduces its particles to coarse cells and reads them back
// asynchronously, so a few frames later the Crystal counts one point about 2 away.
// Fixtures: `CommentImageSmokeTests --world-field-fixtures <new dir>` (gpu-field.txt).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuFieldReadbackTest, "Libera.Runtime.GpuFieldReadback",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuFieldReadbackTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaWorldFieldFixtures="), directory))
    {
        AddWarning(TEXT("World Field fixtures not supplied; pass -LiberaWorldFieldFixtures=<dir> to execute this test."));
        return true;
    }
    if (GUsingNullRHI)
    {
        AddWarning(TEXT("GPU readback needs a real RHI."));
        return true;
    }
    TArray<FString> lines;
    if (!TestTrue(TEXT("Read gpu-field.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("gpu-field.txt")))) ||
        !TestEqual(TEXT("Two fixtures"), lines.Num(), 2))
    {
        return false;
    }
    FGuid crystalSystem;
    ULiberaSpawnableAsset *packages[2] = {};
    for (auto i = 0; i < 2; ++i)
    {
        TArray<FString> parts;
        lines[i].ParseIntoArrayWS(parts);
        TArray<uint8> bytes;
        if (!TestEqual(TEXT("Fixture line has name, file and system"), parts.Num(), 3) ||
            !TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, parts[1]))))
        {
            return false;
        }
        if (i == 0 && !TestTrue(TEXT("Crystal system id parses"), FGuid::Parse(parts[2], crystalSystem)))
        {
            return false;
        }
        // Root GPU particles need a manually ended root, as in the GPU fixture test.
        bytes[24] = 0;
        packages[i] = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept package"), packages[i]->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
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
    // The CPU particle material contract: two-sided, instanced static meshes, the blend mode
    // and a Texture parameter (as in Libera.Runtime.WorldField).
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
    ULiberaSpawnableComponent *effects[2] = {};
    for (auto i = 0; i < 2; ++i)
    {
        auto *actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        // The fixtures place their systems through Owner Matrix -> Draw Matrix (#92): the GPU source's
        // readback points reach the World Field through its Draw Matrix.
        actor->SetActorLocation(FVector(i == 0 ? 0 : 2, 0, 0));
        auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = packages[i];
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
        AddInfo(FString::Printf(TEXT("effect %d prepare=%d play=%d detail=%s"), i, static_cast<int32>(prepared),
                                static_cast<int32>(played), *effect->LastError));
        if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        effects[i] = effect;
    }
    // The Crystal's one particle records Ki: (influence, inside, distance, count).
    const auto ki = [&](FVector4 &out) -> bool
    {
        uint32 count = 0;
        if (effects[0]->ReadCpuParticleCount(crystalSystem, count) != ELiberaRuntimeResult::Ok || count == 0)
        {
            return false;
        }
        uint64 particle = 0;
        double x, y, z, r, g, b, a, sx, sy;
        if (effects[0]->ReadCpuParticleAt(crystalSystem, 0, particle, x, y, z, r, g, b, a, sx, sy) != ELiberaRuntimeResult::Ok)
        {
            return false;
        }
        out = FVector4(r, g, b, a);
        return true;
    };
    auto seenAt = -1;
    FVector4 value;
    for (auto step = 0; step < 30 && seenAt < 0; ++step)
    {
        for (auto *effect : effects)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        // Let queued GPU work finish as it would over real frames (the readback is polled, never awaited).
        FlushRenderingCommands();
        if (ki(value) && value.W >= 1) seenAt = step;
    }
    for (auto *effect : effects)
    {
        TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());
    }
    AddInfo(FString::Printf(TEXT("Crystal Ki %s after %d steps"), *value.ToString(), seenAt));
    if (!TestTrue(TEXT("The Crystal collects the GPU particles through readback"), seenAt >= 0))
    {
        return false;
    }
    TestTrue(TEXT("The readback arrives a few steps late, not at once"), seenAt >= 2);
    TestEqual(TEXT("Four particles at one origin reduce to one point"), value.W, 1.0, 1e-6);
    TestEqual(TEXT("The point is about 2 away"), value.Z, 2.0, 0.01);
    TestEqual(TEXT("It is inside"), value.Y, 1.0, 1e-6);
    return true;
}
#endif
