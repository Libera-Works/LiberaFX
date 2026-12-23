#include "LiberaCpuSpriteAlphaCandidate.h"
#include "MaterialDomain.h"

#include "Materials/Material.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"

namespace
{
bool DirectInput(const FExpressionInput& input, const UClass* type, int32 output)
{
    auto* expression = input.Expression;
    if (!IsValid(expression) || expression->GetClass() != type ||
        input.OutputIndex != output)
    {
        return false;
    }
    const auto& outputs = expression->GetOutputs();
    if (!outputs.IsValidIndex(output))
    {
        return false;
    }
    const auto& expected = outputs[output];
    return input.Mask == expected.Mask && input.MaskR == expected.MaskR &&
        input.MaskG == expected.MaskG && input.MaskB == expected.MaskB &&
        input.MaskA == expected.MaskA;
}

bool AlphaInput(const FExpressionInput& input)
{
    if (!DirectInput(input, UMaterialExpressionVertexInterpolator::StaticClass(), 0))
    {
        return false;
    }
    const auto* interpolator = CastChecked<UMaterialExpressionVertexInterpolator>(input.Expression);
    if (!DirectInput(interpolator->Input, UMaterialExpressionPerInstanceCustomData::StaticClass(), 0))
    {
        return false;
    }
    const auto* alpha = CastChecked<UMaterialExpressionPerInstanceCustomData>(interpolator->Input.Expression);
    return alpha->DataIndex == 3 && !alpha->DefaultValue.IsConnected();
}

bool TextureAlphaInput(const FExpressionInput& input)
{
    if (!DirectInput(input, UMaterialExpressionTextureSampleParameter2D::StaticClass(), 4))
    {
        return false;
    }
    const auto* texture = CastChecked<UMaterialExpressionTextureSampleParameter2D>(input.Expression);
    return texture->ParameterName == TEXT("Texture") &&
        !texture->TextureObject.IsConnected();
}

bool OwnedExpression(const UMaterial& material, const UMaterialExpression* expression)
{
    for (const auto& entry : material.GetExpressions())
    {
        if (entry.Get() == expression && expression->Material == &material)
        {
            return true;
        }
    }
    return false;
}
}

bool LiberaInspectCpuSpriteAlphaCandidate(UMaterialInterface* material, FString& error)
{
    check(IsInGameThread());
    error.Reset();
    auto* base = Cast<UMaterial>(material);
    if (!IsValid(base) || base->GetMaterial() != base || base->MaterialDomain != MD_Surface ||
        base->BlendMode != BLEND_Translucent || !base->IsTwoSided() ||
        !base->GetShadingModels().HasOnlyShadingModel(MSM_Unlit) ||
        !base->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes) || base->bUseMaterialAttributes ||
        !base->GetEditorOnlyData())
    {
        error = TEXT("Candidate requires a two-sided unlit translucent base material with instanced static mesh usage and ordinary inputs.");
        return false;
    }
    auto functions = TArray<UMaterialFunctionInterface*>{};
    base->GetDependentFunctions(functions);
    if (!functions.IsEmpty())
    {
        error = TEXT("Material functions require independent dependency validation.");
        return false;
    }
    const auto& opacity = base->GetEditorOnlyData()->Opacity;
    if (opacity.UseConstant || !DirectInput(opacity, UMaterialExpressionMultiply::StaticClass(), 0))
    {
        error = TEXT("Opacity must multiply Texture alpha by interpolated instance alpha.");
        return false;
    }
    const auto* product = CastChecked<UMaterialExpressionMultiply>(opacity.Expression);
    if (!((TextureAlphaInput(product->A) && AlphaInput(product->B)) ||
          (TextureAlphaInput(product->B) && AlphaInput(product->A))))
    {
        error = TEXT("Opacity requires Texture alpha and vertex-interpolated PerInstanceCustomData index 3.");
        return false;
    }
    const auto& alphaInput = AlphaInput(product->A) ? product->A : product->B;
    const auto& textureInput = AlphaInput(product->A) ? product->B : product->A;
    const auto* interpolator = CastChecked<UMaterialExpressionVertexInterpolator>(alphaInput.Expression);
    if (!OwnedExpression(*base, product) || !OwnedExpression(*base, interpolator) ||
        !OwnedExpression(*base, interpolator->Input.Expression) ||
        !OwnedExpression(*base, textureInput.Expression))
    {
        error = TEXT("Opacity candidate expressions must belong to the selected base material.");
        return false;
    }
    // This function inspects only the alpha expression shape. Other material
    // outputs, resource identity, authority, shader compilation, cooked
    // lifetime and actual pixels require separate validation.
    return true;
}
