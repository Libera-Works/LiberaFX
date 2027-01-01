// #300 (docs/design/shared-materials.md, section 4): named material parameters in pixels. Every fixture of
// -LiberaMaterialParameterFixtures=<regen output>/material-parameters (Tests/MaterialParameterFixtures.cs) plays as four effects
// of one template at different places, with test materials made of Libera Parameter nodes: each particle must show its own
// values (Glow from its place, ParticleTime from its age), Rim and Heat their defaults, the effects one material and as few
// draws as the same effects without parameters. The plain fixtures must need no more custom data and no dispatch more than before.
// The project's shader file is the fixtures' studio.ush, put into <Project>/LiberaFx/Shaders for the test.
#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Async/Async.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Gpu/LiberaGpuCpuSprites.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "MaterialExpressionLiberaParameter.h"
#include "LiberaProjectShaders.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaMaterialParameterScene.h"
#include "LiberaTestCapture.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionTruncateLWC.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaCpuSpriteBatches.h"
#include "LiberaMaterialParameterList.h"
#include "Render/LiberaSharedMaterials.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "ShaderCore.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"
#include "UObject/Package.h"

#if WITH_EDITOR
namespace LiberaMaterialParameterPixels
{
constexpr TCHAR kLbMaterial[] = TEXT("/Game/LiberaTests/M_Parameters");
constexpr int32 kLbEffects = 4, kLbSize = 256;

// What a test material shows as its emissive colour.
enum class EShow { Glow, Defaults, Heat, Time, GlowInVertexStage, Flipbook, ParticleColor, ParticleValues };
const TCHAR* const kLbShown[]{TEXT("glow"), TEXT("defaults"), TEXT("heat"), TEXT("time"), TEXT("custom node"), TEXT("flipbook defaults"),
    TEXT("particle color"), TEXT("particle values")};

UMaterialExpressionLiberaParameter* AddNode(UMaterial* material, const TCHAR* name)
{
    auto* node = NewObject<UMaterialExpressionLiberaParameter>(material);
    node->Parameter = name;
    material->GetExpressionCollection().AddExpression(node);
    return node;
}

// Three scalar outputs (1-4 = X-W) as the emissive colour.
void ShowScalars(UMaterial* material, UMaterialExpression* a, int32 x, UMaterialExpression* b, int32 y, UMaterialExpression* c, int32 z)
{
    auto* two = NewObject<UMaterialExpressionAppendVector>(material);
    two->A.Connect(x, a);
    two->B.Connect(y, b);
    material->GetExpressionCollection().AddExpression(two);
    auto* three = NewObject<UMaterialExpressionAppendVector>(material);
    three->A.Connect(0, two);
    three->B.Connect(z, c);
    material->GetExpressionCollection().AddExpression(three);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, three);
}

UMaterial* NewMaterial()
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
    return material;
}

UMaterial* Material(EShow show)
{
    auto* material = NewMaterial();
    if (show == EShow::Glow)
    {
        // The float4 output.
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, AddNode(material, TEXT("studio.params/Glow")));
    }
    else if (show == EShow::Defaults)
    {
        auto* rim = AddNode(material, TEXT("studio.params/Rim"));
        ShowScalars(material, rim, 1, rim, 2, AddNode(material, TEXT("studio.params/Glow")), 4);
    }
    else if (show == EShow::Heat)
    {
        auto* heat = AddNode(material, TEXT("studio.params/Heat"));
        ShowScalars(material, heat, 1, heat, 2, heat, 3);
    }
    else if (show == EShow::Time)
    {
        auto* time = AddNode(material, TEXT("libera.params/ParticleTime"));
        ShowScalars(material, time, 2, time, 2, time, 2);
    }
    else if (show == EShow::Flipbook)
    {
        // Only a sprite has them; on a model each is its default, and these lanes are 1 there.
        ShowScalars(material, AddNode(material, TEXT("libera.params/FlipbookCurrent")), 4,
            AddNode(material, TEXT("libera.params/FlipbookNext")), 3, AddNode(material, TEXT("libera.params/FlipbookTime")), 3);
    }
    else
    {
        // A Custom node that includes the project's file and reads a parameter by its name; its input is a Libera Parameter.
        auto* custom = NewObject<UMaterialExpressionCustom>(material);
        custom->IncludeFilePaths.Add(TEXT("/LiberaProject/studio.ush"));
        custom->OutputType = CMOT_Float3;
        custom->Code = TEXT("return Glow.xyz + 0 * LIBERA_DEFAULT_studio_Rim.xyz + (LIBERA_CHANNEL_studio_Rim - 40);");
        custom->Inputs[0].InputName = TEXT("Glow");
        custom->Inputs[0].Input.Connect(0, AddNode(material, TEXT("studio.params/Glow")));
        material->GetExpressionCollection().AddExpression(custom);
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, custom);
        // And the vertex stage: the offset is zero only when the value arrives there (Rim.xyz is its default, (0.5, 1, 0)).
        auto* offset = NewObject<UMaterialExpressionCustom>(material);
        offset->IncludeFilePaths.Add(TEXT("/LiberaProject/studio.ush"));
        offset->OutputType = CMOT_Float3;
        offset->Code = TEXT("return (Rim.xyz - LIBERA_DEFAULT_studio_Rim.xyz) * 100000;");
        offset->Inputs[0].InputName = TEXT("Rim");
        offset->Inputs[0].Input.Connect(0, AddNode(material, TEXT("studio.params/Rim")));
        material->GetExpressionCollection().AddExpression(offset);
        material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, offset);
    }
    material->PostEditChange();
    return material;
}

// Not among them: the rows of particle values that a GPU ribbon writes for its material (FLiberaGpuEffectRuntime::GetTopologyValues), four full floats.
int32 ProceduralTextures()
{
    auto count = 0;
    for (TObjectIterator<UTextureRenderTarget2D> texture; texture; ++texture)
        count += texture->GetOuter() == GetTransientPackage() && texture->OverrideFormat != PF_A32B32G32R32F;
    return count;
}

// Four effects of one package at different places, seen from the front after 2.75 s (three particles each). Host units are
// the default Unreal basis; the camera looks along +X at the effects' plane.
const FVector kLbPlaces[kLbEffects]{{0, -300, 0}, {0, -100, 40}, {0, 120, -30}, {0, 310, 20}};
constexpr double kLbDistance = 1600, kLbCentreHeight = 150;

// #375: the place of the world-* packages' marker over its effect, (-0.5, 3.5, 1.5) m in effect axes (MaterialParameterFixtures.cs).
const FVector kLbWorldMarker{150, -50, 350};

// Green where the engine's own world position plus World Offset, and plus World Direction (metres, its length stays), are both at a
// marker, else red. bent: World Offset also moves the vertices.
UMaterial* WorldPortMaterial(bool bent)
{
    auto* material = NewMaterial();
    auto* position = NewObject<UMaterialExpressionWorldPosition>(material);
    position->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
    material->GetExpressionCollection().AddExpression(position);
    auto* world = NewObject<UMaterialExpressionTruncateLWC>(material); // the test's places are near the world's origin
    world->Input.Connect(0, position);
    material->GetExpressionCollection().AddExpression(world);
    auto* offset = AddNode(material, TEXT("libera.params/WorldOffset"));
    auto* color = NewObject<UMaterialExpressionCustom>(material);
    color->OutputType = CMOT_Float3;
    color->Code = TEXT("float a = 1e9, b = 1e9;\n");
    for (const auto& place : kLbPlaces)
    {
        const auto marker = place + kLbWorldMarker;
        color->Code += FString::Printf(TEXT("a = min(a, distance(World.xyz + Offset.xyz, float3(%f, %f, %f))); b = min(b, distance(World.xyz + Direction.xyz * 100, float3(%f, %f, %f)));\n"),
            marker.X, marker.Y, marker.Z, marker.X, marker.Y, marker.Z);
    }
    color->Code += TEXT("return max(a, b) < 50 ? float3(0, 1, 0) : float3(1, 0, 0);"); // a cube of 50 cm, corner to centre: 43
    color->Inputs.SetNum(3);
    color->Inputs[0].InputName = TEXT("World");
    color->Inputs[0].Input.Connect(0, world);
    color->Inputs[1].InputName = TEXT("Offset");
    color->Inputs[1].Input.Connect(0, offset);
    color->Inputs[2].InputName = TEXT("Direction");
    color->Inputs[2].Input.Connect(0, AddNode(material, TEXT("libera.params/WorldDirection")));
    material->GetExpressionCollection().AddExpression(color);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
    if (bent)
    {
        auto* moved = NewObject<UMaterialExpressionCustom>(material);
        moved->OutputType = CMOT_Float3;
        moved->Code = TEXT("return Offset.xyz;");
        moved->Inputs[0].InputName = TEXT("Offset");
        moved->Inputs[0].Input.Connect(0, offset);
        material->GetExpressionCollection().AddExpression(moved);
        material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, moved);
    }
    material->PostEditChange();
    return material;
}

// The picture all three engines draw (Tools/engine-capture-pairs.json, "world-ports"): the vertices moved half the way, a quarter by
// each port, in the colour of World Direction in effect axes.
UMaterial* WorldPairMaterial()
{
    auto* material = NewMaterial();
    auto* offset = AddNode(material, TEXT("libera.params/WorldOffset"));
    auto* direction = AddNode(material, TEXT("libera.params/WorldDirection"));
    const auto custom = [&](const TCHAR* code)
    {
        auto* node = NewObject<UMaterialExpressionCustom>(material);
        node->OutputType = CMOT_Float3;
        node->Code = code;
        node->Inputs.SetNum(2);
        node->Inputs[0].InputName = TEXT("Offset");
        node->Inputs[0].Input.Connect(0, offset);
        node->Inputs[1].InputName = TEXT("Direction");
        node->Inputs[1].Input.Connect(0, direction);
        material->GetExpressionCollection().AddExpression(node);
        return node;
    };
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, custom(TEXT("return 0.5 + Direction.yzx / 8;")));
    material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, custom(TEXT("return (Offset.xyz + Direction.xyz * 100) * 0.25;")));
    material->PostEditChange();
    return material;
}

// U and V as red and green.
UMaterial* UvMaterial()
{
    auto* material = NewMaterial();
    auto* place = NewObject<UMaterialExpressionTextureCoordinate>(material);
    material->GetExpressionCollection().AddExpression(place);
    auto* color = NewObject<UMaterialExpressionCustom>(material);
    color->OutputType = CMOT_Float3;
    color->Code = TEXT("return float3(Place, 1);");
    color->Inputs[0].InputName = TEXT("Place");
    color->Inputs[0].Input.Connect(0, place);
    material->GetExpressionCollection().AddExpression(color);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
    material->PostEditChange();
    return material;
}

bool Show(FAutomationTestBase& test, const FString& path, UMaterialInterface* material, const TCHAR* name, FShown& shown,
    TFunction<void(UWorld*)> stage, int32 frames, bool ownOrigin, const FPose& pose)
{
    auto bytes = TArray<uint8>{};
    auto package = TStrongObjectPtr<ULiberaSpawnableAsset>(NewObject<ULiberaSpawnableAsset>());
    if (!test.TestTrue(*(TEXT("Read ") + path), FFileHelper::LoadFileToArray(bytes, *path)) ||
        !test.TestEqual(*(TEXT("Accept ") + path), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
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
    const auto size = pose.bPair ? 512 : kLbSize;
    const auto eye = pose.bPair ? FVector(-2000, 0, 300) : pose.bMarkerOnly ? FVector(-kLbDistance, kLbPlaces[1].Y + kLbWorldMarker.Y, kLbPlaces[1].Z + kLbWorldMarker.Z)
        : FVector(-kLbDistance, 0, kLbCentreHeight);
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(eye, FRotator::ZeroRotator);
    if (stage) stage(world);
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    const auto materialsBefore = LiberaSharedMaterials::Live().Num();
    const auto texturesBefore = ProceduralTextures();
    const auto dispatchesBefore = LiberaGpuInstanceParameterDispatches();
    auto effects = TArray<ULiberaEffectComponent*>{};
    ON_SCOPE_EXIT { for (auto* effect : effects) effect->Stop(); FlushRenderingCommands(); };
    for (auto index = 0; index < kLbEffects; ++index)
    {
        const auto place = pose.bPair ? FVector(0, index * 200 - 300, 0) : kLbPlaces[index];
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorTransform(FTransform(pose.bPair && !pose.Texture && !pose.bUpright ? FQuat(0.1, 0.2, 0.3, 0.92736185).GetNormalized() : pose.Turn.Quaternion(), place,
            FVector(1, pose.bMirrored ? -1 : 1, 1) * pose.Scale));
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package.Get();
        // Inside an effect positions are relative to its instance origin (#144), its place by default. Here it is the
        // world's, so Glow tells the places apart (ownOrigin: its place, as in a game).
        if (!ownOrigin) effect->SetEffectOrigin(FVector::ZeroVector);
        effect->EffectCameraOverride = camera;
        effect->AssetBindings.Add({kLbMaterial, material});
        if (pose.Model) effect->AssetBindings.Add({TEXT("/Game/LiberaTests/SM_TwoSlots"), pose.Model});
        if (pose.Cube) effect->AssetBindings.Add({TEXT("/Engine/BasicShapes/Cube.Cube"), pose.Cube});
        if (pose.Texture) effect->AssetBindings.Add({TEXT("/Game/LiberaTests/T_Blue"), pose.Texture});
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        effects.Add(effect);
        const auto played = effect->Play();
        if (!test.TestEqual(*FString::Printf(TEXT("%s plays: %s"), name, *effect->LastError), played, ELiberaRuntimeResult::Ok)) return false;
    }
    shown.Materials = LiberaSharedMaterials::Live().Num() - materialsBefore;
    auto* capture = world->SpawnActor<ASceneCapture2D>(eye, FRotator::ZeroRotator);
    auto* view = capture->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(size, size, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->FOVAngle = 30;
    view->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    view->ShowFlags.SetTemporalAA(false);
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    if (stage)
    {
        // Neighbours in a column (cubes of one metre, one metre apart) do not overlap without perspective.
        view->ProjectionType = ECameraProjectionMode::Orthographic;
        view->OrthoWidth = 860;
    }
    if (pose.bMarkerOnly)
    {
        view->ProjectionType = ECameraProjectionMode::Orthographic;
        view->OrthoWidth = 180;
    }
    if (pose.bPair)
    {
        view->ProjectionType = ECameraProjectionMode::Orthographic;
        view->OrthoWidth = 800;
    }
    const auto step = [&](float seconds)
    {
        world->TimeSeconds += seconds;
        for (auto* effect : effects)
        {
            effect->TickComponent(seconds, LEVELTICK_All, &effect->PrimaryComponentTick);
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, seconds);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
    };
    for (auto frame = 0; frame < frames; ++frame)
    {
        step(1.0f / 60);
        if (frame % 20 == 0) view->CaptureScene();
    }
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    FAssetCompilingManager::Get().FinishAllCompilation();
    for (auto frame = 0; frame < 3; ++frame)
    {
        step(0);
        view->CaptureScene();
        FlushRenderingCommands();
    }
    shown.Textures = ProceduralTextures() - texturesBefore;
    shown.ParameterDispatches = LiberaGpuInstanceParameterDispatches() - dispatchesBefore;
    shown.HostToEffect = effects[0]->GetPlay()->EffectToHostMatrix().Inverse();
    test.TestTrue(*FString::Printf(TEXT("%s: the origin the effects started at"), name),
        effects[1]->GetPlay()->EffectOriginHost().Equals(!ownOrigin ? FVector::ZeroVector : pose.bPair ? FVector(0, -100, 0) : kLbPlaces[1], 0.01));
    LiberaCpuSpriteBatches::Stats(world, shown.Batches, shown.Members);
    for (auto* effect : effects)
    {
        auto primitives = TArray<FLiberaNativePrimitiveSortInfo>{};
        effect->GetNativePrimitiveSortInfo(primitives);
        // A particle ribbon's effect has a Sprite card of size zero too.
        const auto ribbon = FString(name).StartsWith(TEXT("ribbon")) && (FString(name).Contains(TEXT("chain")) || FString(name).Contains(TEXT("trail")) || FString(name).Contains(TEXT("pu-path")) || FString(name).Contains(TEXT("pu-net")));
        if (!stage) test.TestEqual(*FString::Printf(TEXT("%s: primitives that draw an effect"), name), primitives.Num(), ribbon ? 2 : 1);
        for (const auto& primitive : primitives) shown.CustomDataFloats = FMath::Max(shown.CustomDataFloats, primitive.CustomDataFloats);
    }
    const auto read = target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(shown.Pixels) &&
        shown.Pixels.Num() == size * size;
    LiberaTestCapture::Save(name, target, shown.Pixels);
    return test.TestTrue(*FString::Printf(TEXT("%s: pixels read"), name), read);
}

// Every lit pixel against what its particle must show. Its x is its effect's; its height is the pixel's within half its size
// (half: metres, a sprite is 0.4 m and the model a 1 m cube).
void CheckPixels(FAutomationTestBase& test, const FShown& shown, EShow show, double half, const TCHAR* name)
{
    auto lit = 0, wrong = 0;
    auto first = FString{};
    auto distinct = TSet<FIntVector>{};
    const auto extent = kLbDistance * FMath::Tan(FMath::DegreesToRadians(15.0));
    for (auto index = 0; index < shown.Pixels.Num(); ++index)
    {
        const auto& pixel = shown.Pixels[index];
        const auto value = FVector(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat());
        if (value.X + value.Y + value.Z < 0.02) continue;
        ++lit;
        const auto right = ((index % kLbSize + 0.5) / kLbSize * 2 - 1) * extent;
        const auto up = (1 - (index / kLbSize + 0.5) / kLbSize * 2) * extent;
        const auto effect = shown.HostToEffect.TransformPosition(FVector(0, right, kLbCentreHeight + up));
        // The plane the particle is drawn on: its effect. Their columns are at least 1.9 m apart.
        auto place = kLbPlaces[0];
        for (const auto& candidate : kLbPlaces)
            if (FMath::Abs(candidate.Y - right) < FMath::Abs(place.Y - right)) place = candidate;
        auto expected = FVector::ZeroVector, tolerance = FVector(0.01);
        switch (show)
        {
        case EShow::Glow:
        case EShow::GlowInVertexStage:
            expected = FVector(shown.HostToEffect.TransformPosition(place).X / 8 + 0.5, effect.Y / 8, 0);
            tolerance = FVector(0.004, half / 8 + 0.02, 0.004);
            break;
        case EShow::Defaults: expected = FVector(0.5, 1, 0.75); break;
        case EShow::Flipbook:
        case EShow::ParticleColor: expected = FVector(1, 1, 1); break;
        case EShow::ParticleValues:
            // (normalized age, random, Custom 0): the random value is its particle's own, so any from 0 to 1 is accepted here.
            expected = FVector((effect.Y - shown.HostToEffect.TransformPosition(place).Y) / 4, FMath::Clamp(value.Y, 0.0, 1.0), 0.5);
            tolerance = FVector(half / 4 + 0.03, 0.001, 0.004);
            break;
        case EShow::Heat: expected = FVector(0.25, 0.5, 0.75); break;
        case EShow::Time:
            // Rises at 1 m/s and lives 4 s: age / lifetime is the height over the effect / 4.
            expected = FVector((effect.Y - shown.HostToEffect.TransformPosition(place).Y) / 4);
            tolerance = FVector(half / 4 + 0.03);
            break;
        }
        distinct.Add({FMath::RoundToInt32(value.X * 100), FMath::RoundToInt32(value.Y * 100), FMath::RoundToInt32(value.Z * 100)});
        const auto off = (value - expected).GetAbs();
        if (off.X <= tolerance.X && off.Y <= tolerance.Y && off.Z <= tolerance.Z) continue;
        if (wrong++ == 0)
            first = FString::Printf(TEXT("pixel %d, %d shows %s, expected %s"), index % kLbSize, index / kLbSize, *value.ToString(), *expected.ToString());
    }
    test.AddInfo(FString::Printf(TEXT("%s: %d lit pixels, %d wrong, %d different values"), name, lit, wrong, distinct.Num()));
    test.TestTrue(*FString::Printf(TEXT("%s: the particles are drawn (%d pixels)"), name, lit),
        lit > (FString(name).Contains(TEXT("metaball")) ? 150 : 300)); // a metaball is one small shape per effect
    test.TestEqual(*FString::Printf(TEXT("%s: every pixel shows its particle's values (%s)"), name, *first), wrong, 0);
    if (show == EShow::ParticleValues)
    {
        auto randoms = TSet<int32>{};
        for (const auto& value : distinct) randoms.Add(value.Y);
        test.TestTrue(*FString::Printf(TEXT("%s: each particle has its own random value (%d)"), name, randoms.Num()), randoms.Num() >= 2);
    }
    if (show == EShow::Glow || show == EShow::GlowInVertexStage)
        test.TestTrue(*FString::Printf(TEXT("%s: %d particles show values of their own"), name, distinct.Num()), distinct.Num() >= kLbEffects * 2);
}

// #342: how a surface is drawn. An unlit material with this blend.
TStrongObjectPtr<UMaterial> Surface(EBlendMode blend, const FLinearColor& color, bool twoSided, bool holes = false, bool closed = false)
{
    auto* material = NewMaterial();
    material->BlendMode = blend;
    material->TwoSided = twoSided;
    // White where a one-sided material shows the inside of a closed shape: its normal points away from the camera.
    auto* emissive = NewObject<UMaterialExpressionCustom>(material);
    emissive->OutputType = CMOT_Float3;
    emissive->Code = FString::Printf(TEXT("%sreturn float3(%f, %f, %f);"),
        twoSided || !closed ? TEXT("") : TEXT("if (dot(Parameters.TangentToWorld[2], Parameters.CameraVector) < -0.01) return 1; "), color.R, color.G, color.B);
    emissive->Inputs.Reset();
    material->GetExpressionCollection().AddExpression(emissive);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, emissive);
    if (blend == BLEND_Translucent)
    {
        auto* opacity = NewObject<UMaterialExpressionConstant>(material);
        opacity->R = 0.5f;
        material->GetExpressionCollection().AddExpression(opacity);
        material->GetEditorOnlyData()->Opacity.Connect(0, opacity);
    }
    if (holes)
    {
        auto* mask = NewObject<UMaterialExpressionCustom>(material);
        mask->OutputType = CMOT_Float1;
        mask->Code = TEXT("return frac(Parameters.SvPosition.x / 16) < 0.5 ? 0 : 1;");
        mask->Inputs.Reset();
        material->GetExpressionCollection().AddExpression(mask);
        material->GetEditorOnlyData()->OpacityMask.Connect(0, mask);
    }
    material->PostEditChange();
    return TStrongObjectPtr<UMaterial>(material);
}

void AddPlane(UWorld* world, double x, UMaterialInterface* material, int32 priority)
{
    auto* actor = world->SpawnActor<AActor>();
    auto* plane = NewObject<UStaticMeshComponent>(actor);
    actor->SetRootComponent(plane);
    plane->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
    plane->SetMaterial(0, material);
    plane->SetTranslucentSortPriority(priority);
    plane->SetCastShadow(false);
    plane->RegisterComponent();
    plane->SetWorldLocationAndRotation(FVector(x, 0, kLbCentreHeight), FRotator(90, 0, 0));
    plane->SetWorldScale3D(FVector(40));
}

bool Fixtures(FAutomationTestBase& test, FString& directory)
{
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMaterialParameterFixtures="), directory))
        return !LiberaTestSkip::MissingArgument(test, TEXT("LiberaMaterialParameterFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
        return !LiberaTestSkip::Skip(test, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"));
    return true;
}

// The errors of a material whose one node names this parameter.
FString CompileErrors(const TCHAR* parameter)
{
    auto* material = NewMaterial();
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, AddNode(material, parameter));
    material->PostEditChange();
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    const auto* resource = material->GetMaterialResource(GMaxRHIShaderPlatform);
    return resource ? FString::Join(resource->GetCompileErrors(), TEXT("\n")) : FString(TEXT("no resource"));
}

ELiberaRuntimeResult PlayOnce(const FString& path, FString& error)
{
    auto bytes = TArray<uint8>{};
    auto package = TStrongObjectPtr<ULiberaSpawnableAsset>(NewObject<ULiberaSpawnableAsset>());
    FFileHelper::LoadFileToArray(bytes, *path);
    package->SetPackageBytes(bytes);
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    auto* effect = NewObject<ULiberaEffectComponent>(world->SpawnActor<AActor>());
    effect->bAutoPlay = false;
    effect->Package = package.Get();
    effect->AssetBindings.Add({kLbMaterial, NewMaterial()});
    effect->RegisterComponent();
    const auto result = effect->Play();
    error = effect->LastError;
    effect->Stop();
    FlushRenderingCommands();
    LiberaTestWorld::Destroy(world);
    GEngine->DestroyWorldContext(world);
    return result;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMaterialParameterPixelTest, "Libera.Render.MaterialParameters.Pixels",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaMaterialParameterPixelTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const FProjectFile project(directory);
    constexpr EShow all[]{EShow::Glow, EShow::Defaults, EShow::Heat, EShow::Time, EShow::GlowInVertexStage};
    auto materials = TArray<TStrongObjectPtr<UMaterial>>{};
    for (const auto show : all) materials.Emplace(Material(show));
    materials.Emplace(Material(EShow::Flipbook));
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    for (auto index = 0; index < materials.Num(); ++index)
        TestEqual(*FString::Printf(TEXT("The %s material compiles"), kLbShown[index]),
            FString::Join(materials[index]->GetMaterialResource(GMaxRHIShaderPlatform)->GetCompileErrors(), TEXT("\n")), FString());
    if (HasAnyErrors()) return false;
    // Custom data floats per instance: without parameters as before #300, with them up to Rim (channels 40-43).
    struct FCase { const TCHAR* Renderer; const TCHAR* Cvar; int32 Plain; bool bGpu = true; };
    const FCase cases[]{{TEXT("cpu-sprite"), nullptr, 24}, {TEXT("cpu-sprite"), TEXT("libera.Render.BatchDraws"), 24},
        {TEXT("cpu-sprite"), TEXT("Libera.CpuSprites.Gpu"), 21, false},
        {TEXT("cpu-model"), nullptr, 4}, {TEXT("cpu-model"), TEXT("Libera.CpuModels.Gpu"), 4, false},
        {TEXT("gpu-sprite"), nullptr, 20}, {TEXT("gpu-model"), nullptr, 4}};
    for (const auto& item : cases)
    {
        auto* cvar = item.Cvar ? IConsoleManager::Get().FindConsoleVariable(item.Cvar) : nullptr;
        const auto previous = cvar ? cvar->GetInt() : 0;
        if (cvar) cvar->Set(0, ECVF_SetByCode);
        ON_SCOPE_EXIT { if (cvar) cvar->Set(previous, ECVF_SetByCode); };
        const auto label = FString(item.Renderer) + (!item.bGpu ? TEXT(" on the CPU path") : cvar ? TEXT(" unbatched") : TEXT(""));
        auto plain = FShown{};
        if (!Show(*this, FPaths::Combine(directory, FString(TEXT("plain-")) + item.Renderer + TEXT(".lfxp")), materials[int32(EShow::Heat)].Get(),
                *(label + TEXT(" without parameters")), plain)) continue;
        TestEqual(*(label + TEXT(" without parameters: custom data floats")), plain.CustomDataFloats, item.Plain);
        TestEqual(*(label + TEXT(" without parameters: no parameter dispatch")), plain.ParameterDispatches, uint64(0));
        // An instance without the channel gives the node's default.
        const auto half = FString(item.Renderer).EndsWith(TEXT("model")) ? 0.5 : 0.2;
        CheckPixels(*this, plain, EShow::Heat, half, *(label + TEXT(" without parameters, heat")));
        for (const auto show : all)
        {
            auto shown = FShown{};
            const auto name = label + TEXT(", ") + kLbShown[int32(show)];
            if (!Show(*this, FPaths::Combine(directory, FString(TEXT("parameters-")) + item.Renderer + TEXT(".lfxp")),
                    materials[int32(show)].Get(), *name, shown)) continue;
            CheckPixels(*this, shown, show, half, *name);
            TestEqual(*(name + TEXT(": custom data floats")), shown.CustomDataFloats, 44);
            TestEqual(*(name + TEXT(": dispatched on the GPU paths only")), shown.ParameterDispatches > 0, item.bGpu);
            TestTrue(*(name + TEXT(": one material for all effects")), shown.Materials <= 1);
            TestEqual(*(name + TEXT(": as many batches as without parameters")), shown.Batches, plain.Batches);
            TestEqual(*(name + TEXT(": as many effects in them")), shown.Members, plain.Members);
        }
        // A model's channels 4-15 are nobody's: whatever else it passes, the sprite sheet parameters show their defaults.
        if (FString(item.Renderer).EndsWith(TEXT("model")))
            for (const auto* package : {TEXT("plain-"), TEXT("glow-"), TEXT("parameters-")})
            {
                auto shown = FShown{};
                const auto name = label + TEXT(", ") + package + kLbShown[int32(EShow::Flipbook)];
                if (Show(*this, FPaths::Combine(directory, FString(package) + item.Renderer + TEXT(".lfxp")),
                        materials[int32(EShow::Flipbook)].Get(), *name, shown)) CheckPixels(*this, shown, EShow::Flipbook, half, *name);
            }
        if (label == TEXT("cpu-sprite"))
        {
            TestEqual(TEXT("The CPU sprites of four effects are one batch"), plain.Batches, 1);
            TestEqual(TEXT("with every effect in it"), plain.Members, kLbEffects);
        }
    }
    return !HasAnyErrors();
}

// #375 (docs/design/material-axes.md): the world ports. The effects are turned, scaled by a half and moved; World Offset and World
// Direction are the way from each particle to a marker, and must end there in the engine's own world. With World Offset in
// World Position Offset every particle stands at the marker, and a camera that has the marker alone draws it: neither the draw's box
// nor an instance's hides the moved vertices.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaWorldPortPixelTest, "Libera.Render.MaterialParameters.WorldPorts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaWorldPortPixelTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto still = TStrongObjectPtr<UMaterial>(WorldPortMaterial(false)), bent = TStrongObjectPtr<UMaterial>(WorldPortMaterial(true));
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    for (const auto* material : {still.Get(), bent.Get()})
        TestEqual(TEXT("The material compiles"), FString::Join(material->GetMaterialResource(GMaxRHIShaderPlatform)->GetCompileErrors(), TEXT("\n")), FString());
    if (HasAnyErrors()) return false;
    const TPair<const TCHAR*, const TCHAR*> cases[]{{TEXT("cpu-sprite"), nullptr}, {TEXT("cpu-sprite"), TEXT("libera.Render.BatchDraws")},
        {TEXT("cpu-sprite"), TEXT("Libera.CpuSprites.Gpu")}, {TEXT("cpu-model"), nullptr}, {TEXT("cpu-model"), TEXT("Libera.CpuModels.Gpu")},
        {TEXT("gpu-sprite"), nullptr}, {TEXT("gpu-model"), nullptr}};
    for (const auto& item : cases)
    {
        auto* cvar = item.Value ? IConsoleManager::Get().FindConsoleVariable(item.Value) : nullptr;
        const auto previous = cvar ? cvar->GetInt() : 0;
        if (cvar) cvar->Set(0, ECVF_SetByCode);
        ON_SCOPE_EXIT { if (cvar) cvar->Set(previous, ECVF_SetByCode); };
        const auto label = FString(item.Key) + (item.Value ? FString(TEXT(" without ")) + item.Value : FString()) + TEXT(", world ports");
        const auto path = FPaths::Combine(directory, FString(TEXT("world-")) + item.Key + TEXT(".lfxp"));
        auto pose = FPose{FRotator(20, 35, 15), 0.5};
        const auto look = [&](const TCHAR* what, UMaterial* material, int32 least, int32 most)
        {
            auto shown = FShown{};
            const auto name = label + what;
            // 270: the oldest particle is 3.5 s old, and a way that leaves out the effect's turn ends 75 cm from the marker (limit 50).
            if (!Show(*this, path, material, *name, shown, {}, 270, true, pose)) return;
            auto green = 0, red = 0;
            for (const auto& pixel : shown.Pixels)
            {
                green += pixel.G.GetFloat() > 0.5f;
                red += pixel.R.GetFloat() > 0.5f;
            }
            AddInfo(FString::Printf(TEXT("%s: %d green, %d red pixels"), *name, green, red));
            TestEqual(*(name + TEXT(": pixels whose way does not end at the marker")), red, 0);
            TestTrue(*FString::Printf(TEXT("%s: %d pixels drawn, %d to %d expected"), *name, green, least, most), green >= least && green <= most);
        };
        look(TEXT(""), still.Get(), 150, MAX_int32);
        pose.bMarkerOnly = true;
        look(TEXT(", not moved"), still.Get(), 0, 0); // the particles are outside this view
        look(TEXT(", moved"), bent.Get(), 400, MAX_int32);
    }
    // The turn is (0.2, 0.3, 0.1, w) in effect axes.
    const auto pair = TStrongObjectPtr<UMaterial>(WorldPairMaterial());
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    for (const auto* renderer : {TEXT("cpu-sprite"), TEXT("cpu-model"), TEXT("gpu-sprite"), TEXT("gpu-model"), TEXT("cpu-shape"),
        TEXT("direct-shape"), TEXT("gpu-shape")}) // #380: LIBERA FX's own box with the Engine Material
    {
        auto pose = FPose{};
        pose.bPair = true;
        pose.Scale = 0.5;
        auto shown = FShown{};
        const auto name = FString(TEXT("world-ports-")) + renderer;
        if (!Show(*this, FPaths::Combine(directory, FString(TEXT("world-")) + renderer + TEXT(".lfxp")), pair.Get(), *name, shown, {}, 165, true, pose))
            continue;
        auto drawn = 0;
        for (const auto& pixel : shown.Pixels) drawn += pixel.R.GetFloat() + pixel.G.GetFloat() + pixel.B.GetFloat() > 0.05f;
        AddInfo(FString::Printf(TEXT("%s: %d pixels"), *name, drawn));
        TestTrue(*FString::Printf(TEXT("%s: drawn (%d pixels)"), *name, drawn), drawn > 1000);
    }
    return !HasAnyErrors();
}

// #380 LIBERA FX's own box grows from one metre to three over its base in the first second, and the material's wired Color goes from red to
// green; its texture is blue (Tests/MaterialParameterFixtures.LiveShapes.cs). So every pixel is (0, 1, 1), and the lowest box stands
// on its place: a mesh, a pivot or a material that stayed as it was made shows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaLiveShapePixelTest, "Libera.Render.MaterialParameters.LiveShapes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaLiveShapePixelTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto material = TStrongObjectPtr<UMaterial>(NewMaterial());
    auto* color = NewObject<UMaterialExpressionVectorParameter>(material.Get());
    color->ParameterName = TEXT("Color");
    color->DefaultValue = FLinearColor::Red;
    material->GetExpressionCollection().AddExpression(color);
    auto* albedo = NewObject<UMaterialExpressionTextureSampleParameter2D>(material.Get());
    albedo->ParameterName = TEXT("Albedo");
    albedo->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
    material->GetExpressionCollection().AddExpression(albedo);
    auto* sum = NewObject<UMaterialExpressionAdd>(material.Get());
    sum->A.Connect(0, color);
    sum->B.Connect(0, albedo);
    material->GetExpressionCollection().AddExpression(sum);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, sum);
    material->PostEditChange();
    const auto blue = TStrongObjectPtr<UTexture2D>(UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8));
    if (!TestNotNull(TEXT("Blue texture"), blue.Get())) return false;
    auto& mip = blue->GetPlatformData()->Mips[0];
    auto* texels = static_cast<FColor*>(mip.BulkData.Lock(LOCK_READ_WRITE));
    for (auto index = 0; index < 16; ++index) texels[index] = FColor::Blue;
    mip.BulkData.Unlock();
    blue->UpdateResource();
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    for (const auto* renderer : {TEXT("cpu"), TEXT("direct"), TEXT("gpu")})
    {
        auto pose = FPose{};
        pose.bPair = true;
        pose.Texture = blue.Get();
        auto shown = FShown{};
        const auto name = FString(TEXT("shape-live-")) + renderer;
        if (!Show(*this, FPaths::Combine(directory, name + TEXT(".lfxp")), material.Get(), *name, shown, {}, 165, true, pose)) continue;
        constexpr auto size = 512, metre = 64;
        auto other = 0;
        for (const auto& pixel : shown.Pixels)
        {
            const auto red = pixel.R.GetFloat(), green = pixel.G.GetFloat(), light = pixel.B.GetFloat();
            other += FMath::Max3(red, green, light) > 0.1f && (red > 0.05f || green < 0.95f || light < 0.95f);
        }
        TestEqual(*(name + TEXT(": pixels without the wired colour and the texture")), other, 0);
        const auto foot = FString(renderer) == TEXT("direct") ? 0.0 : 0.75; // the youngest particle's age: it rises one metre a second
        for (auto place = 0; place < kLbEffects; ++place)
        {
            const auto column = (place * 2 + 1) * metre; // -3, -1, 1 and 3 m
            auto first = size, last = -1;
            for (auto row = 0; row < size; ++row)
            {
                if (shown.Pixels[row * size + column].G.GetFloat() <= 0.5f) continue;
                first = FMath::Min(first, row);
                last = row;
            }
            const auto low = 7.0 - (last + 1) / static_cast<double>(metre), high = 7.0 - first / static_cast<double>(metre);
            TestTrue(*FString::Printf(TEXT("%s: box %d stands at %.2f m (%.2f)"), *name, place, foot, low), last >= 0 && FMath::Abs(low - foot) < 0.1);
            TestTrue(*FString::Printf(TEXT("%s: box %d is three metres high (%.2f to %.2f)"), *name, place, low, high), high - low > 2.95);
        }
    }
    return !HasAnyErrors();
}

// docs/site/material-parameters.md, "UV": V grows down on a sprite, and up on a ribbon that runs to the right, so there an image of the
// engine (its first row is V = 0) is upside down.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaUvPixelTest, "Libera.Render.MaterialParameters.Uv",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaUvPixelTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto material = TStrongObjectPtr<UMaterial>(UvMaterial());
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    for (const auto* renderer : {TEXT("cpu-sprite"), TEXT("gpu-sprite"), TEXT("direct-ribbon")})
    {
        const auto ribbon = FString(renderer).EndsWith(TEXT("ribbon"));
        const auto name = FString(TEXT("uv-")) + renderer;
        auto shown = FShown{};
        if (!Show(*this, FPaths::Combine(directory, FString(TEXT("surface-")) + renderer + TEXT(".lfxp")), material.Get(), *name, shown)) continue;
        // Inside one picture V changes with the row: the sign of its steps, the jumps between two particles left out.
        auto down = 0, up = 0;
        for (auto index = 0; index + kLbSize < shown.Pixels.Num(); ++index)
        {
            const auto& pixel = shown.Pixels[index];
            const auto& below = shown.Pixels[index + kLbSize];
            if (pixel.B.GetFloat() < 0.5f || below.B.GetFloat() < 0.5f) continue;
            const auto step = below.G.GetFloat() - pixel.G.GetFloat();
            if (FMath::Abs(step) > 0.3f) continue;
            down += step > 0.001f;
            up += step < -0.001f;
        }
        AddInfo(FString::Printf(TEXT("%s: V grows down at %d pixels, up at %d"), *name, down, up));
        TestTrue(*FString::Printf(TEXT("%s: V grows %s (%d pixels down, %d up)"), *name, ribbon ? TEXT("up") : TEXT("down"), down, up),
            ribbon ? up > 100 && down == 0 : down > 100 && up == 0);
    }
    return !HasAnyErrors();
}

// The Particle Color of a Procedural Material is the colour the draw has after its Render Graph: red particles that the
// Render Graph draws white show white.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaParticleColorPixelTest, "Libera.Render.MaterialParameters.ParticleColor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaParticleColorPixelTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto unused = TStrongObjectPtr<UMaterial>(NewMaterial());
    const TPair<const TCHAR*, const TCHAR*> cases[]{{TEXT("cpu-sprite"), nullptr}, {TEXT("cpu-sprite"), TEXT("Libera.CpuSprites.Gpu")},
        {TEXT("cpu-model"), nullptr}, {TEXT("gpu-sprite"), nullptr}, {TEXT("gpu-model"), nullptr},
        {TEXT("cpu-metaball"), nullptr}, {TEXT("gpu-metaball"), nullptr}}; // #337
    for (const auto& item : cases)
    {
        auto* cvar = item.Value ? IConsoleManager::Get().FindConsoleVariable(item.Value) : nullptr;
        const auto previous = cvar ? cvar->GetInt() : 0;
        if (cvar) cvar->Set(0, ECVF_SetByCode);
        ON_SCOPE_EXIT { if (cvar) cvar->Set(previous, ECVF_SetByCode); };
        auto shown = FShown{};
        const auto name = FString(item.Key) + (cvar ? TEXT(" on the CPU path") : TEXT("")) + TEXT(", particle color");
        if (Show(*this, FPaths::Combine(directory, FString(TEXT("color-")) + item.Key + TEXT(".lfxp")), unused.Get(), *name, shown))
            CheckPixels(*this, shown, EShow::ParticleColor, 0.5, *name);
    }
    return !HasAnyErrors();
}

// #341: an effect draws at one place whatever its instance origin is: the world's, or its own place, which the host knows only after
// the draws were made. A GPU surface that keeps the place it was made at stands away from its effect.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuSurfaceOriginTest, "Libera.Render.MaterialParameters.InstanceOrigin",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuSurfaceOriginTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto unused = TStrongObjectPtr<UMaterial>(NewMaterial());
    const TPair<const TCHAR*, const TCHAR*> cases[]{{TEXT("color-gpu-metaball"), TEXT("gpu-metaball")},
        {TEXT("tile-gpu-chain"), TEXT("ribbon tile-gpu-chain")}};
    for (const auto& item : cases)
    {
        const auto path = FPaths::Combine(directory, FString(item.Key) + TEXT(".lfxp"));
        auto world = FShown{}, own = FShown{};
        if (!Show(*this, path, unused.Get(), *(FString(item.Value) + TEXT(", world origin")), world) ||
            !Show(*this, path, unused.Get(), *(FString(item.Value) + TEXT(", own origin")), own, {}, 165, true)) continue;
        const auto lit = [](const FFloat16Color& pixel)
            { return FMath::Max3(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat()) > 0.05f; };
        auto shown = 0, moved = 0;
        for (auto index = 0; index < world.Pixels.Num(); ++index)
        {
            shown += lit(world.Pixels[index]);
            moved += lit(world.Pixels[index]) != lit(own.Pixels[index]);
        }
        AddInfo(FString::Printf(TEXT("%s: %d lit pixels, %d at another place"), item.Key, shown, moved));
        TestTrue(*(FString(item.Key) + TEXT(": drawn")), shown > 150);
        TestTrue(*(FString(item.Key) + TEXT(": at the same place with its own origin")), moved * 20 < shown);
    }
    return !HasAnyErrors();
}

// #337: what a Procedural Material reads of its particle, on sprites and models alike: (normalized age, random, a link to Custom 0).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaParticleValuesPixelTest, "Libera.Render.MaterialParameters.ParticleValues",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaParticleValuesPixelTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto unused = TStrongObjectPtr<UMaterial>(NewMaterial());
    for (const auto* renderer : {TEXT("cpu-sprite"), TEXT("cpu-model"), TEXT("gpu-sprite"), TEXT("gpu-model")})
    {
        auto shown = FShown{};
        const auto name = FString(renderer) + TEXT(", particle values");
        if (Show(*this, FPaths::Combine(directory, FString(TEXT("values-")) + renderer + TEXT(".lfxp")), unused.Get(), *name, shown))
            CheckPixels(*this, shown, EShow::ParticleValues, 0.5, *name);
        // #340: a GPU sprite's instances hold its particle's attributes only for a material that reads them: here up to the second
        // word of Look, after Custom 0 to 2, so two float4 more than a sprite's 20.
        if (FString(renderer) == TEXT("gpu-sprite"))
            TestEqual(*(name + TEXT(": custom data floats")), shown.CustomDataFloats, 28);
    }
    auto plain = FShown{};
    if (Show(*this, FPaths::Combine(directory, TEXT("color-gpu-sprite.lfxp")), unused.Get(), TEXT("gpu-sprite, no attribute read"), plain))
        TestEqual(TEXT("A GPU sprite whose material reads no attribute keeps its custom data"), plain.CustomDataFloats, 20);
    return !HasAnyErrors();
}

// #341: a Procedural Material on a ribbon runs in the strip's pixels and reads the particles the ribbon joins: normalized age and
// Custom 0 change evenly between two particles, the random value is one per segment, a trail keeps the values its points were laid
// with, Particle Color is the strip's colour, and Tile shows U from 0 to 1 in every repeat. No texture is made for the material.
// #490: Surface Normal on a strip that does not turn to the camera, in the axes of the world and in those of the camera.
// Fixtures: Tests/MaterialParameterFixtures.Ribbons.cs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaRibbonMaterialPixelTest, "Libera.Render.MaterialParameters.Ribbons",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaRibbonMaterialPixelTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto unused = TStrongObjectPtr<UMaterial>(NewMaterial());
    const auto extent = kLbDistance * FMath::Tan(FMath::DegreesToRadians(15.0));
    // Normal / 2 + 0.5: on the strip U runs down, from the oldest particle, and V along (0.8, 0, 0.6). U is to the right on the others, V down on a
    // sprite and up on a Plane.
    const auto kLbBumpOnChain = FVector(.485, .36, .0203), kLbBumpFlipped = FVector(.9648, .36, .3803), kLbBumpFacing = FVector(.2, .36, .1253), kLbBumpOnTrail = FVector(.9648, .64, .3803), kLbBumpOnSprite = FVector(.64, .8, .8747), kLbBumpOnModel = FVector(.64, .2, .8747);
    for (const auto* package : {TEXT("values-cpu-chain"), TEXT("values-gpu-chain"), TEXT("values-cpu-net"), TEXT("values-gpu-net"), TEXT("links-direct-net"),
             TEXT("values-cpu-trail"), TEXT("values-gpu-trail"), TEXT("color-cpu-trail"), TEXT("color-gpu-trail"), TEXT("tile-cpu-chain"), TEXT("tile-gpu-chain"), TEXT("tile-direct-ribbon"),
             TEXT("normal-cpu-chain"), TEXT("normal-gpu-chain"), TEXT("normalcamera-cpu-chain"), TEXT("normalcamera-gpu-chain"),
             TEXT("bump-cpu-chain"), TEXT("bump-gpu-chain"), TEXT("bump-cpu-sprite"), TEXT("bump-gpu-sprite"), TEXT("bump-cpu-model"), TEXT("bump-gpu-model"),
             TEXT("bumpmirror-cpu-chain"), TEXT("bumpmirror-gpu-chain"), TEXT("bumpowner-cpu-chain"), TEXT("bumpowner-gpu-chain"),
             TEXT("bumpfacing-cpu-chain"), TEXT("bumpfacing-gpu-chain"), TEXT("bump-cpu-trail"), TEXT("bump-gpu-trail"), TEXT("bump-cpu-path"), TEXT("bump-gpu-path"),
             TEXT("normalgiven-cpu-chain"), TEXT("normalgiven-gpu-chain"), TEXT("bumpgiven-cpu-chain"), TEXT("bumpgiven-gpu-chain"),
             TEXT("bumpgivenmirror-cpu-chain"), TEXT("bumpgivenmirror-gpu-chain"),
             TEXT("normalflip-cpu-chain"), TEXT("normalflip-gpu-chain"), TEXT("bumpflip-cpu-chain"), TEXT("bumpflip-gpu-chain"),
             TEXT("twist-cpu-chain"), TEXT("twist-gpu-chain"), TEXT("twistvalues-cpu-chain"), TEXT("twistvalues-gpu-chain")})
    {
        auto shown = FShown{};
        const auto name = FString(TEXT("ribbon ")) + package;
        auto pose = FPose{};
        pose.bMirrored = name.Contains(TEXT("bumpowner")); // #511
        if (!Show(*this, FPaths::Combine(directory, FString(package) + TEXT(".lfxp")), unused.Get(), *name, shown, {}, 225, false, pose)) continue; // three particles live
        TestEqual(*(name + TEXT(": no texture is made for the material")), shown.Textures, 0);
        const auto color = name.Contains(TEXT("color")), tile = name.Contains(TEXT("tile")), normal = name.Contains(TEXT("normal")), bump = name.Contains(TEXT("bump")), twist = name.Contains(TEXT("twist"));
        const auto links = name.Contains(TEXT("links")); // #479: Particle Seed on a net over a Point Set, one grey for each link
        auto greys = TMap<int32, int32>{};
        const auto trail = name.Contains(TEXT("trail")), direct = name.Contains(TEXT("direct"));
        auto lit = 0, wrong = 0;
        auto first = FString{};
        auto randoms = TMap<TPair<int32, int32>, float>{}; // of each segment between two particles, or of each trail
        TMap<int32, float> along[kLbEffects]; // pixel along the ribbon -> U near its middle
        for (auto index = 0; index < shown.Pixels.Num(); ++index)
        {
            const auto& pixel = shown.Pixels[index];
            const auto value = FVector(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat());
            if (value.X + value.Y + value.Z < 0.02) continue;
            ++lit;
            const auto right = ((index % kLbSize + 0.5) / kLbSize * 2 - 1) * extent;
            const auto up = kLbCentreHeight + (1 - (index / kLbSize + 0.5) / kLbSize * 2) * extent;
            auto effect = 0;
            for (auto candidate = 1; candidate < kLbEffects; ++candidate)
                if (FMath::Abs(kLbPlaces[candidate].Y + (direct ? 50 : 0) - right) < FMath::Abs(kLbPlaces[effect].Y + (direct ? 50 : 0) - right)) effect = candidate;
            const auto height = (up - kLbPlaces[effect].Z) / 100; // metres over the effect
            auto good = true;
            if (color) good = value.Equals(FVector(1, 1, 1), 0.004);
            else if (links)
            {
                good = value.Equals(FVector(value.Y), 0.004);
                ++greys.FindOrAdd(FMath::RoundToInt32(value.Y * 200));
            }
            // #490: Surface Normal / 2 + 0.5 on a strip that faces (0.6, 0, -0.8) in LIBERA's axes; the camera's Z looks at the viewer.
            else if (normal) good = value.Equals(FVector(0.8, 0.5, name.Contains(TEXT("normalcamera")) ? 0.9 : 0.1), 0.004);
            // The same with a picture in the Normal slot that leans by (0.28, -0.6) along U and V. Sprites and models show it in the axes of the camera.
            else if (bump) good = value.Equals(name.Contains(TEXT("bumpflip")) ? kLbBumpFlipped : name.Contains(TEXT("bumpfacing")) ? kLbBumpFacing : name.Contains(TEXT("sprite")) ? kLbBumpOnSprite
                : name.Contains(TEXT("model")) ? kLbBumpOnModel : name.Contains(TEXT("trail")) ? kLbBumpOnTrail : kLbBumpOnChain, name.Contains(TEXT("bumpfacing")) ? 0.15 : 0.004); // the camera sees each strip from another side
            // #501: the strip twists from particle to particle, and between two of them the normal turns evenly. Only near its middle, where the strip
            // is at the depth of the particles.
            else if (twist)
            {
                // A ribbon's Render Graph sees the points where the effect stands, not over its foot.
                const auto at = [foot = kLbPlaces[effect].Z / 100](double y) { return FVector(0.6 * (y + foot) - 0.9, 0, -0.8).GetSafeNormal(); };
                const auto birth = 3.75 - height, lower = height - (FMath::CeilToDouble(birth) - birth);
                const auto wanted = FMath::Lerp(at(lower), at(lower + 1), height - lower).GetSafeNormal();
                good = FMath::Abs(right - kLbPlaces[effect].Y) > 10 || value.Equals(wanted * 0.5 + FVector(0.5), 0.01);
            }
            else if (tile)
            {
                good = value.X > -0.001 && value.X < 1.001 && value.Y > -0.001 && value.Y < 1.001 && FMath::Abs(value.Z) < 0.005;
                const auto across = direct ? height : (right - kLbPlaces[effect].Y) / 100;
                if (FMath::Abs(across) < 0.018) along[effect].FindOrAdd(direct ? index % kLbSize : index / kLbSize) = value.X;
            }
            else
            {
                const auto birth = 3.75 - height; // of the particle that is, or would be, at this height
                const auto shownBirth = value.Z * 10;
                good = FMath::Abs(value.X * 4 - height) < 0.04 &&
                    (trail ? FMath::Abs(shownBirth - FMath::RoundToDouble(shownBirth)) < 0.06 : FMath::Abs(shownBirth - birth) < 0.06);
                // At a particle: the one or the other segment.
                if (good && (trail || FMath::Abs(birth - FMath::RoundToDouble(birth)) > 0.08))
                {
                    const auto piece = trail ? FMath::RoundToInt32(shownBirth) : FMath::FloorToInt32(birth);
                    good = FMath::Abs(value.Y - randoms.FindOrAdd({effect, piece}, float(value.Y))) < 0.002;
                }
            }
            if (!good && wrong++ == 0)
                first = FString::Printf(TEXT("pixel %d, %d (%.3f m high) shows %s"), index % kLbSize, index / kLbSize, height, *value.ToString());
        }
        AddInfo(FString::Printf(TEXT("%s: %d lit pixels, %d wrong"), *name, lit, wrong));
        TestTrue(*FString::Printf(TEXT("%s: the ribbons are drawn (%d pixels)"), *name, lit), lit > 300);
        TestEqual(*FString::Printf(TEXT("%s: every pixel shows its place's values (%s)"), *name, *first), wrong, 0);
        if (links)
        {
            auto own = TArray<int32>{};
            for (const auto& grey : greys)
                if (grey.Value > 100) own.Add(grey.Key);
            own.Sort();
            const auto text = FString::JoinBy(own, TEXT(", "), [](int32 grey) { return FString::FromInt(grey); });
            AddInfo(FString::Printf(TEXT("%s: %s of 200"), *name, *text));
            TestTrue(*FString::Printf(TEXT("%s: each link has a random value of its own (%s)"), *name, *text), own.Num() >= 5);
        }
        if (!color && !tile && !normal && !bump && !twist && !links)
        {
            auto distinct = TSet<int32>{};
            for (const auto& item : randoms) distinct.Add(FMath::RoundToInt32(item.Value * 500));
            TestTrue(*FString::Printf(TEXT("%s: each segment has the random value of a particle (%d)"), *name, distinct.Num()), distinct.Num() >= (trail ? 3 : 2));
        }
        for (auto effect = 0; effect < kLbEffects && tile; ++effect)
        {
            auto& row = along[effect];
            row.KeySort(TLess<int32>());
            auto values = TArray<float>{};
            row.GenerateValueArray(values);
            const auto step = extent * 2 / kLbSize / 25; // of U, a pixel
            auto wraps = 0, uneven = 0;
            for (auto index = 1; index < values.Num(); ++index)
            {
                const auto change = FMath::Abs(values[index] - values[index - 1]);
                if (change > 0.5f) ++wraps;
                else if (FMath::Abs(change - step) > 0.006) ++uneven;
            }
            TestTrue(*FString::Printf(TEXT("%s: U repeats every 0.25 m (effect %d: %d pixels, %d repeats, %d uneven steps)"), *name, effect, values.Num(),
                wraps, uneven), wraps >= 3 && wraps >= FMath::FloorToInt32(values.Num() * step) - 1 && uneven <= 2);
        }
    }
    return !HasAnyErrors();
}

// #342: only the material decides how a draw blends. Every renderer draws green with an opaque, a masked, an alpha and an
// additive Engine Material, and with a Procedural Material of each blend (#343), between a blue backdrop and a red plane that
// adds its colour after everything else. Opaque and masked hide the plane (they write depth), the others show it through; a
// one-sided model is one layer, a two-sided one two. Fixtures: Tests/MaterialParameterFixtures.Surfaces.cs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMaterialSurfacePixelTest, "Libera.Render.MaterialParameters.Surfaces",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaMaterialSurfacePixelTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto backdrop = Surface(BLEND_Opaque, FLinearColor(0, 0, 0.5f), true);
    const auto late = Surface(BLEND_Additive, FLinearColor(0.25f, 0, 0), true);
    const auto green = FLinearColor(0, 0.5f, 0);
    // Closed: the material on models and metaballs, Open: on sprites and ribbons. Only: the one kind of renderers that a row is for.
    enum class EOnly { All, Open, Model };
    struct FKind { const TCHAR* Name; const TCHAR* Package; FVector Expected; TStrongObjectPtr<UMaterial> Closed, Open; EOnly Only = EOnly::All; };
    const FKind kinds[]{
        {TEXT("opaque"), TEXT(""), {0, 0.5, 0}, Surface(BLEND_Opaque, green, false, false, true), Surface(BLEND_Opaque, green, true)},
        {TEXT("opaque one-sided"), TEXT(""), {0, 0.5, 0}, {}, Surface(BLEND_Opaque, green, false), EOnly::Open},
        {TEXT("masked"), TEXT(""), {0, 0.5, 0}, Surface(BLEND_Masked, green, false, true, true), Surface(BLEND_Masked, green, true, true)},
        {TEXT("alpha"), TEXT(""), {0.25, 0.25, 0.25}, Surface(BLEND_Translucent, green, false, false, true), Surface(BLEND_Translucent, green, true)},
        {TEXT("alpha two-sided"), TEXT(""), {0.25, 0.375, 0.125}, Surface(BLEND_Translucent, green, true), {}, EOnly::Model},
        {TEXT("additive"), TEXT(""), {0.25, 0.5, 0.5}, Surface(BLEND_Additive, green, false, false, true), Surface(BLEND_Additive, green, true)},
        {TEXT("procedural alpha"), TEXT("-alpha"), {0.25, 0.25, 0.25}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)},
        {TEXT("procedural additive"), TEXT("-additive"), {0.25, 0.25, 0.5}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)},
        {TEXT("procedural over"), TEXT("-over"), {0.25, 0.75, 0}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)}, // #548: opacity 1.5
        {TEXT("procedural under"), TEXT("-under"), {0.25, 0, 0.5}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)}, // -0.5: Unreal draws nothing
        {TEXT("procedural overadd"), TEXT("-overadd"), {0.25, 0.75, 0.5}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)},
        {TEXT("procedural underadd"), TEXT("-underadd"), {0.25, 0, 0.5}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)},
        {TEXT("procedural bright"), TEXT("-bright"), {0.25, 0.8, 0.25}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)}, // light 1.6 at opacity 0.5
        {TEXT("procedural tint"), TEXT("-tint"), {0.25, 0.25, 0.25}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)}, // #567: as alpha, from the colour of the Render Graph
        {TEXT("procedural tintover"), TEXT("-tintover"), {0.25, 0.75, 0}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)},
        {TEXT("procedural tintunder"), TEXT("-tintunder"), {0.25, 0, 0.5}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)},
        {TEXT("no material, alpha 1.5"), TEXT("-plain"), {0.25, 0.75, 0}, {}, Surface(BLEND_Opaque, green, true), EOnly::Open}, // M_LiberaSprite_Alpha, M_LiberaRibbon
        {TEXT("no material, alpha -0.5"), TEXT("-plainunder"), {0.25, 0, 0.5}, {}, Surface(BLEND_Opaque, green, true), EOnly::Open},
        {TEXT("no material, additive"), TEXT("-plainadd"), {0.25, 0.25, 0.5}, {}, Surface(BLEND_Opaque, green, true), EOnly::Open}, // M_LiberaSprite_Additive, alpha 0.5
        {TEXT("no material, additive, alpha 1.5"), TEXT("-plainaddover"), {0.25, 0.75, 0.5}, {}, Surface(BLEND_Opaque, green, true), EOnly::Open},
        {TEXT("procedural opaque"), TEXT("-opaque"), {0, 0.5, 0}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)}, // #343
        {TEXT("procedural masked"), TEXT("-masked"), {0, 0.5, 0}, Surface(BLEND_Opaque, green, false), Surface(BLEND_Opaque, green, true)},
        {TEXT("procedural cut"), TEXT("-cut"), {0, 0.5, 0}, {}, Surface(BLEND_Opaque, green, true), EOnly::Open}};
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    for (const auto* renderer : {TEXT("cpu-sprite"), TEXT("cpu-model"), TEXT("cpu-metaball"), TEXT("gpu-sprite"), TEXT("gpu-model"),
             TEXT("gpu-metaball"), TEXT("gpu-ribbon"), TEXT("direct-sprite"), TEXT("direct-model"), TEXT("direct-metaball"), TEXT("direct-ribbon")})
        for (const auto& kind : kinds)
        {
            const auto text = FString(renderer);
            const auto closed = text.EndsWith(TEXT("model")) || text.EndsWith(TEXT("metaball"));
            if ((kind.Only == EOnly::Open && closed) || (kind.Only == EOnly::Model && !text.EndsWith(TEXT("model")))) continue;
            const auto cut = kind.Name == FString(TEXT("procedural cut"));
            if (cut && text.EndsWith(TEXT("ribbon"))) continue; // no fixture: masked covers them
            const auto package = FString(kind.Package);
            if ((package == TEXT("-overadd") || package == TEXT("-underadd") || package == TEXT("-bright")) && text != TEXT("cpu-sprite") && text != TEXT("cpu-model") && text != TEXT("gpu-model")) continue; // no fixture
            if (package.StartsWith(TEXT("-tint")) && text != TEXT("cpu-metaball") && text != TEXT("gpu-metaball")) continue;
            if (package.StartsWith(TEXT("-plain")) && text != TEXT("direct-sprite") && (text != TEXT("direct-ribbon") || package.StartsWith(TEXT("-plainadd")))) continue;
            const auto width = text.StartsWith(TEXT("direct")) ? 100.0f : 40.0f; // a sprite's
            const auto name = text + TEXT(", ") + kind.Name;
            auto* material = (closed ? kind.Closed : kind.Open).Get();
            if (!TestNotNull(*(name + TEXT(": the row names its material")), material)) continue; // never a silent skip
            auto shown = FShown{};
            if (!Show(*this, FPaths::Combine(directory, TEXT("surface-") + text + kind.Package + TEXT(".lfxp")), material,
                    *name, shown, [&](UWorld* world) { AddPlane(world, 400, backdrop.Get(), 0); AddPlane(world, 300, late.Get(), 10000); })) continue;
            auto drawn = 0, wrong = 0;
            auto first = FString{};
            float edges[kLbEffects] = {9, 9, 9, 9};
            for (auto index = 0; index < shown.Pixels.Num(); ++index)
            {
                const auto& pixel = shown.Pixels[index];
                const auto value = FVector(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat());
                if (value.Equals(FVector(0.25, 0, 0.5), 0.004)) continue;
                ++drawn;
                // U at the pixel's middle.
                const auto right = ((index % kLbSize + 0.5) / kLbSize - 0.5) * 860;
                for (auto place = 0; place < kLbEffects && cut; ++place)
                {
                    const auto u = static_cast<float>((right - kLbPlaces[place].Y) / width + 0.5);
                    if (FMath::Abs(u - 0.5f) < 1) edges[place] = FMath::Min(edges[place], u);
                }
                const auto hole = kind.Name == FString(TEXT("masked")) && index % kLbSize % 16 < 8;
                if (!hole && value.Equals(kind.Expected, 0.004)) continue;
                if (wrong++ == 0) first = FString::Printf(TEXT("pixel %d, %d shows %s"), index % kLbSize, index / kLbSize, *value.ToString());
            }
            AddInfo(FString::Printf(TEXT("%s: %d pixels, %d wrong"), *name, drawn, wrong));
            TestEqual(*(name + TEXT(": no texture is made for a material")), shown.Textures, 0); // #341
            if (kind.Expected.Equals(FVector(0.25, 0, 0.5))) TestEqual(*(name + TEXT(": nothing is drawn")), drawn, 0);
            else TestTrue(*FString::Printf(TEXT("%s: the effects draw (%d pixels)"), *name, drawn), drawn > 20);
            // #343: opacity rises with U; pixels below the cutoff 0.25 are left out, the others are there.
            auto seen = 0;
            for (const auto edge : edges)
            {
                if (!cut || edge > 2) continue;
                ++seen;
                TestTrue(*FString::Printf(TEXT("%s: the cut edge is at U = 0.25, the first pixel at %.3f"), *name, edge),
                    edge > 0.249f && edge - 860.0f / kLbSize / width < 0.251f);
            }
            if (cut) TestTrue(*(name + TEXT(": two or more sprites with a cut edge")), seen >= 2);
            TestEqual(*FString::Printf(TEXT("%s: every pixel blends as the material says, %s (%s)"), *name, *kind.Expected.ToString(), *first), wrong, 0);
        }
    return !HasAnyErrors();
}

// #380: a single-sided opaque Procedural Material shows the outside of a Procedural Model. An opaque plane goes through the middle of the boxes:
// their near faces are in front of it, their far faces, which an inside-out box shows, behind it. So the plane must change nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaOneSidedModelPixelTest, "Libera.Render.MaterialParameters.OneSidedModels",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaOneSidedModelPixelTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto red = Surface(BLEND_Opaque, FLinearColor(0.5f, 0, 0), true);
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    for (const auto* renderer : {TEXT("cpu-model"), TEXT("gpu-model"), TEXT("direct-model")})
    {
        int32 green[2]{};
        for (auto split = 0; split < 2; ++split)
        {
            auto shown = FShown{};
            const auto name = FString(renderer) + (split != 0 ? TEXT(", a plane through its middle") : TEXT(", a plane behind it"));
            if (!Show(*this, FPaths::Combine(directory, FString(TEXT("surface-")) + renderer + TEXT("-opaque.lfxp")), red.Get(), *name, shown,
                    [&](UWorld* world) { AddPlane(world, split != 0 ? 0 : 400, red.Get(), 0); })) continue;
            for (const auto& pixel : shown.Pixels)
                green[split] += FVector(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat()).Equals(FVector(0, 0.5, 0), 0.004) ? 1 : 0;
        }
        TestTrue(*FString::Printf(TEXT("%s: the boxes draw (%d pixels)"), renderer, green[0]), green[0] > 1000);
        TestEqual(*FString::Printf(TEXT("%s: their near faces are in front of the plane"), renderer), green[1], green[0]);
    }
    return !HasAnyErrors();
}

// #192: a Procedural Model that starts from the engine's cube is drawn, with its outside outside: three copies, twisted
// (Tests/MaterialParameterFixtures.ModelShapes.cs). A red plane goes through the middle of the towers; two thirds of their green stays.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaModelShapePixelTest, "Libera.Render.MaterialParameters.ModelShapes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaModelShapePixelTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto red = Surface(BLEND_Opaque, FLinearColor(0.5f, 0, 0), true);
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    for (const auto* renderer : {TEXT("cpu"), TEXT("direct"), TEXT("gpu")})
    {
        const auto name = FString(TEXT("shape-model-")) + renderer;
        auto pose = FPose{};
        pose.bPair = true;
        pose.bUpright = true;
        int32 green[2]{};
        for (auto split = 0; split < 2; ++split)
        {
            auto shown = FShown{};
            if (!Show(*this, FPaths::Combine(directory, name + TEXT(".lfxp")), red.Get(), *(split != 0 ? name : name + TEXT("-whole")), shown,
                    [&](UWorld* world) { AddPlane(world, split != 0 ? 0 : 400, red.Get(), 0); }, 165, true, pose)) continue;
            for (const auto& pixel : shown.Pixels) green[split] += pixel.G.GetFloat() > 0.25f && pixel.R.GetFloat() < 0.25f ? 1 : 0;
        }
        AddInfo(FString::Printf(TEXT("%s: %d green pixels, %d with the plane through the middle"), *name, green[0], green[1]));
        // Four towers of three cubes, each at least a metre wide: 64 pixels a metre.
        TestTrue(*FString::Printf(TEXT("%s: the towers draw (%d pixels)"), *name, green[0]), green[0] > 4 * 3 * 64 * 64);
        TestTrue(*FString::Printf(TEXT("%s: their near half is in front of the plane (%d of %d)"), *name, green[1], green[0]), green[1] * 3 > green[0] * 2);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMaterialParameterNameTest, "Libera.Render.MaterialParameters.Names",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaMaterialParameterNameTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const FProjectFile project(directory);

    // The pick list and what a name gives.
    const auto names = GetDefault<UMaterialExpressionLiberaParameter>()->GetParameterNames();
    for (const auto* name : {TEXT("libera.params/Color"), TEXT("libera.params/ParticleTime"), TEXT("studio.params/Heat"),
             TEXT("studio.params/Glow"), TEXT("studio.params/Rim")})
        TestTrue(*FString::Printf(TEXT("The pick list has %s"), name), names.Contains(name));
    auto found = LiberaMaterialParameterList::FParameter{};
    TestEqual(TEXT("Rim is found"), LiberaMaterialParameterList::Find(TEXT("studio.params/Rim"), found), FString());
    TestEqual(TEXT("Rim's channel"), found.Channel, 40);
    TestTrue(TEXT("Rim's default"), found.Default == FVector4f(0.5f, 1, 0, 1));
    TestEqual(TEXT("Rim's meaning"), found.Meaning, FString(TEXT("Rim light")));
    TestEqual(TEXT("Rim's lanes"), found.Lanes, FString(TEXT("x = width, y = power")));

    // A change that another thread notices first still reaches the shaders: the engine's cached text goes at the next use on
    // the game thread.
    auto source = FString{};
    TestTrue(TEXT("The project's file is a shader source"), LoadShaderSourceFile(TEXT("/LiberaProject/studio.ush"), GMaxRHIShaderPlatform, &source, nullptr));
    TestFalse(TEXT("unchanged"), source.Contains(TEXT("// noticed")));
    project.Write(project.Text + TEXT("// noticed\n"));
    const auto noticed = Async(EAsyncExecution::Thread, []
    {
        auto other = LiberaMaterialParameterList::FParameter{};
        return LiberaMaterialParameterList::Find(TEXT("studio.params/Rim"), other);
    }).Get();
    TestEqual(TEXT("Rim is found on another thread"), noticed, FString());
    TestEqual(TEXT("and on this one"), LiberaMaterialParameterList::Find(TEXT("studio.params/Rim"), found), FString());
    LoadShaderSourceFile(TEXT("/LiberaProject/studio.ush"), GMaxRHIShaderPlatform, &source, nullptr);
    TestTrue(TEXT("Shaders get the changed file"), source.Contains(TEXT("// noticed")));

    // Compile errors that name the parameter.
    AddExpectedError(TEXT("Failed to compile Material"), EAutomationExpectedErrorFlags::Contains, 0);
    AddExpectedError(TEXT("Material parameter studio.params/"), EAutomationExpectedErrorFlags::Contains, 0);
    TestEqual(TEXT("A known name compiles"), CompileErrors(TEXT("studio.params/Glow")), FString());
    const auto unknown = CompileErrors(TEXT("studio.params/Nothing"));
    TestTrue(*(TEXT("An unknown name is a compile error naming it: ") + unknown), unknown.Contains(TEXT("studio.params/Nothing is not in")));
    const auto missing = CompileErrors(TEXT("nobody.params/Glow"));
    TestTrue(*(TEXT("A missing file is a compile error naming it: ") + missing),
        missing.Contains(TEXT("nobody.params/Glow")) && missing.Contains(TEXT("nobody.ush")));

    // The check of a package. Each change of the file is seen at the next use.
    for (const auto* renderer : {TEXT("cpu-sprite"), TEXT("cpu-model"), TEXT("gpu-sprite"), TEXT("gpu-model")})
    {
        const auto path = FPaths::Combine(directory, FString(TEXT("parameters-")) + renderer + TEXT(".lfxp"));
        auto error = FString{};
        project.Write(project.Text);
        TestEqual(*FString::Printf(TEXT("%s plays with the project's file"), renderer), PlayOnce(path, error), ELiberaRuntimeResult::Ok);
        TestEqual(*FString::Printf(TEXT("%s: no error"), renderer), error, FString());
        project.Write(project.Text.Replace(TEXT("studio_Glow"), TEXT("studio_Glare")));
        TestNotEqual(*FString::Printf(TEXT("%s is refused when the file lacks a parameter"), renderer), PlayOnce(path, error), ELiberaRuntimeResult::Ok);
        TestTrue(*FString::Printf(TEXT("%s: the message names it: %s"), renderer, *error), error.Contains(TEXT("studio.params/Glow is not in")));
        project.Write(project.Text.Replace(TEXT("studio_Glow 36"), TEXT("studio_Glow 44")));
        TestNotEqual(*FString::Printf(TEXT("%s is refused when the file has it elsewhere"), renderer), PlayOnce(path, error), ELiberaRuntimeResult::Ok);
        TestTrue(*FString::Printf(TEXT("%s: the message names both channels: %s"), renderer, *error),
            error.Contains(TEXT("studio.params/Glow")) && error.Contains(TEXT("44")) && error.Contains(TEXT("36")));
        project.Delete();
        TestNotEqual(*FString::Printf(TEXT("%s is refused without the file"), renderer), PlayOnce(path, error), ELiberaRuntimeResult::Ok);
        TestTrue(*FString::Printf(TEXT("%s: the message names the parameter and the file: %s"), renderer, *error),
            error.Contains(TEXT("studio.params/Glow")) && error.Contains(TEXT("studio.ush")));
        const auto plain = FPaths::Combine(directory, FString(TEXT("plain-")) + renderer + TEXT(".lfxp"));
        TestEqual(*FString::Printf(TEXT("plain %s needs no file"), renderer), PlayOnce(plain, error), ELiberaRuntimeResult::Ok);
    }
    project.Write(project.Text);
    return !HasAnyErrors();
}
#endif
#endif
