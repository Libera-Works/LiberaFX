// #308: an effect played while its material still compiles shows the engine's default material, and must show its own as
// soon as that is compiled, without being played again and without any update of the primitive. Each kind of scene
// primitive an effect draws with (instanced: sprites and models on either path; mesh sections: ribbons and
// surfaces) is registered with a new material, drawn while that compiles, and drawn again after.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "LiberaNativeRenderRhiTestSupport.h"
#include "LiberaEffectPlay.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestCapture.h"
#include "LiberaTestSkip.h"
#include "MaterialShared.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Procedural/LiberaSpriteMaterials.h"
#include "LiberaCompilingMaterials.h"
#include "Render/LiberaDecalPool.h"
#include "Render/LiberaPostProcessController.h"
#include "MaterialDomain.h"
#include "UObject/Package.h"

namespace LiberaCompilingMaterialTests
{
// Green, in source text no shader cache has seen: what uses it is compiled now, whatever ran before.
UMaterialExpressionCustom* NewGreen(UMaterial& material)
{
    auto* colour = NewObject<UMaterialExpressionCustom>(&material);
    colour->OutputType = CMOT_Float3;
    colour->Inputs.Reset();
    colour->Code = FString::Printf(TEXT("return float3(0, 1, %u * 1e-13);"), GetTypeHash(FGuid::NewGuid()) >> 1); // never negative
    material.GetExpressionCollection().AddExpression(colour);
    return colour;
}

UMaterial* NewMaterial(EBlendMode blend)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    material->BlendMode = blend;
    material->TwoSided = true;
    material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, NewGreen(*material));
    if (blend == BLEND_Masked)
    {
        auto* all = NewObject<UMaterialExpressionCustom>(material);
        all->OutputType = CMOT_Float1;
        all->Inputs.Reset();
        all->Code = TEXT("return Parameters.SvPosition.x < 0 ? 0 : 1;"); // everywhere, which the compiler cannot know
        material->GetExpressionCollection().AddExpression(all);
        material->GetEditorOnlyData()->OpacityMask.Connect(0, all);
    }
    material->PostEditChange();
    return material;
}

// An effect on an actor of its own that does not play yet.
ULiberaEffectComponent* NewEffect(UWorld& world)
{
    auto* actor = world.SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* effect = NewObject<ULiberaEffectComponent>(actor);
    effect->bAutoPlay = false;
    actor->AddInstanceComponent(effect);
    return effect;
}

struct FCase
{
    const TCHAR* Name;
    EBlendMode Blend;
    bool bInstance; // drawn through a material instance, as every sprite is
    bool bGreenWhileCompiling = false;
    TStrongObjectPtr<UMaterialInterface> Material;
    TUniquePtr<FLiberaNativeInstancedMeshPrimitive> Instanced;
    TUniquePtr<FLiberaNativeRibbonPrimitive> Ribbon;
    TArray<FDynamicMeshVertex> Vertices;
    TArray<uint32> Indices;
    FRenderCommandFence Upload;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaCompilingMaterialTest, "Libera.Render.CompilingMaterial",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaCompilingMaterialTest::RunTest(const FString&)
{
    using namespace LiberaCompilingMaterialTests;
    using namespace LiberaNativeRenderRhiTests;
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"));
        return true;
    }
    auto* world = CreateWorld(*this, TEXT("LiberaCompilingMaterialWorld"));
    auto* cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!world || !TestNotNull(TEXT("The engine's cube"), cube)) return false;
    ON_SCOPE_EXIT
    {
        DestroyWorld(world);
        FlushRenderingCommands();
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* owner = NewObject<ULiberaEffectComponent>(actor);
    owner->bAutoPlay = false;
    actor->AddInstanceComponent(owner);
    owner->RegisterComponent();

    FCase cases[]{{TEXT("instanced, opaque"), BLEND_Opaque, false}, {TEXT("instanced, opaque, material instance"), BLEND_Opaque, true},
        {TEXT("instanced, translucent, material instance"), BLEND_Translucent, true},
        {TEXT("mesh sections, opaque"), BLEND_Opaque, false}};
    constexpr auto count = int32(UE_ARRAY_COUNT(cases));
    // The camera looks along +Y from 400 away with a 90 degree view: 400 to each side, -X on the right.
    const auto column = [](int32 index) { return (index - (count - 1) * 0.5) * 120.0; };
    for (auto index = 0; index < count; ++index)
    {
        auto& item = cases[index];
        UMaterialInterface* material = NewMaterial(item.Blend);
        if (item.bInstance) material = UMaterialInstanceDynamic::Create(material, GetTransientPackage());
        item.Material.Reset(material);
        auto materials = TArray<TObjectPtr<UMaterialInterface>>{material};
        const auto place = FTransform(FQuat::Identity, FVector(column(index), 0, 0), FVector(0.6));
        auto created = false;
        if (index < 3)
        {
            item.Instanced = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
            created = item.Instanced->CreateWithInstances(*owner->GetPlay(), cube, materials, {place}, {FLinearColor::White}, FTransform::Identity);
        }
        else
        {
            for (const auto& corner : {FVector3f(-50, 0, -50), FVector3f(50, 0, -50), FVector3f(50, 0, 50), FVector3f(-50, 0, 50)})
                item.Vertices.Emplace(corner, FVector3f(1, 0, 0), FVector3f(0, -1, 0), FVector2f::ZeroVector, FColor::White);
            item.Indices = {0, 1, 2, 0, 2, 3};
            item.Ribbon = MakeUnique<FLiberaNativeRibbonPrimitive>();
            created = item.Ribbon->Create(*owner->GetPlay(), material, place) &&
                item.Ribbon->SetGeometry(item.Vertices, item.Indices, item.Upload, place);
        }
        if (!TestTrue(*FString::Printf(TEXT("%s: registered"), item.Name), created)) return false;
    }

    auto capture = CreateCapture(*world, FVector::ZeroVector, 400.0);
    // As a game's view: without lighting the engine makes every draw command anew each frame, and nothing could go stale.
    capture.Component->ShowFlags.SetLighting(true);
    auto pixels = TArray<FColor>{};
    const auto shown = [&](int32 index) { return pixels[128 * 256 + FMath::RoundToInt32(128 - column(index) * 0.32)]; };
    // Its own colour, whatever the exposure: the default material is grey, or black without lights.
    const auto isGreen = [&](int32 index)
    {
        const auto pixel = shown(index);
        return pixel.G > 50 && pixel.G > 2 * FMath::Max(pixel.R, pixel.B);
    };
    if (!TestTrue(TEXT("Drawn while the materials compile"), CapturePixels(*world, capture, pixels))) return false;
    for (auto index = 0; index < count; ++index) cases[index].bGreenWhileCompiling = isGreen(index);
    LiberaTestCapture::Save(TEXT("compiling"), capture.Target, pixels);
    // Nothing of the effect runs from here on. A pass that is drawn for the first time asks for its shaders then: a few
    // rounds of compiling and drawing.
    for (auto round = 0; round < 4; ++round)
    {
        GShaderCompilingManager->FinishAllCompilation();
        if (!TestTrue(TEXT("Drawn after compiling"), CapturePixels(*world, capture, pixels))) return false;
    }
    LiberaTestCapture::Save(TEXT("compiled"), capture.Target, pixels);
    for (auto index = 0; index < count; ++index)
    {
        const auto& item = cases[index];
        AddInfo(FString::Printf(TEXT("%s: %s"), item.Name, *shown(index).ToString()));
        TestFalse(*FString::Printf(TEXT("%s: the test draws it before its material is compiled"), item.Name), item.bGreenWhileCompiling);
        TestTrue(*FString::Printf(TEXT("%s: shows its own material once that is compiled"), item.Name), isGreen(index));
    }
    // A primitive that is gone no longer listens.
    for (auto& item : cases)
    {
        item.Upload.Wait();
        item.Instanced.Reset();
        item.Ribbon.Reset();
    }
    const TStrongObjectPtr<UMaterial> later(NewMaterial(BLEND_Opaque));
    GShaderCompilingManager->FinishAllCompilation();
    if (!TestTrue(TEXT("Drawn after removal"), CapturePixels(*world, capture, pixels))) return false;
    for (auto index = 0; index < count; ++index)
        TestFalse(*FString::Printf(TEXT("%s: removed"), cases[index].Name), isGreen(index));
    return true;
}

// #493: an effect whose material still compiles says so in its statistics and, once a material, in the log; and no more when
// the shaders are there. Fixture: material-parameters/plain-cpu-sprite.lfxp, a CPU sprite with an Engine Material.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaCompilingMaterialToldTest, "Libera.Render.CompilingMaterialTold",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaCompilingMaterialToldTest::RunTest(const FString&)
{
    using namespace LiberaCompilingMaterialTests;
    using namespace LiberaNativeRenderRhiTests;
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMaterialParameterFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaMaterialParameterFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
        return LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"));
    auto* world = CreateWorld(*this, TEXT("LiberaCompilingToldWorld"));
    if (!world) return false;
    ON_SCOPE_EXIT
    {
        DestroyWorld(world);
        FlushRenderingCommands();
    };
    auto bytes = TArray<uint8>{};
    const TStrongObjectPtr<ULiberaSpawnableAsset> package(NewObject<ULiberaSpawnableAsset>());
    if (!TestTrue(TEXT("Read plain-cpu-sprite.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("plain-cpu-sprite.lfxp")))) ||
        !TestEqual(TEXT("Accept the package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    GShaderCompilingManager->FinishAllCompilation();
    const TStrongObjectPtr<UMaterial> material(NewMaterial(BLEND_Translucent));
    auto* effect = NewEffect(*world);
    effect->Package = package.Get();
    effect->AssetBindings.Add({TEXT("/Game/LiberaTests/M_Parameters"), material.Get()});
    effect->RegisterComponent();
    const auto played = effect->Play();
    if (!TestEqual(*(TEXT("Plays: ") + effect->LastError), played, ELiberaRuntimeResult::Ok)) return false;

    struct FHeard final : FOutputDevice
    {
        explicit FHeard(const FString& name) : Name(name) { GLog->AddOutputDevice(this); }
        ~FHeard() { GLog->RemoveOutputDevice(this); }
        virtual void Serialize(const TCHAR* text, ELogVerbosity::Type, const FName&) override
        {
            const auto line = FString(text);
            if (!line.Contains(TEXT("LIBERA FX")) || !line.Contains(Name)) return;
            Compiles += line.Contains(TEXT("still compiles"));
            Ready += line.Contains(TEXT("LIBERA FX: the shaders of")); // the first line speaks of "ready" too
        }
        FString Name;
        int32 Compiles = 0, Ready = 0;
    };
    FHeard heard(material->GetPathName());
    const auto told = [&]
    {
        auto statistics = FLiberaEffectStatistics{};
        return effect->GetStatistics(statistics) ? statistics.CompilingMaterials : TArray<FString>{TEXT("no statistics")};
    };
    const auto step = [&]
    {
        FPlatformProcess::Sleep(0.3f); // it looks four times a second
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        GLog->Flush();
    };
    // The engine compiles on demand: the first picture asks for the shaders.
    auto capture = CreateCapture(*world, FVector::ZeroVector, 400.0);
    auto pixels = TArray<FColor>{};
    for (auto frame = 0; frame < 100; ++frame) StepFrame(*world, *effect, 1.0f / 60); // a particle a second: the first one is there
    if (!TestTrue(TEXT("Drawn while the material compiles"), CapturePixels(*world, capture, pixels))) return false;
    TestTrue(TEXT("The material still compiles when the test looks"), material->IsCompiling());
    TestTrue(TEXT("The statistics name the material"), told() == TArray<FString>{material->GetPathName()});
    step();
    TestTrue(TEXT("The log names it once"), heard.Compiles == 1 && heard.Ready == 0);
    GShaderCompilingManager->FinishAllCompilation();
    TestTrue(TEXT("Nothing is left in the statistics"), told().IsEmpty());
    step();
    step();
    TestTrue(*FString::Printf(TEXT("The log says once that it is ready (%d, %d)"), heard.Compiles, heard.Ready), heard.Compiles == 1 && heard.Ready == 1);
    effect->Stop();
    return true;
}

// #505: LIBERA's alpha and additive materials get their shaders when something is first drawn with them: an effect shows
// nothing, then its picture, and never the engine's grey. An opaque or masked one asks for all of its shaders when it is
// loaded, and #518 is not drawn before they are there; nor is a decal. An unattended run asks for everything at the start, so
// the test switches Libera.Materials.OnDemand for itself. Fixture: as above.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMaterialsOnDemandTest, "Libera.Render.MaterialsOnDemand",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaMaterialsOnDemandTest::RunTest(const FString&)
{
    using namespace LiberaCompilingMaterialTests;
    using namespace LiberaNativeRenderRhiTests;
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMaterialParameterFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaMaterialParameterFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
        return LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"));
    auto* setting = IConsoleManager::Get().FindConsoleVariable(TEXT("Libera.Materials.OnDemand"));
    auto* cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* world = CreateWorld(*this, TEXT("LiberaMaterialsOnDemandWorld"));
    if (!TestNotNull(TEXT("The setting"), setting) || !TestNotNull(TEXT("The engine's cube"), cube) || !world) return false;
    const auto before = setting->GetInt();
    setting->Set(1, ECVF_SetByCode);
    ON_SCOPE_EXIT
    {
        setting->Set(before, ECVF_SetByCode);
        DestroyWorld(world);
        FlushRenderingCommands();
    };
    GShaderCompilingManager->FinishAllCompilation();
    auto capture = CreateCapture(*world, FVector::ZeroVector, 400.0);
    capture.Component->ShowFlags.SetLighting(true); // as a game's view
    auto pixels = TArray<FColor>{};
    // Seen at all, and seen in another colour than green.
    const auto count = [&](int32& lit, int32& strange)
    {
        lit = strange = 0;
        if (!CapturePixels(*world, capture, pixels)) return false;
        for (const auto& pixel : pixels)
        {
            const auto seen = pixel.R > 12 || pixel.G > 12 || pixel.B > 12;
            lit += seen;
            strange += seen && pixel.G <= 2 * FMath::Max(pixel.R, pixel.B);
        }
        return true;
    };
    auto lit = 0, strange = 0;

    // A cube (sprites and models) and a surface (ribbons, shapes and metaballs) with a green material of each kind, prepared as
    // the editor prepares a shipped one.
    for (const auto surface : {false, true})
    for (const auto blend : {BLEND_Translucent, BLEND_Additive, BLEND_Opaque, BLEND_Masked})
    {
        const auto name = UEnum::GetValueAsString(blend) + (surface ? TEXT(", a surface") : TEXT(", a cube"));
        const TStrongObjectPtr<UMaterial> material(NewMaterial(blend));
        LiberaCompilingMaterials::PrepareMaster(*material);
        auto* owner = NewEffect(*world);
        owner->RegisterComponent();
        auto materials = TArray<TObjectPtr<UMaterialInterface>>{material.Get()};
        FLiberaNativeInstancedMeshPrimitive primitive;
        FLiberaNativeRibbonPrimitive ribbon;
        auto vertices = TArray<FDynamicMeshVertex>{};
        for (const auto& corner : {FVector3f(-50, 0, -50), FVector3f(50, 0, -50), FVector3f(50, 0, 50), FVector3f(-50, 0, 50)})
            vertices.Emplace(corner, FVector3f(1, 0, 0), FVector3f(0, -1, 0), FVector2f::ZeroVector, FColor::White);
        auto indices = TArray<uint32>{0, 1, 2, 0, 2, 3};
        auto upload = FRenderCommandFence{};
        ON_SCOPE_EXIT { upload.Wait(); };
        if (!TestTrue(name + TEXT(": registered"), surface
                ? ribbon.Create(*owner->GetPlay(), material.Get(), FTransform::Identity) && ribbon.SetGeometry(vertices, indices, upload, FTransform::Identity)
                : primitive.CreateWithInstances(*owner->GetPlay(), cube, materials, {FTransform::Identity}, {FLinearColor::White}, FTransform::Identity)) ||
            !TestTrue(name + TEXT(": the first picture"), count(lit, strange))) return false;
        const auto middle = [&] { return pixels[128 * 256 + 128].ToString(); };
        TestTrue(*FString::Printf(TEXT("%s: %d pixels in the first picture, the middle %s"), *name, lit, *middle()), lit == 0);
        TestEqual(*(name + TEXT(": pixels of another colour in the first picture")), strange, 0);
        for (auto round = 0; round < 4; ++round)
        {
            GShaderCompilingManager->FinishAllCompilation();
            if (!TestTrue(name + TEXT(": a later picture"), count(lit, strange))) return false;
            TestEqual(*(name + TEXT(": pixels of another colour in a later picture")), strange, 0);
        }
        TestEqual(*(name + TEXT(": compile errors")),
            FString::Join(material->GetMaterialResource(GMaxRHIShaderPlatform)->GetCompileErrors(), TEXT("\n")), FString());
        TestTrue(*FString::Printf(TEXT("%s: %d pixels when it is ready, the middle %s"), *name, lit, *middle()), lit > 500);
        AddInfo(FString::Printf(TEXT("%s: the middle %s when it is ready"), *name, *middle()));
    }
    if (!TestTrue(TEXT("Nothing is left of the cubes and surfaces"), count(lit, strange) && lit == 0)) return false;

    // A decal on a grey wall, in the base colours: its own is green, the engine's default decal leaves a black box there.
    // Shown once, as by an effect that is paused: only the ticker runs.
    {
        const auto constant = [](UMaterial& material, float value)
        {
            auto* node = NewObject<UMaterialExpressionConstant>(&material);
            node->R = value;
            material.GetExpressionCollection().AddExpression(node);
            return node;
        };
        const TStrongObjectPtr<UMaterial> grey(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
        grey->GetEditorOnlyData()->BaseColor.Connect(0, constant(*grey, 0.5f));
        grey->PostEditChange();
        grey->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
        auto* wall = world->SpawnActor<AStaticMeshActor>(FVector(0, 50, 0), FRotator::ZeroRotator);
        wall->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        wall->GetStaticMeshComponent()->SetStaticMesh(cube); // its front is at y = 0
        wall->SetActorScale3D(FVector(6, 1, 6));
        wall->GetStaticMeshComponent()->SetMaterial(0, grey.Get());
        capture.Component->CaptureSource = ESceneCaptureSource::SCS_BaseColor;
        for (auto round = 0; round < 4; ++round)
        {
            if (!TestTrue(TEXT("The wall"), CapturePixels(*world, capture, pixels))) return false;
            GShaderCompilingManager->FinishAllCompilation();
        }
        const auto bare = pixels;
        const auto greyness = bare[128 * 256 + 128];
        if (!TestTrue(TEXT("The wall is grey"), greyness.R > 60 && greyness.R == greyness.G && greyness.G == greyness.B)) return false;
        // Not the bare wall any more, and of these, not green.
        const auto look = [&](int32& changed, int32& wrong)
        {
            changed = wrong = 0;
            if (!CapturePixels(*world, capture, pixels)) return false;
            for (auto index = 0; index < pixels.Num(); ++index)
            {
                const auto &now = pixels[index], &old = bare[index];
                const auto other = FMath::Max3(FMath::Abs(now.R - old.R), FMath::Abs(now.G - old.G), FMath::Abs(now.B - old.B)) > 4;
                changed += other;
                wrong += other && now.G <= 2 * FMath::Max(now.R, now.B);
            }
            return true;
        };

        // The engine's default decal, which Unreal draws in place of one that is not ready, once its own shaders are there.
        {
            FLiberaDecalPool standard(*NewEffect(*world)->GetOwner());
            auto* decal = standard.At(0, UMaterial::GetDefaultMaterial(MD_DeferredDecal));
            if (!TestNotNull(TEXT("The engine's default decal"), decal)) return false;
            decal->SetWorldLocationAndRotation(FVector::ZeroVector, FRotator(0, 90, 0));
            decal->DecalSize = FVector(20, 100, 100);
            standard.Show(1, true);
            for (auto round = 0; round < 4; ++round)
            {
                if (!TestTrue(TEXT("The engine's default decal: a picture"), look(lit, strange))) return false;
                GShaderCompilingManager->FinishAllCompilation();
            }
        }
        if (!TestTrue(TEXT("The default decal is gone"), look(lit, strange) && lit == 0)) return false;

        const TStrongObjectPtr<UMaterial> material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
        material->MaterialDomain = MD_DeferredDecal;
        material->BlendMode = BLEND_Translucent;
        material->GetEditorOnlyData()->BaseColor.Connect(0, NewGreen(*material));
        material->GetEditorOnlyData()->Opacity.Connect(0, constant(*material, 1));
        material->PostEditChange();
        LiberaCompilingMaterials::PrepareMaster(*material);
        const TStrongObjectPtr<UMaterialInstanceDynamic> instance(UMaterialInstanceDynamic::Create(material.Get(), GetTransientPackage())); // as MakeDecalMaterial
        FLiberaDecalPool decals(*NewEffect(*world)->GetOwner());
        auto* decal = decals.At(0, instance.Get());
        if (!TestNotNull(TEXT("A decal"), decal)) return false;
        decal->SetWorldLocationAndRotation(FVector::ZeroVector, FRotator(0, 90, 0)); // along +Y, into the wall
        decal->DecalSize = FVector(20, 100, 100);
        decals.Show(1, true);
        TestTrue(TEXT("A decal: its shaders are still compiled"), LiberaCompilingMaterials::IsHeldBack(instance.Get(), GMaxRHIFeatureLevel));
        TestFalse(TEXT("A decal: the preview of the mobile renderer does not wait"), LiberaCompilingMaterials::IsHeldBack(instance.Get(), ERHIFeatureLevel::ES3_1));
        const auto middle = [&] { return pixels[128 * 256 + 128].ToString(); };
        if (!TestTrue(TEXT("A decal: the first picture"), look(lit, strange))) return false;
        LiberaTestCapture::Save(TEXT("decal-first"), 256, pixels);
        TestEqual(*FString::Printf(TEXT("A decal: pixels in the first picture, the middle %s"), *middle()), lit, 0);
        for (auto round = 0; round < 4; ++round)
        {
            GShaderCompilingManager->FinishAllCompilation();
            FTSTicker::GetCoreTicker().Tick(0.1f);
            if (!TestTrue(TEXT("A decal: a later picture"), look(lit, strange))) return false;
            TestEqual(*FString::Printf(TEXT("A decal: pixels of another colour in a later picture, the middle %s"), *middle()), strange, 0);
        }
        TestTrue(*FString::Printf(TEXT("A decal: %d pixels when it is ready, the middle %s"), lit, *middle()), lit > 500);
        LiberaTestCapture::Save(TEXT("decal-ready"), 256, pixels);
        AddInfo(FString::Printf(TEXT("A decal: %d pixels, the middle %s when it is ready"), lit, *middle()));
        // Hidden while it waited: it stays hidden.
        decals.Show(0, false);
        FTSTicker::GetCoreTicker().Tick(0.1f);
        TestTrue(TEXT("A decal: hidden"), look(lit, strange) && lit == 0);
        wall->Destroy();
        capture.Component->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
    }

    auto* camera = NewObject<UCameraComponent>(capture.Actor);
    camera->SetWorldTransform(capture.Actor->GetActorTransform());
    camera->RegisterComponent();
    // An effect with the shipped sprite materials, each a copy that adds green.
    auto bytes = TArray<uint8>{};
    const TStrongObjectPtr<ULiberaSpawnableAsset> package(NewObject<ULiberaSpawnableAsset>());
    if (!TestTrue(TEXT("Read plain-cpu-sprite.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("plain-cpu-sprite.lfxp")))) ||
        !TestEqual(TEXT("Accept the package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    for (const auto additive : {false, true})
    {
        const auto name = FString(additive ? TEXT("The additive sprite") : TEXT("The alpha sprite"));
        auto error = FString{};
        auto* shipped = Cast<UMaterial>(LiberaSpriteMaterials::Default(additive, error));
        if (!TestNotNull(*(name + TEXT(" is shipped: ") + error), shipped)) return false;
        const TStrongObjectPtr<UMaterial> material(DuplicateObject<UMaterial>(shipped, GetTransientPackage()));
        auto* sum = NewObject<UMaterialExpressionAdd>(material.Get());
        material->GetExpressionCollection().AddExpression(sum);
        auto& emissive = material->GetEditorOnlyData()->EmissiveColor;
        sum->A.Connect(emissive.OutputIndex, emissive.Expression);
        sum->B.Connect(0, NewGreen(*material)); // the fixture's particle is black
        emissive.Connect(0, sum);
        material->PostEditChange();
        LiberaCompilingMaterials::PrepareMaster(*material);
        auto* effect = NewEffect(*world);
        effect->Package = package.Get();
        effect->EffectCameraOverride = camera;
        effect->AssetBindings.Add({TEXT("/Game/LiberaTests/M_Parameters"), material.Get()});
        effect->RegisterComponent();
        const auto played = effect->Play();
        if (!TestEqual(*(name + TEXT(" plays: ") + effect->LastError), played, ELiberaRuntimeResult::Ok)) return false;
        const auto step = [&](float seconds)
        {
            effect->TickComponent(seconds, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, seconds); // the sprites of a world are drawn together
        };
        for (auto frame = 0; frame < 100; ++frame) step(1.0f / 60); // a particle a second: the first one is there
        if (!TestTrue(name + TEXT(": the first picture"), count(lit, strange))) return false;
        TestEqual(*(name + TEXT(": pixels in the first picture")), lit, 0);
        auto statistics = FLiberaEffectStatistics{};
        TestTrue(name + TEXT(": the statistics name its material"), effect->GetStatistics(statistics) &&
            statistics.CompilingMaterials == TArray<FString>{material->GetPathName()});
        for (auto round = 0; round < 4; ++round)
        {
            GShaderCompilingManager->FinishAllCompilation();
            step(0);
            if (!TestTrue(name + TEXT(": a later picture"), count(lit, strange))) return false;
            TestEqual(*(name + TEXT(": pixels of another colour in a later picture")), strange, 0);
        }
        TestTrue(*FString::Printf(TEXT("%s: %d pixels when it is ready"), *name, lit), lit > 100);
        effect->Stop();
        effect->GetOwner()->Destroy();
        world->SendAllEndOfFrameUpdates();
    }
    return true;
}

// #518: a material of the post process that is not ready is no part of the picture; Unreal would put its own default one on the whole
// screen. A Post Process Controller gives it to the view when its shaders are there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPostProcessReadyTest, "Libera.Render.PostProcessReady",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPostProcessReadyTest::RunTest(const FString&)
{
    using namespace LiberaCompilingMaterialTests;
    using namespace LiberaNativeRenderRhiTests;
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
        return LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"));
    auto* cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* world = CreateWorld(*this, TEXT("LiberaPostProcessReadyWorld"));
    if (!TestNotNull(TEXT("The engine's cube"), cube) || !world) return false;
    ON_SCOPE_EXIT
    {
        DestroyWorld(world);
        FlushRenderingCommands();
    };
    // A grey cube on black; the material of the post process makes the whole screen green.
    const TStrongObjectPtr<UMaterial> grey(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
    grey->SetShadingModel(MSM_Unlit);
    auto* half = NewObject<UMaterialExpressionConstant>(grey.Get());
    half->R = 0.5f;
    grey->GetExpressionCollection().AddExpression(half);
    grey->GetEditorOnlyData()->EmissiveColor.Connect(0, half);
    grey->PostEditChange();
    grey->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
    auto* actor = world->SpawnActor<AStaticMeshActor>();
    actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    actor->GetStaticMeshComponent()->SetStaticMesh(cube);
    actor->GetStaticMeshComponent()->SetMaterial(0, grey.Get());
    actor->SetActorScale3D(FVector(3));
    auto capture = CreateCapture(*world, FVector::ZeroVector, 400.0);
    capture.Component->ShowFlags.SetPostProcessing(true);
    capture.Component->ShowFlags.SetPostProcessMaterial(true);
    capture.Component->ShowFlags.SetTemporalAA(false);
    capture.Component->ShowFlags.SetBloom(false);
    capture.Component->bAlwaysPersistRenderingState = true; // the exposure of the pictures is one
    capture.Component->PostProcessBlendWeight = 1;
    capture.Component->PostProcessSettings.bOverride_AutoExposureMethod = true;
    capture.Component->PostProcessSettings.AutoExposureMethod = AEM_Manual;
    capture.Component->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    capture.Component->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
    auto pixels = TArray<FColor>{};
    for (auto round = 0; round < 4; ++round)
    {
        if (!TestTrue(TEXT("The cube"), CapturePixels(*world, capture, pixels))) return false;
        GShaderCompilingManager->FinishAllCompilation();
    }
    const auto bare = pixels;
    // The engine's dither makes one channel a step darker in one picture of eight: 217, 218, 218.
    const auto middle = bare[128 * 256 + 128];
    const auto isGrey = FMath::Max3(middle.R, middle.G, middle.B) - FMath::Min3(middle.R, middle.G, middle.B) <= 2;
    if (!TestTrue(*FString::Printf(TEXT("The cube is grey (%s)"), *middle.ToString()), middle.R > 60 && isGrey)) return false;
    const auto look = [&](int32& changed, int32& wrong)
    {
        changed = wrong = 0;
        if (!CapturePixels(*world, capture, pixels)) return false;
        for (auto index = 0; index < pixels.Num(); ++index)
        {
            const auto &now = pixels[index], &old = bare[index];
            const auto other = FMath::Max3(FMath::Abs(now.R - old.R), FMath::Abs(now.G - old.G), FMath::Abs(now.B - old.B)) > 24; // the picture has a noise
            changed += other;
            wrong += other && now.G <= 2 * FMath::Max(now.R, now.B);
        }
        return true;
    };
    const auto places = [&] { return FString::Printf(TEXT("the middle %s, a corner %s"), *pixels[128 * 256 + 128].ToString(), *pixels[8 * 256 + 8].ToString()); };

    const TStrongObjectPtr<UMaterial> material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
    material->MaterialDomain = MD_PostProcess;
    material->BlendableLocation = BL_SceneColorBeforeDOF;
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, NewGreen(*material));
    material->PostEditChange();
    auto* controller = world->SpawnActor<ALiberaPostProcessController>();
    if (!TestNotNull(TEXT("The Controller"), controller)) return false;
    controller->Materials.Reset();
    auto changed = 0, wrong = 0;
    if (!TestTrue(TEXT("The picture with a Controller"), look(changed, wrong))) return false;
    TestEqual(*FString::Printf(TEXT("Pixels that a Controller without a material changes (%s)"), *places()), changed, 0);
    controller->Materials = {material.Get()}; // it reads no module, so every view gets it
    if (!TestTrue(TEXT("The first picture"), look(changed, wrong))) return false;
    LiberaTestCapture::Save(TEXT("post-process-first"), 256, pixels);
    TestEqual(*FString::Printf(TEXT("Pixels that changed in the first picture (%s)"), *places()), changed, 0);
    for (auto round = 0; round < 4; ++round)
    {
        GShaderCompilingManager->FinishAllCompilation();
        if (!TestTrue(TEXT("A later picture"), look(changed, wrong))) return false;
        TestEqual(*FString::Printf(TEXT("Pixels of another colour in a later picture (%s)"), *places()), wrong, 0);
    }
    LiberaTestCapture::Save(TEXT("post-process-ready"), 256, pixels);
    TestEqual(*FString::Printf(TEXT("Pixels that changed when it is ready (%s)"), *places()), changed, pixels.Num());
    return true;
}
#endif
