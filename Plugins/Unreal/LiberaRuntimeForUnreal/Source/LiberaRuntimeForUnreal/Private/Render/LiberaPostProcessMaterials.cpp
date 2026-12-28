#include "LiberaPostProcessMaterials.h"

#include "Engine/BlendableInterface.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "UObject/Package.h"
#if WITH_EDITOR
#include "HAL/FileManager.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Misc/EngineVersion.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/SavePackage.h"
#endif

#include "liberafx/engine/Renderer/LbPostProcess.h"
#include "MaterialDomain.h"

namespace LiberaPostProcessMaterials
{
namespace
{
using namespace liberafx::post_process;

const TCHAR* Folder = TEXT("/LiberaRuntimeForUnreal/PostProcess/");
struct FShipped { Module Number; const TCHAR* Name; const TCHAR* Code; };
// Light: what a 1 in the picture stands for in the light after exposure. Before tone mapping the picture is the scene's own light.
#define LIBERA_POST_LIGHT TEXT("\n#if POST_PROCESS_MATERIAL_BEFORE_TONEMAP && !POST_PROCESS_DISABLE_PRE_EXPOSURE_SCALE\nfloat light = View.PreExposure;\n#else\nfloat light = 1;\n#endif\n")
const FShipped List[] = {
    {Module::Distortion, TEXT("Distortion"), TEXT("return LiberaPostDistortion(GetViewportUV(Parameters), Texture2DSampleLevel(LiberaDistortion, LiberaDistortionSampler, GetViewportUV(Parameters), 0).rg * LiberaDistortionStrength);")},
    {Module::RadialBlur, TEXT("RadialBlur"), TEXT("return LiberaPostRadialBlur(GetViewportUV(Parameters), LiberaRadialBlurStrength, LiberaRadialBlurCenter.xy);")},
    {Module::ChromaticAberration, TEXT("ChromaticAberration"), TEXT("return LiberaPostChromaticAberration(GetViewportUV(Parameters), LiberaChromaticAberrationStrength);")},
    {Module::Negative, TEXT("Negative"), LIBERA_POST_LIGHT TEXT("return LiberaPostNegative(GetViewportUV(Parameters), LiberaNegativeStrength, light);")},
    {Module::Vignette, TEXT("Vignette"), TEXT("return LiberaPostVignette(GetViewportUV(Parameters), LiberaVignetteStrength);")},
    {Module::Flash, TEXT("Flash"), LIBERA_POST_LIGHT TEXT("return LiberaPostFlash(GetViewportUV(Parameters), LiberaFlashColor.rgb, light);")},
};
static_assert(UE_ARRAY_COUNT(List) == kLbModules);

template<class T> T* Load(const FString& name)
{
    return LoadObject<T>(nullptr, *(Folder + name + TEXT(".") + name), nullptr, LOAD_NoWarn);
}

#if WITH_EDITOR
bool Save(UObject* asset, FString& error)
{
    auto* package = asset->GetPackage();
    package->MarkPackageDirty();
    auto arguments = FSavePackageArgs{};
    arguments.TopLevelFlags = RF_Public | RF_Standalone;
    arguments.SaveFlags = SAVE_NoError;
    const auto filename = FPackageName::LongPackageNameToFilename(package->GetName(), FPackageName::GetAssetPackageExtension());
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(filename), true);
    if (!UPackage::SavePackage(package, asset, *filename, arguments))
    {
        error = TEXT("Cannot save the shipped post process material ") + filename;
        return false;
    }
    UE_LOG(LogTemp, Display, TEXT("Generated the shipped asset %s with Unreal %s. Commit it only when saved by the oldest supported Unreal (#248)."), *filename, *FEngineVersion::Current().ToString());
    return true;
}

UMaterial* Make(const FShipped& shipped, FString& error)
{
    const auto name = FString(TEXT("M_Libera")) + shipped.Name;
    auto* material = NewObject<UMaterial>(CreatePackage(*(Folder + name)), *name, RF_Public | RF_Standalone);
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
    if (shipped.Number == Module::Distortion)
    {
        auto* texture = NewObject<UMaterialExpressionTextureObjectParameter>(material);
        texture->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
        texture->AutoSetSampleType();
        input(DistortionBuffer, parameter(texture, DistortionBuffer));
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
    return Save(material, error) ? material : nullptr;
}

UMaterialInstanceConstant* MakeInstance(const FShipped& shipped, FString& error)
{
    const auto base = FString(TEXT("M_Libera")) + shipped.Name;
    auto* material = Load<UMaterial>(base);
    if (!material) material = Make(shipped, error);
    if (!material) return nullptr;
    const auto name = FString(TEXT("MI_Libera")) + shipped.Name;
    auto* instance = NewObject<UMaterialInstanceConstant>(CreatePackage(*(Folder + name)), *name, RF_Public | RF_Standalone);
    instance->SetParentEditorOnly(material);
    instance->PostEditChange();
    return Save(instance, error) ? instance : nullptr;
}
#endif
} // namespace

FName ParameterName(const ModuleProperty& Property)
{
    // PostProcess.RadialBlur.Strength -> LiberaRadialBlurStrength
    return FName(*(TEXT("Libera") + FString(UTF8_TO_TCHAR(Property.name)).RightChop(12).Replace(TEXT("."), TEXT(""))));
}

TArray<UMaterialInterface*> Shipped(FString& Error)
{
    auto instances = TArray<UMaterialInterface*>{};
    for (const auto& shipped : List)
    {
        UMaterialInterface* instance = Load<UMaterialInstanceConstant>(FString(TEXT("MI_Libera")) + shipped.Name);
#if WITH_EDITOR
        if (!instance) instance = MakeInstance(shipped, Error);
#endif
        if (instance) instances.Add(instance);
        else if (Error.IsEmpty()) Error = FString::Printf(TEXT("The post process material MI_Libera%s is not in the game. A level with a LIBERA Post Process Controller has it cooked."), shipped.Name);
    }
    return instances;
}
}
