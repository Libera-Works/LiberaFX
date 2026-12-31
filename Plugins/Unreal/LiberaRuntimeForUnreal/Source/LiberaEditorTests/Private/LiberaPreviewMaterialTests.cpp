#if WITH_DEV_AUTOMATION_TESTS
#include "../Preview/LiberaEditorPreviewSessionDetail.h"
#include "LiberaScopeTestScene.h"
#include "LiberaTestSkip.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "TextureResource.h"

// #518: a model with the preview's own unlit material (builtin:unlit-color) is no part of the picture until the shaders are compiled. It
// was seen in the engine's grey stand-in before.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewMaterialTest, "Libera.Editor.PreviewMaterialReady",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPreviewMaterialTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaModelDrawFixture="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaModelDrawFixture"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The pictures need a real RHI."));
    auto* cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("The engine's cube"), cube)) return false;
    // The same colour in source text that no shader cache has seen: it is compiled now, whatever ran before.
    const TStrongObjectPtr<UMaterial> material(CreatePreviewColorMaterial());
    auto* colour = NewObject<UMaterialExpressionCustom>(material.Get());
    colour->OutputType = CMOT_Float3;
    colour->Inputs.Reset();
    auto input = FCustomInput{};
    input.InputName = TEXT("Tint");
    input.Input.Connect(0, material->GetEditorOnlyData()->EmissiveColor.Expression);
    colour->Inputs.Add(input);
    colour->Code = FString::Printf(TEXT("return Tint.rgb + %u * 1e-13;"), GetTypeHash(FGuid::NewGuid()) >> 1);
    material->GetExpressionCollection().AddExpression(colour);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, colour);
    material->PostEditChange();
    material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);

    auto scene = LiberaScopeTest::FScopeScene(*this);
    if (!scene.Load(directory, TEXT("Cube.lfxp"))) return false;
    scene.Effect->HostUnitsPerMetre = 1;
    scene.Effect->AssetBindings.Add({TEXT("/Game/LiberaFxSamples/Cube.Cube"), cube});
    scene.Effect->AssetBindings.Add({TEXT("builtin:unlit-color"), material.Get()});
    auto stage = LiberaScopeTest::FScopeView();
    stage.Open(scene, FVector(-400, 0, 0), FRotator::ZeroRotator);
    if (!scene.Play()) return false;
    scene.Step();
    auto pixels = TArray<FFloat16Color>{};
    const auto look = [&](int32& lit, int32& strange)
    {
        lit = strange = 0;
        scene.World->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        stage.View->CaptureScene();
        FlushRenderingCommands();
        if (!stage.Target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels)) return false;
        for (const auto& pixel : pixels)
        {
            const auto red = pixel.R.GetFloat(), blue = pixel.B.GetFloat();
            if (FMath::Max3(red, pixel.G.GetFloat(), blue) < 0.02f) continue;
            ++lit;
            strange += blue < 2 * red; // the graph's colour is a light blue
        }
        return true;
    };
    auto lit = 0, strange = 0;
    if (!TestTrue(TEXT("The first picture"), look(lit, strange))) return false;
    LiberaTestCapture::Save(TEXT("first"), LiberaScopeTest::Size, pixels);
    TestEqual(TEXT("Pixels in the first picture"), lit, 0);
    for (auto round = 0; round < 4; ++round)
    {
        LiberaScopeTest::WaitForShaders();
        if (!TestTrue(TEXT("A later picture"), look(lit, strange))) return false;
        TestEqual(TEXT("Pixels of another colour in a later picture"), strange, 0);
    }
    LiberaTestCapture::Save(TEXT("ready"), LiberaScopeTest::Size, pixels);
    TestTrue(*FString::Printf(TEXT("%d pixels when it is ready"), lit), lit > 500);
    return true;
}
#endif
