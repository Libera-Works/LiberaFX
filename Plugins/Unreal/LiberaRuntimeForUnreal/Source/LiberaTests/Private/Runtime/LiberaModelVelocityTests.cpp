#if WITH_DEV_AUTOMATION_TESTS

#include "AssetCompilingManager.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Gpu/LiberaGpuModelPlaces.h"
#include "HAL/IConsoleManager.h"
#include "InstanceDataSceneProxy.h"
#include "LiberaEffectComponent.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestRenderer.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneProxy.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/Package.h"

// #573 (docs/design/model-velocity.md).
// Libera.Runtime.Rendering.ModelVelocity: what the primitive of CPU-written models gives the engine as the places of the frame before.
// Libera.Render.ModelVelocity: the engine's own velocity of opaque and masked models, read from its velocity texture, for
// surface-{cpu,gpu}-model-{opaque,masked}.lfxp in the folder -LiberaMaterialParameterFixtures=<dir>. Their boxes rise with 1 m/s, one is
// born and one dies every second. A cube of the engine rises beside them as fast: every pixel of the models must have its velocity, with
// a still and a moving camera, none once the time stops, and none in the frame in which the game says that it put them elsewhere. With
// Libera.Models.Velocity 0 they have none. The tables for it exist only while a picture uses the velocity.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaModelVelocityContractTest, "Libera.Runtime.Rendering.ModelVelocity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaModelVelocityPixelTest, "Libera.Render.ModelVelocity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaModelVelocity
{
UWorld* NewWorld()
{
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    return UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
}

// Where the proxy of a primitive says that its instances were in the frame before, in the world; empty without a velocity.
TArray<FVector> Before(const FLiberaNativeInstancedMeshPrimitive& primitive, const FTransform& primitiveTransform)
{
    auto result = TArray<FVector>{};
    const auto* proxy = primitive.GetSceneDesc() ? primitive.GetSceneDesc()->GetSceneProxy() : nullptr;
    FlushRenderingCommands();
    ENQUEUE_RENDER_COMMAND(LiberaReadBefore)([proxy, &result, primitiveTransform](FRHICommandListImmediate&)
    {
        const auto* buffers = proxy ? proxy->GetInstanceSceneDataBuffers() : nullptr;
        if (!buffers) return;
        const auto view = buffers->GetReadView();
        if (!view.Flags.bHasPerInstanceDynamicData) return;
        for (const auto& place : view.PrevInstanceToPrimitiveRelative)
            result.Add(FMatrix(place.ToMatrix44f()).GetOrigin() + primitiveTransform.GetLocation()); // the primitives of this test are not turned
    });
    FlushRenderingCommands();
    return result;
}

// Red and green: half plus 32 times the velocity; blue: something is there.
UMaterial* ShowVelocity()
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->MaterialDomain = MD_PostProcess;
    material->BlendableLocation = BL_ReplacingTonemapper;
    auto* show = NewObject<UMaterialExpressionCustom>(material);
    show->OutputType = CMOT_Float3;
    show->Code = TEXT("return float3(0.5 + Velocity.xy * 32, Depth.x < 10000 ? 1 : 0);");
    show->Inputs.SetNum(2);
    for (const auto& [index, name, id] : {TTuple<int32, const TCHAR*, ESceneTextureId>{0, TEXT("Velocity"), PPI_Velocity}, {1, TEXT("Depth"), PPI_SceneDepth}})
    {
        auto* texture = NewObject<UMaterialExpressionSceneTexture>(material);
        texture->SceneTextureId = id;
        material->GetExpressionCollection().AddExpression(texture);
        show->Inputs[index].InputName = name;
        show->Inputs[index].Input.Connect(0, texture);
    }
    material->GetExpressionCollection().AddExpression(show);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, show);
    material->PostEditChange();
    return material;
}

int32 Tables()
{
    auto result = 0;
    ENQUEUE_RENDER_COMMAND(LiberaCountTables)([&result](FRHICommandListImmediate&) { result = LiberaModelVelocity::DrawsWithTables(); });
    FlushRenderingCommands();
    return result;
}

constexpr int32 kLbSize = 256, kLbColumns = 4; // three effects and the engine's cube
constexpr double kLbWidth = 860, kLbPitch = 200, kLbCentre = 200;

struct FColumn
{
    FVector2D Value = FVector2D::ZeroVector; // the median
    int32 Covered = 0, Wrong = 0;            // Wrong: not the value of the cube
};

// A picture's columns; the last one is the cube.
TArray<FColumn> Columns(const TArray<FFloat16Color>& pixels)
{
    auto values = TArray<TArray<FVector2D>>{};
    values.SetNum(kLbColumns);
    for (auto index = 0; index < pixels.Num(); ++index)
    {
        if (pixels[index].B.GetFloat() < 0.5f) continue;
        const auto across = ((index % kLbSize + 0.5) / kLbSize - 0.5) * kLbWidth;
        const auto column = FMath::Clamp(FMath::FloorToInt32(across / kLbPitch + kLbColumns / 2.0), 0, kLbColumns - 1);
        values[column].Emplace(pixels[index].R.GetFloat(), pixels[index].G.GetFloat());
    }
    auto result = TArray<FColumn>{};
    for (auto& found : values)
    {
        auto& column = result.AddDefaulted_GetRef();
        column.Covered = found.Num();
        if (found.IsEmpty()) continue;
        found.Sort([](const auto& a, const auto& b) { return a.X < b.X; });
        column.Value.X = found[found.Num() / 2].X;
        found.Sort([](const auto& a, const auto& b) { return a.Y < b.Y; });
        column.Value.Y = found[found.Num() / 2].Y;
    }
    for (auto column = 0; column < kLbColumns; ++column)
        for (const auto& value : values[column]) result[column].Wrong += !value.Equals(result.Last().Value, 0.02);
    return result;
}

void Check(FAutomationTestBase& test, const FString& directory, const TCHAR* file, const TCHAR* cvar, bool mirrored, bool velocity, UMaterial* shows)
{
    const auto name = FString::Printf(TEXT("%s%s%s%s"), file, cvar ? TEXT(", ") : TEXT(""), cvar ? cvar : TEXT(""), mirrored ? TEXT(", mirrored") : TEXT("")) +
        (velocity ? TEXT("") : TEXT(", without velocity"));
    auto& console = IConsoleManager::Get();
    const auto set = [&](const TCHAR* variable, int32 value)
    {
        auto* found = console.FindConsoleVariable(variable);
        const auto kept = found ? found->GetInt() : 0;
        if (test.TestNotNull(variable, found)) found->Set(value, ECVF_SetByCode);
        return kept;
    };
    const auto keptCvar = cvar ? set(cvar, 0) : 0;
    const auto keptVelocity = set(TEXT("Libera.Models.Velocity"), velocity);
    const auto keptMethod = set(TEXT("r.AntiAliasingMethod"), 2); // temporal: the engine then needs the velocity
    ON_SCOPE_EXIT
    {
        if (cvar) set(cvar, keptCvar);
        set(TEXT("Libera.Models.Velocity"), keptVelocity);
        set(TEXT("r.AntiAliasingMethod"), keptMethod);
    };
    auto bytes = TArray<uint8>{};
    const auto package = TStrongObjectPtr<ULiberaSpawnableAsset>(NewObject<ULiberaSpawnableAsset>());
    const auto path = directory / (FString(file) + TEXT(".lfxp"));
    if (!test.TestTrue(*(TEXT("Read ") + path), FFileHelper::LoadFileToArray(bytes, *path)) ||
        !test.TestEqual(*(TEXT("Accept ") + name), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return;
    auto* world = NewWorld();
    if (!test.TestNotNull(TEXT("Isolated game world"), world)) return;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    auto effects = TArray<ULiberaEffectComponent*>{};
    ON_SCOPE_EXIT
    {
        for (auto* effect : effects) effect->Stop();
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };

    const auto eye = FVector(-900, 0, kLbCentre);
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(eye, FRotator::ZeroRotator);
    const auto across = [](int32 column) { return (column - (kLbColumns - 1) / 2.0) * kLbPitch; };
    for (auto index = 0; index < kLbColumns - 1; ++index)
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorTransform(FTransform(FQuat::Identity, FVector(0, across(index), 0), FVector(1, mirrored ? -1 : 1, 1)));
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package.Get();
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        effects.Add(effect);
        const auto played = effect->Play();
        if (!test.TestEqual(*FString::Printf(TEXT("%s plays: %s"), *name, *effect->LastError), played, ELiberaRuntimeResult::Ok)) return;
    }
    // Six and a half seconds, so that births and deaths have moved the particles in their arrays.
    constexpr auto kLbFrames = 390;
    constexpr auto kLbStep = 1.0f / 60;
    auto* cube = world->SpawnActor<AStaticMeshActor>();
    cube->SetMobility(EComponentMobility::Movable);
    cube->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    auto height = kLbCentre - 100.0 * kLbStep * kLbFrames;
    cube->SetActorLocation(FVector(0, across(kLbColumns - 1), height));

    auto* capture = world->SpawnActor<ASceneCapture2D>(eye, FRotator::ZeroRotator);
    auto* view = capture->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(kLbSize, kLbSize, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = view->bCaptureOnMovement = false;
    view->bAlwaysPersistRenderingState = true; // the camera's place of the picture before
    view->ProjectionType = ECameraProjectionMode::Orthographic;
    view->OrthoWidth = kLbWidth;
    view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
    view->ShowFlags.SetPostProcessing(true);
    view->ShowFlags.SetPostProcessMaterial(true);
    view->ShowFlags.SetAntiAliasing(true);
    view->ShowFlags.SetTemporalAA(true);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    view->PostProcessSettings.AddBlendable(shows, 1);

    // The CPU path rests at the end of a frame with another number than its last places had, as in a game.
    const auto step = [&](float seconds, double aside, bool picture)
    {
        ++GFrameCounter;
        // As the engine's loop does for every scene: only so the place of the cube becomes its place before.
        ENQUEUE_RENDER_COMMAND(LiberaStartFrame)([scene = world->Scene](FRHICommandListImmediate&) { scene->StartFrame(); });
        world->TimeSeconds += seconds;
        world->RealTimeSeconds += kLbStep; // a view whose real time stands at 0 forgets where its camera was
        height += 100.0 * seconds;
        cube->SetActorLocation(FVector(0, across(kLbColumns - 1), height));
        camera->AddWorldOffset(FVector(0, aside, 0));
        capture->AddActorWorldOffset(FVector(0, aside, 0));
        for (auto* effect : effects) effect->TickComponent(seconds, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, seconds);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        if (!picture) return;
        view->CaptureScene();
        FlushRenderingCommands();
    };
    const auto read = [&](const TCHAR* what)
    {
        auto pixels = TArray<FFloat16Color>{};
        test.TestTrue(*(name + TEXT(": pixels read")), target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) && pixels.Num() == kLbSize * kLbSize);
        auto columns = Columns(pixels);
        for (auto index = 0; index < columns.Num(); ++index)
            test.AddInfo(FString::Printf(TEXT("%s, %s, column %d: %d pixels, velocity %.4f %.4f, %d not the cube's"), *name, what, index, columns[index].Covered,
                columns[index].Value.X, columns[index].Value.Y, columns[index].Wrong));
        return columns;
    };
    const auto all = [&](const TArray<FColumn>& columns, const TCHAR* what, bool same)
    {
        for (auto index = 0; index < columns.Num() - 1; ++index)
        {
            test.TestTrue(*FString::Printf(TEXT("%s, %s: effect %d is drawn"), *name, what, index), columns[index].Covered > 1000);
            if (same) test.TestTrue(*FString::Printf(TEXT("%s, %s: effect %d has the velocity of the cube"), *name, what, index), columns[index].Wrong * 50 < columns[index].Covered);
            else test.TestTrue(*FString::Printf(TEXT("%s, %s: effect %d has not the velocity of the cube"), *name, what, index), columns[index].Wrong * 2 > columns[index].Covered);
        }
    };
    for (auto frame = 0; frame < 20; ++frame) step(kLbStep, 0, frame % 5 == 0);
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    FAssetCompilingManager::Get().FinishAllCompilation();
    for (auto frame = 20; frame < kLbFrames - 8; ++frame) step(kLbStep, 0, false);
    test.TestEqual(*(name + TEXT(": tables while no picture is made")), Tables(), 0);
    for (auto frame = kLbFrames - 8; frame < kLbFrames; ++frame) step(kLbStep, 0, true);
    const auto onGpu = velocity && !(cvar && FCString::Strcmp(cvar, TEXT("Libera.CpuModels.Gpu")) == 0);
    test.TestEqual(*(name + TEXT(": tables while pictures use the velocity")), Tables() > 0, onGpu);
    const auto moving = read(TEXT("rising"));
    // The cube is the ruler: without the velocity of its movement nothing here is proven. A velocity of 2 is the whole picture.
    const auto risen = FVector2D(0.5, 0.5 + 32 * 2 * 100 * kLbStep / kLbWidth);
    if (!test.TestTrue(*(name + TEXT(": the engine's cube has the velocity of its movement")), moving.Last().Covered > 400 && moving.Last().Value.Equals(risen, 0.01))) return;
    all(moving, TEXT("rising"), velocity);
    if (!velocity) return;
    for (auto frame = 0; frame < 3; ++frame) step(kLbStep, 1, true);
    const auto both = read(TEXT("rising, the camera moves"));
    test.TestTrue(*(name + TEXT(": the camera moves across")), FMath::Abs(both.Last().Value.X - 0.5) > 0.03);
    all(both, TEXT("rising, the camera moves"), true);
    for (auto frame = 0; frame < 6; ++frame) step(0, 0, true);
    const auto still = read(TEXT("at rest"));
    test.TestTrue(*(name + TEXT(": the cube rests")), still.Last().Value.Equals(FVector2D(0.5), 0.01));
    all(still, TEXT("at rest"), true);

    // They rise again, and in one frame the game puts the effects elsewhere: a little, so that a velocity would show, and it says so.
    for (auto frame = 0; frame < 3; ++frame) step(kLbStep, 0, true);
    const auto put = [&](bool told)
    {
        for (auto* effect : effects)
        {
            effect->GetOwner()->AddActorWorldOffset(FVector(0, 4, 0));
            if (told) effect->ReportOwnerJump(0);
        }
        step(kLbStep, 0, true);
        return read(told ? TEXT("put elsewhere, told") : TEXT("moved aside"));
    };
    const auto aside = put(false), elsewhere = put(true);
    for (auto index = 0; index < kLbColumns - 1; ++index)
    {
        test.TestTrue(*FString::Printf(TEXT("%s: effect %d moves aside"), *name, index), FMath::Abs(aside[index].Value.X - 0.5) > 0.1);
        test.TestTrue(*FString::Printf(TEXT("%s: effect %d has not moved when it was put elsewhere"), *name, index), elsewhere[index].Value.Equals(FVector2D(0.5), 0.01));
    }
    step(kLbStep, 0, true);
    all(read(TEXT("after that")), TEXT("after that"), true);

    // Without a use of the velocity the tables go.
    set(TEXT("r.AntiAliasingMethod"), 0);
    view->ShowFlags.SetTemporalAA(false);
    view->ShowFlags.SetMotionBlur(false);
    view->ShowFlags.SetGlobalIllumination(false);
    for (auto frame = 0; frame < 8; ++frame) step(kLbStep, 0, true);
    test.TestEqual(*(name + TEXT(": tables while pictures do not use the velocity")), Tables(), 0);
}
}

bool FLiberaModelVelocityPixelTest::RunTest(const FString&)
{
    using namespace LiberaModelVelocity;
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMaterialParameterFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaMaterialParameterFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) return LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"));
    const auto shows = TStrongObjectPtr<UMaterial>(ShowVelocity());
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    if (const auto* resource = shows->GetMaterialResource(LiberaTestRenderer::Platform()); TestNotNull(TEXT("The material that shows the velocity"), resource))
        TestEqual(TEXT("It compiles"), FString::Join(resource->GetCompileErrors(), TEXT("\n")), FString());
    if (HasAnyErrors()) return false;
    const auto look = [&](const TCHAR* file, const TCHAR* cvar = nullptr, bool mirrored = false, bool velocity = true)
    {
        Check(*this, directory, file, cvar, mirrored, velocity, shows.Get());
    };
    look(TEXT("surface-cpu-model-opaque"));
    look(TEXT("surface-cpu-model-masked"));
    look(TEXT("surface-cpu-model-opaque"), TEXT("libera.Render.BatchDraws"));
    look(TEXT("surface-cpu-model-opaque"), TEXT("Libera.CpuModels.Gpu"));
    look(TEXT("surface-cpu-model-opaque"), nullptr, true);
    look(TEXT("surface-cpu-model-opaque"), TEXT("Libera.CpuModels.Gpu"), true);
    look(TEXT("surface-cpu-model-opaque"), nullptr, false, false);
    if (!LiberaTestRenderer::GpuParts()) return !HasAnyErrors();
    look(TEXT("surface-gpu-model-opaque"));
    look(TEXT("surface-gpu-model-masked"));
    look(TEXT("surface-gpu-model-opaque"), nullptr, true);
    look(TEXT("surface-gpu-model-opaque"), nullptr, false, false);
    return !HasAnyErrors();
}

bool FLiberaModelVelocityContractTest::RunTest(const FString&)
{
    using namespace LiberaModelVelocity;
    auto* world = NewWorld();
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); };
    auto* actor = world->SpawnActor<AActor>();
    auto* owner = NewObject<ULiberaEffectComponent>(actor);
    actor->AddInstanceComponent(owner);
    owner->RegisterComponent();
    auto* mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("A mesh"), mesh)) return false;
    const auto make = [&](EBlendMode blend)
    {
        auto* material = NewObject<UMaterial>(owner, NAME_None, RF_Transient);
        material->BlendMode = blend;
        material->SetShadingModel(MSM_Unlit);
        material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
        return TArray<TObjectPtr<UMaterialInterface>>{material};
    };
    const auto at = [](double x, bool mirrored = false) { return FTransform(FQuat::Identity, FVector(x, 0, 10), FVector(mirrored ? -1 : 1, 1, 1)); };
    const auto colors = TArray<FLinearColor>{FLinearColor::White, FLinearColor::White, FLinearColor::White};
    const auto start = TArray<FTransform>{at(0), at(20), at(40)};
    const auto places = [&](const FLiberaNativeInstancedMeshPrimitive& primitive, const TCHAR* what, TConstArrayView<double> expected, const FTransform& frame = FTransform::Identity)
    {
        const auto found = Before(primitive, frame);
        if (!TestEqual(*FString::Printf(TEXT("%s: places of the frame before"), what), found.Num(), expected.Num())) return;
        for (auto index = 0; index < found.Num(); ++index)
            TestEqual(*FString::Printf(TEXT("%s: instance %d was at"), what, index), found[index].X, expected[index], 0.01);
    };
    for (const auto blend : {BLEND_Opaque, BLEND_Masked, BLEND_Translucent, BLEND_Additive})
        for (const auto models : {true, false})
        {
            auto materials = make(blend);
            auto primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
            primitive->bSplitMirrored = models;
            const auto wanted = models && (blend == BLEND_Opaque || blend == BLEND_Masked);
            const auto what = FString::Printf(TEXT("%s, blend mode %d"), models ? TEXT("models") : TEXT("sprites"), int32(blend));
            TestTrue(*(what + TEXT(" register")), primitive->CreateWithInstances(*owner->GetPlay(), mesh, MakeArrayView(materials), start, colors, FTransform::Identity));
            TestEqual(*(what + TEXT(": a velocity")), primitive->HasVelocity(), wanted);
            places(*primitive, *(what + TEXT(", new")), wanted ? TArray<double>{0, 20, 40} : TArray<double>{});
            primitive->Remove();
            if (!LiberaTestRenderer::GpuParts()) continue;
            auto compute = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
            compute->bSplitMirrored = models;
            TestTrue(*(what + TEXT(" of the GPU register")), compute->CreateForCompute(*owner->GetPlay(), mesh, MakeArrayView(materials), 100, 4));
            FlushRenderingCommands();
            if (const auto* proxy = compute->GetSceneDesc() ? compute->GetSceneDesc()->GetSceneProxy() : nullptr; TestNotNull(TEXT("Their proxy"), proxy))
                TestEqual(*(what + TEXT(" of the GPU: the engine draws their velocity")), proxy->AlwaysHasVelocity(), wanted);
            compute->Remove();
        }

    auto materials = make(BLEND_Opaque);
    auto models = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
    models->bSplitMirrored = true;
    TestTrue(TEXT("Models register"), models->CreateWithInstances(*owner->GetPlay(), mesh, MakeArrayView(materials), start, colors, FTransform::Identity));
    models->Before = {at(1), at(2), at(3)};
    TestTrue(TEXT("They move"), models->Update({at(5), at(25), at(45)}, colors, FTransform::Identity));
    places(*models, TEXT("moved"), {1, 2, 3});
    TestTrue(TEXT("Places are given once"), models->Update({at(6), at(26), at(46)}, colors, FTransform::Identity));
    places(*models, TEXT("without places"), {6, 26, 46});
    // The effect moved on: the places of the frame before are in the primitive's frame of now.
    const auto away = FTransform(FVector(100, 0, 0));
    models->Before = {at(1), at(2), at(3)};
    TestTrue(TEXT("The primitive moves"), models->Update({at(5), at(25), at(45)}, colors, away));
    places(*models, TEXT("the primitive moved"), {1, 2, 3}, away);
    models->Before = {at(1), at(2), at(3)};
    TestTrue(TEXT("The second is mirrored"), models->Update({at(5), at(25, true), at(45)}, colors, FTransform::Identity));
    places(*models, TEXT("one went to the mirrored primitive"), {1, 3});
    TestTrue(TEXT("The way back"), models->Update({at(5), at(25), at(45)}, colors, FTransform::Identity));
    // A frame in which nothing is written: they stand still.
    models->Before = {at(1), at(2), at(3)};
    TestTrue(TEXT("The last movement"), models->Update({at(5), at(25), at(45)}, colors, FTransform::Identity));
    world->SendAllEndOfFrameUpdates();
    places(*models, TEXT("the end of the same frame"), {1, 2, 3});
    ++GFrameCounter;
    world->SendAllEndOfFrameUpdates();
    places(*models, TEXT("the end of the next frame"), {5, 25, 45});
    models->Remove();
    return !HasAnyErrors();
}
#endif
