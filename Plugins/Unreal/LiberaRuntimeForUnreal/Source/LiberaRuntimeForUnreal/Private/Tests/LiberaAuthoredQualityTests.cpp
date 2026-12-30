#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaQualityLibrary.h"
#include "LiberaTestWorld.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaAuthoredQualityTest, "Libera.Runtime.Quality.AuthoredComponent",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaAuthoredQualityTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaQualityFixture="), directory))
    {
        AddError(TEXT("Supply -LiberaQualityFixture=<isolated compiler-produced fixture directory>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    auto identities = FString{};
    if (!TestTrue(TEXT("Real authored package"), FFileHelper::LoadFileToArray(bytes,
            *FPaths::Combine(directory, TEXT("AuthoredQuality.lfxp")))) ||
        !TestTrue(TEXT("Real authored identities"), FFileHelper::LoadFileToString(identities,
            *FPaths::Combine(directory, TEXT("AuthoredQuality.json")))))
        return false;
    auto ids = TSharedPtr<FJsonObject>{};
    if (!TestTrue(TEXT("Parse identities"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(identities), ids)))
        return false;
    auto conditionId = FGuid{}, resultId = FGuid{};
    if (!TestTrue(TEXT("Quality node UUID"), FGuid::Parse(ids->GetStringField(TEXT("quality")), conditionId)) ||
        !TestTrue(TEXT("Signal-derived value UUID"), FGuid::Parse(ids->GetStringField(TEXT("result")), resultId)))
        return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated actual game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("Engine package validation"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    auto* component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = asset;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    // #146: the game passes the tier (the engine's Effects Quality is not read).
    const auto previousTier = ULiberaQualityLibrary::GetLiberaQualityTier();
    ULiberaQualityLibrary::SetLiberaQualityTier(3);
    ON_SCOPE_EXIT { ULiberaQualityLibrary::SetLiberaQualityTier(previousTier); };
    if (!TestEqual(TEXT("Public component publishes quality before authored OnStart"),
        component->Play(), ELiberaRuntimeResult::Ok))
        return false;
    auto condition = FVector4{}, value = FVector4{};
    auto width = int32{};
    TestEqual(TEXT("Read actual selected quality condition"),
        component->ReadRootValue(conditionId, condition, width), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("The game's tier (Ultra) chooses the authored Signal branch"), condition.X, 1.0);
    TestEqual(TEXT("Read Signal-derived pure value"),
        component->ReadRootValue(resultId, value, width), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Two FIFO Vector4 captures reach the component"), value.X, 2.0);
    component->Stop();
    return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaAuthoredPhaseRenderTest, "Libera.Runtime.Lifecycle.AuthoredPhaseRender",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaAuthoredPhaseRenderTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaLifecycleFixture="), directory))
    {
        AddError(TEXT("Supply -LiberaLifecycleFixture=<isolated compiler-produced fixture directory>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Real rendered phase preset"), FFileHelper::LoadFileToArray(bytes,
        *FPaths::Combine(directory, TEXT("PhasePresetRender.lfxp"))))) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated phase rendering world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto actor = world->SpawnActor<AActor>();
    auto asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("Phase package validation"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    auto component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = asset;
    // The phase positions are authored on the host's X axis in host units.
    component->EffectAxes = FIntVector(1, 2, 3);
    component->HostUnitsPerMetre = 1;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    auto material = NewObject<UMaterial>(component, NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    auto color = NewObject<UMaterialExpressionVectorParameter>(material);
    color->ParameterName = TEXT("Color");
    color->DefaultValue = FLinearColor::White;
    material->GetExpressionCollection().AddExpression(color);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
    material->PostEditChange();
    material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes); // #285: models are instances (the test's own material)
    component->AssetBindings.Add({TEXT("builtin:unlit-color"), material});
    auto cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("Actual model fixture"), cube)) return false;
    // Keep the engine asset untouched; bind a private model with a tint-capable material.
    auto model = DuplicateObject<UStaticMesh>(cube, component);
    model->SetMaterial(0, material);
    component->AssetBindings.Add({TEXT("/Engine/BasicShapes/Cube.Cube"), model});
    auto playResult = component->Play();
    if (!TestEqual(*FString::Printf(TEXT("Public component starts the actual phase preset: %s"),
        *component->LastError), playResult, ELiberaRuntimeResult::Ok)) return false;
    auto original = TOptional<FLiberaNativeDrawInfo>{};
    auto sample = [&](float delta, int32 phase)
    {
        component->TickComponent(delta, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
        FlushRenderingCommands();
        TestEqual(TEXT("Phase evaluation succeeds"), component->LastResult, ELiberaRuntimeResult::Ok);
        TestEqual(TEXT("All phases retain one render object"), component->GetRenderObjectCount(), 1);
        auto draws = TArray<FLiberaNativeDrawInfo>{};
        component->GetNativeDraws(draws);
        if (!TestEqual(TEXT("One real engine mesh"), draws.Num(), 1) ||
            !TestEqual(TEXT("The mesh has its material slot"), draws[0].Materials.Num(), 1)) return;
        if (!original) original = draws[0];
        TestTrue(TEXT("Phase changes retain the same mesh and instance"), draws[0].DrawId == original->DrawId &&
            draws[0].Mesh == model && draws[0].Materials[0] == original->Materials[0]);
        TestTrue(*FString::Printf(TEXT("Phase selects its actual engine transform (%s)"),
                *draws[0].LocalTransform.GetLocation().ToString()),
            FMath::IsNearlyEqual(draws[0].LocalTransform.GetLocation().X, double(phase - 1)));
        auto dynamic = Cast<UMaterialInstanceDynamic>(draws[0].Materials[0]);
        if (!TestNotNull(TEXT("Actual material instance"), dynamic)) return;
        auto expected = phase == 0 ? FLinearColor::Red :
            (phase == 1 ? FLinearColor::Green : FLinearColor::Blue);
        TestTrue(TEXT("Start red, Loop green, End blue reaches engine material"),
            dynamic->K2_GetVectorParameterValue(TEXT("Color")).Equals(expected));
        TestTrue(TEXT("Phase completion never adds an implicit Life Time"), component->IsPlaying());
    };
    sample(0, 0);
    sample(1, 0);
    sample(0.5f, 1);
    sample(2.5f, 1);
    sample(0.5f, 2);
    sample(95.5f, 2);
    TestEqual(TEXT("Explicit ForceEffect ends the retained instance"),
        component->Stop(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Explicit force clears the rendered scope"), component->GetRenderObjectCount(), 0);
    return true;
}
#endif
#endif
