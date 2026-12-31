#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestCapture.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaCpuSpriteBatches.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"

// #394 (docs/design/draw-batching.md): the models of CPU particles of many effects share one draw, and the picture stays as it was with a
// draw for each effect (libera.Render.BatchDraws 0): to the last bit with an Engine Material. A batch keeps its particles around one
// origin, so a position is rounded once more, and a texture on the model is then read a hair beside: a few pixels may be one step of 255
// away, and more where moving the camera by a hair does the same. With all effects in one place nothing is moved, and there too no bit may
// differ. Eight effects overlap in the picture, one is hidden, and a floor in the sun would show a shadow (models of particles cast none). Each case is compared from four places while the camera moves. The packages are beside
// the -LiberaDrawOrderFixtures=<dir> folder: fountains of turned, stretched cubes, with an Engine Material (one, two, a translucent one)
// and with a Procedural Material (opaque and alpha, unsorted and sorted by depth). Needs a real RHI.
namespace LiberaModelBatch
{
enum class EMaterials { Package, One, Two, Translucent };
struct FCase
{
    const TCHAR* Name;
    const TCHAR* File; // comparison/engine-fountain-cubes[-File].lfxp
    EMaterials Materials;
    int32 Batches; // for the seven effects in view
    bool bOnePlace = false; // every effect at one origin: the batch moves no particle to another origin
};
constexpr int32 kLbEffects = 8, kLbSize = 256;

UMaterial* MakeMaterial(UObject* outer, bool lit, bool translucent)
{
    auto* material = NewObject<UMaterial>(outer, NAME_None, RF_Transient);
    material->SetShadingModel(lit ? MSM_DefaultLit : MSM_Unlit);
    material->BlendMode = translucent ? BLEND_Translucent : BLEND_Opaque;
    auto* color = NewObject<UMaterialExpressionPerInstanceCustomData3Vector>(material);
    color->DataIndex = 0;
    material->GetExpressionCollection().AddExpression(color);
    // The package sets it, so each effect has an instance of the material.
    auto* wired = NewObject<UMaterialExpressionVectorParameter>(material);
    wired->ParameterName = TEXT("Color");
    material->GetExpressionCollection().AddExpression(wired);
    if (lit) material->GetEditorOnlyData()->BaseColor.Connect(0, color);
    else material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
    if (translucent) material->GetEditorOnlyData()->Opacity.Constant = 0.4f;
    if (translucent) material->GetEditorOnlyData()->Opacity.UseConstant = true;
    material->PostEditChange();
    material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    return material;
}

bool Run(FAutomationTestBase& test, const FString& root, const FCase& item)
{
    const auto name = FString(item.Name);
    TArray<uint8> bytes;
    if (!test.TestTrue(*(name + TEXT(": read the package")), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(root, FString(TEXT("comparison/engine-fountain-cubes")) + (*item.File ? TEXT("-") : TEXT("")) + item.File + TEXT(".lfxp"))))) return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(*(name + TEXT(": accept the package")), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto* cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    UMaterial* materials[2]{};
    if (item.Materials != EMaterials::Package)
    {
        materials[0] = MakeMaterial(package, true, item.Materials == EMaterials::Translucent);
        materials[1] = item.Materials == EMaterials::Two ? MakeMaterial(package, false, false) : materials[0];
    }
    auto* batching = IConsoleManager::Get().FindConsoleVariable(TEXT("libera.Render.BatchDraws"));
    if (!test.TestNotNull(TEXT("libera.Render.BatchDraws"), batching)) return false;
    const auto previous = batching->GetInt();
    ON_SCOPE_EXIT { batching->Set(previous, ECVF_SetByCode); };

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!test.TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* stage = world->SpawnActor<AActor>();
    auto* stageRoot = NewObject<USceneComponent>(stage);
    stage->SetRootComponent(stageRoot);
    stageRoot->RegisterComponent();
    auto* floor = NewObject<UStaticMeshComponent>(stage);
    floor->SetStaticMesh(cube);
    floor->SetWorldScale3D(FVector(20, 20, 0.1));
    floor->SetWorldLocation(FVector(0, 0, -150));
    floor->RegisterComponent();
    auto* sun = NewObject<UDirectionalLightComponent>(stage);
    sun->SetMobility(EComponentMobility::Movable);
    sun->SetWorldRotation(FRotator(-60, 30, 0));
    sun->SetIntensity(3);
    sun->RegisterComponent();

    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    const float dilations[kLbEffects]{1, 0.25f, 2, 0.5f, 1.5f, 1, 0.75f, 1.25f};
    TArray<ULiberaSpawnableComponent*> effects;
    for (auto index = 0; index < kLbEffects; ++index)
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* effectRoot = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(effectRoot);
        effectRoot->RegisterComponent();
        // Two rows; neighbours overlap in the picture. Turned and scaled owners.
        const auto back = index >= 4;
        if (!item.bOnePlace) actor->SetActorLocation(FVector(back ? 170.0 : 0.0, (index % 4 - 1.5) * 90.0 + (back ? 30.0 : 0.0), back ? 40.0 : -20.0));
        actor->SetActorRotation(FRotator(15.0 * index, 35.0 * index, 0));
        actor->SetActorScale3D(FVector(0.6 + 0.1 * index));
        actor->CustomTimeDilation = dilations[index];
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectCameraOverride = camera;
        if (materials[index % 2]) effect->AssetBindings.Add({TEXT("builtin:unlit-color"), materials[index % 2]});
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!test.TestEqual(*FString::Printf(TEXT("%s: play %d: %s"), *name, index, *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok))
            return false;
        effects.Add(effect);
    }
    ON_SCOPE_EXIT { for (auto* effect : effects) effect->Stop(); };
    effects[5]->GetOwner()->SetActorHiddenInGame(true);

    auto* capture = world->SpawnActor<ASceneCapture2D>();
    auto* view = capture->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(kLbSize, kLbSize, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->FOVAngle = 50;
    view->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    for (auto* flag : {TEXT("TemporalAA"), TEXT("AntiAliasing"), TEXT("Fog"), TEXT("Atmosphere"), TEXT("GlobalIllumination"),
             TEXT("AmbientOcclusion"), TEXT("ScreenSpaceReflections"), TEXT("LumenGlobalIllumination"), TEXT("LumenReflections")})
        if (const auto index = FEngineShowFlags::FindIndexByName(flag); index != INDEX_NONE) view->ShowFlags.SetSingleFlag(index, false);

    const auto frames = [&](int32 count, bool frozen)
    {
        for (auto index = 0; index < count; ++index)
        {
            if (!frozen) world->TimeSeconds += 1.0 / 60;
            for (auto* effect : effects)
            {
                effect->TickComponent(frozen ? 0.0f : effect->GetOwner()->CustomTimeDilation / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                effect->UpdateOwnerPresentation();
            }
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, frozen ? 0.0f : 1.0f / 60);
            world->SendAllEndOfFrameUpdates();
            FlushRenderingCommands();
            view->CaptureScene();
            FlushRenderingCommands();
        }
    };
    const auto look = [&](int32 place)
    {
        const FVector eyes[]{{-700, 0, 60}, {-600, 260, 200}, {-350, -420, 320}, {500, 350, 150}};
        const auto eye = eyes[place];
        const auto turn = (FVector(80, 0, -10) - eye).Rotation();
        camera->SetWorldLocationAndRotation(eye, turn);
        capture->SetActorLocationAndRotation(eye, turn);
    };
    const auto read = [&](TArray<FFloat16Color>& pixels)
    {
        return target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) && pixels.Num() == kLbSize * kLbSize;
    };

    batching->Set(1, ECVF_SetByCode);
    look(0);
    frames(45, false);
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    for (auto place = 0; place < 4; ++place)
    {
        const auto where = FString::Printf(TEXT("%s, camera %d"), *name, place);
        // New draws are measured some frames later, and their order comes from their bounds: hence six frames each.
        TArray<FFloat16Color> on, off, empty;
        look(place);
        batching->Set(1, ECVF_SetByCode);
        frames(5, false); // the effects go on while the camera moves
        frames(6, true);
        auto batches = 0, members = 0;
        LiberaCpuSpriteBatches::Stats(world, batches, members);
        test.TestEqual(*(where + TEXT(": batches")), batches, item.Batches);
        test.TestEqual(*(where + TEXT(": every effect in view is in a batch")), members, item.Batches ? kLbEffects - 1 : 0);
        if (!test.TestTrue(*(where + TEXT(": read the picture with batches")), read(on))) return false;
        batching->Set(0, ECVF_SetByCode);
        frames(6, true);
        LiberaCpuSpriteBatches::Stats(world, batches, members);
        test.TestEqual(*(where + TEXT(": switched off, no batch draws")), batches, 0);
        if (!test.TestTrue(*(where + TEXT(": read the picture with separate draws")), read(off))) return false;
        for (auto* effect : effects) effect->GetOwner()->SetActorHiddenInGame(true);
        frames(2, true);
        if (!test.TestTrue(*(where + TEXT(": read the picture without effects")), read(empty))) return false;
        for (auto index = 0; index < kLbEffects; ++index)
        {
            effects[index]->GetOwner()->SetActorHiddenInGame(index == 5);
        }
        auto drawn = 0, different = 0;
        auto worst = 0.0f;
        TArray<int32> away; // more than one step of 255 away
        const auto steps = [](const FFloat16Color& left, const FFloat16Color& right)
        {
            const auto a = FLinearColor(left).ToFColor(true), b = FLinearColor(right).ToFColor(true);
            return FMath::Max3(FMath::Abs(a.R - b.R), FMath::Abs(a.G - b.G), FMath::Abs(a.B - b.B));
        };
        const auto distance = [](const FFloat16Color& left, const FFloat16Color& right)
        {
            const auto a = FLinearColor(left), b = FLinearColor(right);
            return FMath::Max3(FMath::Abs(a.R - b.R), FMath::Abs(a.G - b.G), FMath::Abs(a.B - b.B));
        };
        for (auto index = 0; index < on.Num(); ++index)
        {
            if (distance(off[index], empty[index]) > 0.01f) ++drawn;
            const auto wrong = distance(on[index], off[index]);
            worst = FMath::Max(worst, wrong);
            if (wrong > 0) ++different;
            if (steps(on[index], off[index]) > 1) away.Add(index);
        }
        test.AddInfo(FString::Printf(TEXT("%s: the effects draw %d pixels, %d differ (worst %.5f), %d of them by more than one step of 255"), *where, drawn, different, worst, away.Num()));
        test.TestTrue(*(where + TEXT(": the effects are drawn")), drawn > 200);
        const auto moved = item.Materials == EMaterials::Package && item.Batches && !item.bOnePlace;
        test.TestTrue(*(where + TEXT(": pixels that differ")), different <= (moved ? drawn / 50 : 0));
        // A batch rounds a position once more. On a face that is seen almost from its edge, the texture jumps with the last bit of a corner,
        // so there a pixel may be farther away, but no farther than the separate draws are from themselves when the camera moves by about a
        // micrometre.
        if (moved)
        {
            for (auto axis = 0; axis < 3 && !away.IsEmpty(); ++axis)
            {
                auto by = FVector::ZeroVector;
                by[axis] = 1.2e-4;
                capture->SetActorLocation(capture->GetActorLocation() + by);
                frames(3, true);
                TArray<FFloat16Color> nudged;
                if (!test.TestTrue(*(where + TEXT(": read the picture of the moved camera")), read(nudged))) return false;
                away.RemoveAll([&](int32 index) { return steps(on[index], off[index]) <= steps(nudged[index], off[index]); });
                look(place);
            }
        }
        for (const auto index : away)
            test.AddError(FString::Printf(TEXT("%s: the pixel %d, %d is %d steps of 255 away"), *where, index % kLbSize, index / kLbSize, steps(on[index], off[index])));
        LiberaTestCapture::Save(FString::Printf(TEXT("%s-%d-batches"), item.Name, place), target, on);
        LiberaTestCapture::Save(FString::Printf(TEXT("%s-%d-separate"), item.Name, place), target, off);
    }
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaModelBatchPixelTest, "Libera.Runtime.ModelBatching",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaModelBatchPixelTest::RunTest(const FString&)
{
    using namespace LiberaModelBatch;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("Pixels need a real RHI."));
    const FCase cases[]{
        {TEXT("one material"), TEXT("engine"), EMaterials::One, 1},
        {TEXT("two materials"), TEXT("engine"), EMaterials::Two, 2},
        {TEXT("translucent"), TEXT("engine"), EMaterials::Translucent, 1},
        {TEXT("opaque"), TEXT("opaque"), EMaterials::Package, 1},
        {TEXT("opaque sorted"), TEXT("opaque-sorted"), EMaterials::Package, 1},
        {TEXT("opaque in one place"), TEXT("opaque"), EMaterials::Package, 1, true},
        {TEXT("alpha"), TEXT(""), EMaterials::Package, 1},
        {TEXT("alpha sorted"), TEXT("sorted"), EMaterials::Package, 0},
    };
    for (const auto& item : cases) Run(*this, FPaths::Combine(directory, TEXT("..")), item);
    return !HasAnyErrors();
}
#endif
