#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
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
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "UObject/Package.h"

// Field memory and the Field topology (#82 W4) in a real Unreal world: the
// FieldTethers sample swallows its debris; its Field "Swallowed" remembers what
// came in, and Ribbon renderer ◆Tethers draws Radial lines from the center to it.
// The same effect without its Ribbon renderer plays far away, so the tethers'
// geometry is the difference in submitted bytes.
// Fixtures: `CommentImageSmokeTests --topology-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFieldTethersTest, "Libera.Runtime.FieldTethers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFieldTethersTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaTopologyFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaTopologyFixtures"));
    }
    FString fieldText;
    if (!TestTrue(TEXT("Read field-tethers.txt"), FFileHelper::LoadFileToString(fieldText, *FPaths::Combine(directory, TEXT("field-tethers.txt")))))
    {
        return false;
    }
    const auto field = FCString::Atoi(*fieldText.TrimStartAndEnd());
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
    auto *material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->BlendMode = BLEND_Additive;
    material->TwoSided = true;
    material->SetShadingModel(MSM_Unlit);
    auto *white = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    auto *texture = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    texture->ParameterName = TEXT("Texture");
    texture->Texture = white;
    material->GetExpressionCollection().AddExpression(texture);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, texture);
    material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    material->PostEditChange();

    const TCHAR *names[] = {TEXT("field-tethers-plain"), TEXT("field-tethers")};
    ULiberaSpawnableComponent *effects[2] = {};
    for (auto i = 0; i < 2; ++i)
    {
        TArray<uint8> bytes;
        if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(names[i]) + TEXT(".lfxp")))))
        {
            return false;
        }
        auto *package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        auto *actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        // Far apart: the plain copy's debris is drawn at its owner (Owner Matrix -> Draw Matrix in the
        // fixture), 1000 away; the FieldTethers effect stays at the origin, where its Field sits (#92).
        actor->SetActorLocation(FVector(i == 0 ? 1000.0 : 0.0, 0, 0));
        auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectAxes = FIntVector(1, 2, 3);
        effect->HostUnitsPerMetre = 1;
        auto *camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        camera->SetRelativeLocation(FVector(0, -10, 1));
        effect->EffectCameraOverride = camera;
        effect->AssetBindings.Add({TEXT("builtin:cpu-particle-additive"), material});
        effect->AssetBindings.Add({TEXT("builtin:cpu-particle-alpha"), material});
        effect->AssetBindings.Add({TEXT("builtin:ribbon"), material});
        effect->AssetBindings.Add({TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"), white});
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto prepared = effect->Prewarm();
        const auto played = effect->Play();
        AddInfo(FString::Printf(TEXT("%s prepare=%d play=%d detail=%s"), names[i], static_cast<int32>(prepared),
                                static_cast<int32>(played), *effect->LastError));
        if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        effects[i] = effect;
    }
    uint64 bytes[2] = {};
    for (auto step = 0; step < 120; ++step)
    {
        for (auto *effect : effects)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    FlushRenderingCommands();
    for (auto i = 0; i < 2; ++i)
    {
        TestEqual(FString::Printf(TEXT("%s advanced"), names[i]), effects[i]->LastResult, ELiberaRuntimeResult::Ok);
        TestTrue(FString::Printf(TEXT("%s has no error (%s)"), names[i], *effects[i]->LastError), effects[i]->LastError.IsEmpty());
        int32 logical = 0, primitives = 0, opaque = 0, batches = 0, live = 0, capacity = 0;
        effects[i]->GetNativeRenderSubmissionStats(logical, primitives, opaque, batches, live, capacity, bytes[i]);
        AddInfo(FString::Printf(TEXT("%s: primitives=%d live=%d bytes=%llu"), names[i], primitives, live, bytes[i]));
    }
    // What the Field holds now, in capture order.
    liberafx::CpuParticleSnapshot captured[512];
    SIZE_T count = 0;
    TestEqual(TEXT("Read the Field's captured debris"),
              effects[1]->ReadCpuFieldBatch(FGuid(), 0, field, 0, captured, UE_ARRAY_COUNT(captured), count), ELiberaRuntimeResult::Ok);
    AddInfo(FString::Printf(TEXT("Swallowed holds %d pieces"), static_cast<int32>(count)));
    TestTrue(TEXT("The core has swallowed debris"), count > 4);
    for (SIZE_T i = 0; i < count; ++i)
    {
        const auto &p = captured[i];
        TestTrue(TEXT("Captured debris is within the Field"),
                 FMath::Sqrt(p.position[0] * p.position[0] + p.position[1] * p.position[1] + p.position[2] * p.position[2]) <= 2.5 + 1e-9);
        if (i > 0) TestTrue(TEXT("Captured debris comes in capture order"), captured[i - 1].id < p.id);
    }
    TestTrue(TEXT("The tethers submit geometry"), bytes[1] > bytes[0]);
    for (auto *effect : effects)
    {
        effect->Stop();
    }
    return !HasAnyErrors();
}
#endif
