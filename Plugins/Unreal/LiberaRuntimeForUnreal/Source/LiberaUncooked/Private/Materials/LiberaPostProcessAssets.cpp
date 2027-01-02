#include "LiberaMaterialGraph.h"
#include "LiberaPostProcessMaterials.h"
#include "Engine/BlendableInterface.h"
#include "Engine/Texture2D.h"
#include "MaterialDomain.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"

// #526: the materials of the screen: Content/PostProcess/M_Libera<Module> and its instance MI_Libera<Module>.
namespace LiberaShippedMaterials
{
using namespace liberafx::post_process;
using namespace LiberaPostProcessMaterials;

static const TCHAR* PostProcessFolder = TEXT("/LiberaRuntimeForUnreal/PostProcess/");
struct FShipped { Module Number; const TCHAR* Name; const TCHAR* Code; };
// Light: what a 1 in the picture stands for in the light after exposure. Before tone mapping the picture is the scene's own light.
#define LIBERA_POST_LIGHT TEXT("\n#if POST_PROCESS_MATERIAL_BEFORE_TONEMAP && !POST_PROCESS_DISABLE_PRE_EXPOSURE_SCALE\nfloat light = View.PreExposure;\n#else\nfloat light = 1;\n#endif\n")
static const FShipped List[] = {
    {Module::Distortion, TEXT("Distortion"), TEXT("float4 here = Texture2DSampleLevel(LiberaDistortion, LiberaDistortionSampler, GetViewportUV(Parameters), 0);\nfloat2 from = LiberaPostDistortionFrom(GetViewportUV(Parameters), here.rg * LiberaDistortionStrength);\nreturn LiberaPostDistortion(GetViewportUV(Parameters), from, here.b, Texture2DSampleLevel(LiberaDistortion, LiberaDistortionSampler, from, 0).b);")},
    {Module::RadialBlur, TEXT("RadialBlur"), TEXT("return LiberaPostRadialBlurAlong(GetViewportUV(Parameters), GetViewportUV(Parameters) * View.ViewSizeAndInvSize.xy, Texture2DSampleLevel(LiberaRadialBlur, LiberaRadialBlurSampler, GetViewportUV(Parameters), 0), LiberaRadialBlurLook.x, LiberaRadialBlurLook.y, float3(0.01, 0, 1));")},
    {Module::ChromaticAberration, TEXT("ChromaticAberration"), TEXT("return LiberaPostChromaticAberration(GetViewportUV(Parameters), LiberaChromaticAberrationStrength);")},
    {Module::Negative, TEXT("Negative"), LIBERA_POST_LIGHT TEXT("return LiberaPostNegative(GetViewportUV(Parameters), LiberaNegativeStrength, light);")},
    {Module::Vignette, TEXT("Vignette"), TEXT("return LiberaPostVignette(GetViewportUV(Parameters), LiberaVignetteStrength);")},
    {Module::Flash, TEXT("Flash"), LIBERA_POST_LIGHT TEXT("return LiberaPostFlash(GetViewportUV(Parameters), LiberaFlashColor.rgb, light);")},
};
static_assert(UE_ARRAY_COUNT(List) == kLbModules);

static UMaterial* makeMaterial(const FShipped& shipped, FString& error)
{
    const auto name = FString(TEXT("M_Libera")) + shipped.Name;
    auto* material = NewObject<UMaterial>(CreatePackage(*(PostProcessFolder + name)), *name, RF_Public | RF_Standalone);
    material->MaterialDomain = MD_PostProcess;
    material->BlendableLocation = BL_SceneColorBeforeDOF; // after transparent objects, before depth of field, bloom and tone mapping
    material->BlendablePriority = static_cast<int32>(shipped.Number) * 10;
    const auto add = [&](auto* expression)
    {
        expression->Material = material;
        material->GetExpressionCollection().AddExpression(expression);
        return expression;
    };
    auto* node = add(NewObject<UMaterialExpressionCustom>(material));
    node->Inputs.Reset();
    node->OutputType = CMOT_Float4;
    node->Description = name;
    node->Code = shipped.Code;
    node->IncludeFilePaths.Add(TEXT("/LiberaGpu/Private/LiberaPostModules.ush"));
    const auto input = [&](FName inputName, UMaterialExpression* from, int32 output = 0)
    {
        auto entry = FCustomInput{};
        entry.InputName = inputName;
        entry.Input.Connect(output, from);
        node->Inputs.Add(entry);
    };
    const auto parameter = [&](auto* expression, FName parameterName)
    {
        expression->ParameterName = parameterName;
        expression->Group = TEXT("LIBERA FX");
        expression->UpdateParameterGuid(true, true);
        return add(expression);
    };
    // The code reads the picture itself; the node tells the material that it does.
    auto* screen = add(NewObject<UMaterialExpressionSceneTexture>(material));
    screen->SceneTextureId = PPI_PostProcessInput0;
    input(TEXT("Screen"), screen);
    const auto buffer = [&](FName bufferName)
    {
        auto* texture = NewObject<UMaterialExpressionTextureObjectParameter>(material);
        texture->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
        texture->AutoSetSampleType();
        input(bufferName, parameter(texture, bufferName));
    };
    if (shipped.Number == Module::RadialBlur)
    {
        buffer(RadialBlurBuffer);
        auto* look = NewObject<UMaterialExpressionVectorParameter>(material);
        look->DefaultValue = FLinearColor(1, 24, 0, 0);
        input(RadialBlurLook, parameter(look, RadialBlurLook));
        auto* depth = add(NewObject<UMaterialExpressionSceneTexture>(material));
        depth->SceneTextureId = PPI_SceneDepth;
        input(TEXT("Depth"), depth);
        auto define = FCustomDefine{};
        define.DefineName = TEXT("LIBERA_SCENE_DEPTH");
        define.DefineValue = TEXT("1");
        node->AdditionalDefines.Add(define);
    }
    if (shipped.Number == Module::Distortion)
    {
        buffer(DistortionBuffer);
        input(DistortionStrength, parameter(NewObject<UMaterialExpressionScalarParameter>(material), DistortionStrength));
    }
    for (const auto& property : kLbModulePropertyTable)
    {
        if (property.module != shipped.Number) continue;
        const auto propertyName = ParameterName(property);
        if (property.count == 1) input(propertyName, parameter(NewObject<UMaterialExpressionScalarParameter>(material), propertyName));
        else
        {
            auto* vector = NewObject<UMaterialExpressionVectorParameter>(material);
            vector->DefaultValue = FLinearColor::Transparent;
            input(propertyName, parameter(vector, propertyName));
        }
    }
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, node);
    material->PostEditChange();
    return Save(material->GetPackage(), material, error) ? material : nullptr;
}

static UMaterialInstanceConstant* makeInstance(const FShipped& shipped, FString& error)
{
    const auto base = FString(TEXT("M_Libera")) + shipped.Name;
    auto* material = Asset<UMaterial>(PostProcessFolder, base, error);
    if (!material) return nullptr;
    const auto name = FString(TEXT("MI_Libera")) + shipped.Name;
    auto* instance = NewObject<UMaterialInstanceConstant>(CreatePackage(*(PostProcessFolder + name)), *name, RF_Public | RF_Standalone);
    instance->SetParentEditorOnly(material);
    instance->PostEditChange();
    return Save(instance->GetPackage(), instance, error) ? instance : nullptr;
}

UObject* MakePostProcessAsset(const FString& name, FString& error)
{
    for (const auto& shipped : List)
    {
        if (name == FString(TEXT("M_Libera")) + shipped.Name) return makeMaterial(shipped, error);
        if (name == FString(TEXT("MI_Libera")) + shipped.Name) return makeInstance(shipped, error);
    }
    return nullptr;
}
}
