// #308: an effect played while its material still compiles shows the engine's default material, and must show its own as
// soon as that is compiled, without being played again and without any update of the primitive. Each kind of scene
// primitive an effect draws with (instanced: sprites and models on either path; one mesh: direct draws; mesh sections:
// ribbons and surfaces) is registered with a new material, drawn while that compiles, and drawn again after.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "LiberaNativeRenderRhiTestSupport.h"
#include "LiberaTestSkip.h"
#include "MaterialShared.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace LiberaCompilingMaterials
{
// Green, with source text no shader cache has seen: its shaders are compiled now, whatever ran before.
UMaterial* NewMaterial(EBlendMode blend)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    material->BlendMode = blend;
    material->TwoSided = true;
    material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
    auto* colour = NewObject<UMaterialExpressionCustom>(material);
    colour->OutputType = CMOT_Float3;
    colour->Inputs.Reset();
    colour->Code = FString::Printf(TEXT("return float3(0, 1, %u * 1e-13);"), GetTypeHash(FGuid::NewGuid()));
    material->GetExpressionCollection().AddExpression(colour);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, colour);
    material->PostEditChange();
    return material;
}

struct FCase
{
    const TCHAR* Name;
    EBlendMode Blend;
    bool bInstance; // drawn through a material instance, as every sprite is
    bool bGreenWhileCompiling = false;
    TStrongObjectPtr<UMaterialInterface> Material;
    TUniquePtr<FLiberaNativeInstancedMeshPrimitive> Instanced;
    TUniquePtr<FLiberaNativeMeshPrimitive> Mesh;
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
    using namespace LiberaCompilingMaterials;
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
    auto* owner = NewObject<ULiberaSpawnableComponent>(actor);
    owner->bAutoPlay = false;
    actor->AddInstanceComponent(owner);
    owner->RegisterComponent();

    FCase cases[]{{TEXT("instanced, opaque"), BLEND_Opaque, false}, {TEXT("instanced, opaque, material instance"), BLEND_Opaque, true},
        {TEXT("instanced, translucent, material instance"), BLEND_Translucent, true}, {TEXT("one mesh, opaque"), BLEND_Opaque, false},
        {TEXT("one mesh, translucent"), BLEND_Translucent, false}, {TEXT("mesh sections, opaque"), BLEND_Opaque, false}};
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
            created = item.Instanced->CreateWithInstances(*owner, cube, materials, {place}, {FLinearColor::White}, FTransform::Identity);
        }
        else if (index < 5)
        {
            item.Mesh = MakeUnique<FLiberaNativeMeshPrimitive>();
            created = item.Mesh->Create(*owner, cube, materials, place, 0, FGuid::NewGuid(), FGuid::NewGuid(), 0);
        }
        else
        {
            for (const auto& corner : {FVector3f(-50, 0, -50), FVector3f(50, 0, -50), FVector3f(50, 0, 50), FVector3f(-50, 0, 50)})
                item.Vertices.Emplace(corner, FVector3f(1, 0, 0), FVector3f(0, -1, 0), FVector2f::ZeroVector, FColor::White);
            item.Indices = {0, 1, 2, 0, 2, 3};
            item.Ribbon = MakeUnique<FLiberaNativeRibbonPrimitive>();
            created = item.Ribbon->Create(*owner, material, place) &&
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
        item.Mesh.Reset();
        item.Ribbon.Reset();
    }
    const TStrongObjectPtr<UMaterial> later(NewMaterial(BLEND_Opaque));
    GShaderCompilingManager->FinishAllCompilation();
    if (!TestTrue(TEXT("Drawn after removal"), CapturePixels(*world, capture, pixels))) return false;
    for (auto index = 0; index < count; ++index)
        TestFalse(*FString::Printf(TEXT("%s: removed"), cases[index].Name), isGreen(index));
    return true;
}
#endif
