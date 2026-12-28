#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "LiberaCpuSpriteAlphaCandidate.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaCpuSpriteAlphaCandidateTest,
    "Libera.Runtime.Private.CpuSpriteAlphaCandidate",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaCpuSpriteAlphaCandidateTest::RunTest(const FString&)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage());
    material->MaterialDomain = MD_Surface;
    material->BlendMode = BLEND_Translucent;
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
    auto* texture = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    texture->ParameterName = TEXT("Texture");
    auto* alpha = NewObject<UMaterialExpressionPerInstanceCustomData>(material);
    alpha->DataIndex = 3;
    auto* interpolator = NewObject<UMaterialExpressionVertexInterpolator>(material);
    auto* product = NewObject<UMaterialExpressionMultiply>(material);
    auto* vertexColor = NewObject<UMaterialExpressionVertexColor>(material);
    for (auto* expression : {static_cast<UMaterialExpression*>(texture),
        static_cast<UMaterialExpression*>(alpha), static_cast<UMaterialExpression*>(interpolator),
        static_cast<UMaterialExpression*>(product), static_cast<UMaterialExpression*>(vertexColor)})
    {
        material->GetExpressionCollection().AddExpression(expression);
        expression->Material = material;
    }
    interpolator->Input.Connect(0, alpha);
    product->A.Connect(4, texture);
    product->B.Connect(0, interpolator);
    material->GetEditorOnlyData()->Opacity.Connect(0, product);
    auto error = FString{};
    TestTrue(TEXT("Interpolated instance alpha times texture alpha is a structural candidate"),
        LiberaInspectCpuSpriteAlphaCandidate(material, error));

    product->B.Connect(0, alpha);
    TestFalse(TEXT("Direct pixel custom data is not an accepted candidate"),
        LiberaInspectCpuSpriteAlphaCandidate(material, error));
    product->B.Connect(4, vertexColor);
    TestFalse(TEXT("VertexColor alpha is not instance custom data"),
        LiberaInspectCpuSpriteAlphaCandidate(material, error));
    product->B.Connect(0, interpolator);
    alpha->DataIndex = 2;
    TestFalse(TEXT("Wrong instance lane is rejected"), LiberaInspectCpuSpriteAlphaCandidate(material, error));
    alpha->DataIndex = 3;
    product->A.Connect(1, texture);
    TestFalse(TEXT("Texture red is not alpha"), LiberaInspectCpuSpriteAlphaCandidate(material, error));
    product->A.Connect(4, texture);
    texture->ParameterName = TEXT("OtherTexture");
    TestFalse(TEXT("Renderer's Texture parameter is required"), LiberaInspectCpuSpriteAlphaCandidate(material, error));
    texture->ParameterName = TEXT("Texture");
    material->BlendMode = BLEND_Additive;
    TestFalse(TEXT("Additive opacity alone cannot establish additive RGB behavior"),
        LiberaInspectCpuSpriteAlphaCandidate(material, error));
    material->BlendMode = BLEND_Translucent;
    material->GetEditorOnlyData()->Opacity.UseConstant = 1;
    TestFalse(TEXT("Constant opacity overrides the connected expression"),
        LiberaInspectCpuSpriteAlphaCandidate(material, error));
    return true;
}

#endif
