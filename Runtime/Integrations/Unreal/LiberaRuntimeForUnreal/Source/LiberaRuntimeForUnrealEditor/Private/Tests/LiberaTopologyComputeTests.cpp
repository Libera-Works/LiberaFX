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

// #88 Topology backend (docs/design/topology-backend.md) on a real GPU: each CPU particle topology fixture plays
// twice, once with Parent (CPU topology) and once with ComputeOnly (the GPU topology kernels, read back), and the
// Ribbon Draws' vertices must be the same every frame. Fixtures: `CommentImageSmokeTests --topology-fixtures <dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaTopologyComputeTest, "Libera.Runtime.TopologyCompute",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaTopologyComputeTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaTopologyFixtures="), directory))
    {
        AddWarning(TEXT("Topology fixtures not supplied; pass -LiberaTopologyFixtures=<dir> to execute this test."));
        return true;
    }
    if (GUsingNullRHI)
    {
        AddWarning(TEXT("TopologyCompute needs a real RHI (-d3d12 or -d3d11)."));
        return true;
    }
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT { world->DestroyWorld(false); };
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
    auto needsRecompile = false;
    material->SetMaterialUsage(needsRecompile, MATUSAGE_InstancedStaticMeshes);
    material->PostEditChange();

    const TCHAR *names[] = {TEXT("trail"), TEXT("chain"), TEXT("spatial"), TEXT("shortest-path"), TEXT("propagation"),
                            TEXT("sequential"), TEXT("merged"), TEXT("chain-placed")};
    constexpr auto count = static_cast<int32>(UE_ARRAY_COUNT(names));
    ULiberaSpawnableComponent *effects[count][2] = {};
    for (auto i = 0; i < count; ++i)
    {
        TArray<uint8> bytes;
        if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(names[i]) + TEXT(".lfxp")))))
            return false;
        for (auto backend = 0; backend < 2; ++backend)
        {
            auto *package = NewObject<ULiberaSpawnableAsset>();
            if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
            auto *actor = world->SpawnActor<AActor>();
            auto *root = NewObject<USceneComponent>(actor);
            actor->SetRootComponent(root);
            root->RegisterComponent();
            auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
            effect->bAutoPlay = false;
            effect->bUsePreparedHosts = false;
            effect->Package = package;
            effect->EffectAxes = FIntVector(1, 2, 3);
            effect->HostUnitsPerMetre = 1;
            effect->TopologyBackend = backend ? ELiberaTopologyBackendChoice::ComputeOnly : ELiberaTopologyBackendChoice::Parent;
            auto *camera = NewObject<UCameraComponent>(actor);
            camera->RegisterComponent();
            camera->SetWorldLocation(FVector(0, -10, 1));
            effect->EffectCameraOverride = camera;
            effect->AssetBindings.Add({TEXT("builtin:cpu-particle-additive"), material});
            effect->AssetBindings.Add({TEXT("builtin:cpu-particle-alpha"), material});
            effect->AssetBindings.Add({TEXT("builtin:ribbon"), material});
            effect->AssetBindings.Add({TEXT("/Game/T_Ribbon"), white});
            effect->AssetBindings.Add({TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"), white});
            actor->AddInstanceComponent(effect);
            effect->RegisterComponent();
            const auto played = effect->Play();
            if (!TestEqual(FString::Printf(TEXT("%s play (%s)"), names[i], *effect->LastError), played, ELiberaRuntimeResult::Ok))
                return false;
            TestEqual(TEXT("Backend in use"), effect->GetTopologyBackendInUse(),
                      backend ? ELiberaTopologyBackend::ComputeOnly : ELiberaTopologyBackend::Parent);
            effects[i][backend] = effect;
        }
    }
    int32 mismatches = 0;
    int64 vertexFloats[count] = {};
    for (auto step = 0; step < 40; ++step)
    {
        for (auto i = 0; i < count; ++i)
            for (auto *effect : effects[i])
            {
                effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                effect->UpdateOwnerPresentation();
            }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        for (auto i = 0; i < count; ++i)
        {
            TArray<float> cpu, gpu;
            int64 computeUpdates = 0, cpuUpdates = 0;
            int32 fallback = 0;
            effects[i][0]->GetTopologyRibbons(cpu, computeUpdates, cpuUpdates, fallback);
            if (computeUpdates != 0) AddError(FString::Printf(TEXT("%s: Parent ran on compute"), names[i]));
            effects[i][1]->GetTopologyRibbons(gpu, computeUpdates, cpuUpdates, fallback);
            if (cpuUpdates != 0 || fallback != 0)
                AddError(FString::Printf(TEXT("%s step %d: ComputeOnly ran %lld updates on the CPU (fallback %d)"), names[i], step,
                                         cpuUpdates, fallback));
            vertexFloats[i] = FMath::Max<int64>(vertexFloats[i], cpu.Num());
            if (cpu.Num() != gpu.Num())
            {
                if (++mismatches <= 10)
                    AddError(FString::Printf(TEXT("%s step %d: %d CPU floats, %d compute"), names[i], step, cpu.Num(), gpu.Num()));
                continue;
            }
            for (auto k = 0; k < cpu.Num(); ++k)
                if (FMath::Abs(cpu[k] - gpu[k]) > 1e-3f * FMath::Max(1.0f, FMath::Abs(cpu[k])))
                {
                    if (++mismatches <= 10)
                        AddError(FString::Printf(TEXT("%s step %d float %d: CPU %f compute %f"), names[i], step, k, cpu[k], gpu[k]));
                    break;
                }
        }
    }
    FlushRenderingCommands();
    for (auto i = 0; i < count; ++i)
    {
        int64 computeUpdates = 0, cpuUpdates = 0;
        int32 fallback = 0;
        TArray<float> gpu;
        effects[i][1]->GetTopologyRibbons(gpu, computeUpdates, cpuUpdates, fallback);
        AddInfo(FString::Printf(TEXT("%s: %lld vertex floats at most, %lld compute updates"), names[i], vertexFloats[i], computeUpdates));
        TestTrue(FString::Printf(TEXT("%s drew a ribbon"), names[i]), vertexFloats[i] > 0);
        TestTrue(FString::Printf(TEXT("%s ran on compute"), names[i]), computeUpdates > 0);
        TestTrue(FString::Printf(TEXT("%s has no error (%s)"), names[i], *effects[i][1]->LastError), effects[i][1]->LastError.IsEmpty());
    }
    TestEqual(TEXT("ComputeOnly draws what Parent draws"), mismatches, 0);
    return true;
}
#endif
