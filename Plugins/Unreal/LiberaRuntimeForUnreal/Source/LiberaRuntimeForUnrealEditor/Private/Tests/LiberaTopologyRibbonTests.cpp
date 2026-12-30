#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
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
#include "UObject/Package.h"

// Ribbon renderer of particles (#82 W3-2) in a real Unreal world: the CPU fountain
// alone, with a Trail and with a Chain of its particles drawn by Ribbon renderer.
// The particles are identical (same seed), so the ribbon's geometry is the
// difference in submitted bytes. Fixtures: `CommentImageSmokeTests --topology-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaTopologyRibbonTest, "Libera.Runtime.TopologyRibbon",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaTopologyRibbonTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaTopologyFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaTopologyFixtures"));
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

    // topology-ops-restore T1: Spatial, Shortest Path, Neighbor Propagation, Sequential and a Merge (Spatial + Chain, filtered).
    // chain-placed (#92): the fountain drawn at (1000, 0, 0) by its Draw Matrix, its Chain drawn by a Direct Draw at
    // (1000, 0, 500) (#286: the Direct Draw's matrix alone); built in effect world, drawn under the coordinate basis only.
    const TCHAR *names[] = {TEXT("plain"), TEXT("trail"), TEXT("chain"), TEXT("spatial"), TEXT("shortest-path"),
                            TEXT("propagation"), TEXT("sequential"), TEXT("merged"), TEXT("chain-placed"),
                            // #103: a Point Set topology (sphere points joined by Spatial), without and with its Ribbon renderer.
                            TEXT("point-set-topology-plain"), TEXT("point-set-topology"),
                            // #183: a Point Set joined by Point Order (closed) and drawn by four Direct Ribbons, no particles.
                            TEXT("point-set-rings"),
                            // #479: a Point Set and particles joined along the edges of a ball.
                            TEXT("surface")};
    constexpr auto count = static_cast<int32>(UE_ARRAY_COUNT(names));
    ULiberaSpawnableComponent *effects[count] = {};
    for (auto i = 0; i < count; ++i)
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
        auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectAxes = FIntVector(1, 2, 3);
        effect->HostUnitsPerMetre = 1;
        auto *camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        camera->SetWorldLocation(FVector(0, -10, 1));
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
    uint64 bytes[count] = {};
    for (auto step = 0; step < 30; ++step)
    {
        for (auto *effect : effects)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    LiberaTestFrame::End();
    for (auto i = 0; i < count; ++i)
    {
        TestEqual(FString::Printf(TEXT("%s advanced"), names[i]), effects[i]->LastResult, ELiberaRuntimeResult::Ok);
        TestTrue(FString::Printf(TEXT("%s has no error (%s)"), names[i], *effects[i]->LastError), effects[i]->LastError.IsEmpty());
        int32 logical = 0, primitives = 0, opaque = 0, batches = 0, live = 0, capacity = 0;
        effects[i]->GetNativeRenderSubmissionStats(logical, primitives, opaque, batches, live, capacity, bytes[i]);
        AddInfo(FString::Printf(TEXT("%s: primitives=%d live=%d bytes=%llu"), names[i], primitives, live, bytes[i]));
        if (i != 11) TestTrue(FString::Printf(TEXT("%s has live particles"), names[i]), live > 2);
    }
    TestTrue(TEXT("The Trail ribbon submits geometry"), bytes[1] > bytes[0]);
    TestTrue(TEXT("The Chain ribbon submits geometry"), bytes[2] > bytes[0]);
    for (auto i = 3; i < 9; ++i)
        TestTrue(FString::Printf(TEXT("The %s ribbon submits geometry"), names[i]), bytes[i] > bytes[0]);
    TestTrue(TEXT("The Point Set topology submits geometry"), bytes[10] > bytes[9]);
    TestTrue(TEXT("The Point Set rings submit geometry without a particle system"), bytes[11] > 0);
    TestTrue(TEXT("Surface Edges submit the lines of a ball"), bytes[12] > 0);
    // #194: Direct Draws only at the root, End automatically when idle on: the effect has no end of its own.
    TestFalse(TEXT("The Point Set rings are still playing (a Direct Draw-only effect stays until stopped)"), effects[11]->bRootFinished);
    // The Merge draws a Spatial and a Chain: more than the Chain alone.
    TestTrue(TEXT("The merged ribbon submits both branches"), bytes[7] > bytes[2] && bytes[7] > bytes[3]);
    // Placement moves the strips, not their shape: the placed Chain submits as much as the Chain.
    TestEqual(TEXT("The placed Chain submits the Chain's geometry"), bytes[8], bytes[2]);
    return true;
}
#endif
