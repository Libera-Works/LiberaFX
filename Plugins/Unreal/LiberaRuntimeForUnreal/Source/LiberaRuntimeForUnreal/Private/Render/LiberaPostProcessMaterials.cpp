#include "LiberaPostProcessMaterials.h"

#include "LiberaShippedAsset.h"
#include "Materials/MaterialInstanceConstant.h"

#include "liberafx/engine/Renderer/LbPostProcess.h"

namespace LiberaPostProcessMaterials
{
FName ParameterName(const liberafx::post_process::ModuleProperty& Property)
{
    // PostProcess.RadialBlur.Strength -> LiberaRadialBlurStrength
    return FName(*(TEXT("Libera") + FString(UTF8_TO_TCHAR(Property.name)).RightChop(12).Replace(TEXT("."), TEXT(""))));
}

TArray<UMaterialInterface*> Shipped(FString& Error)
{
    auto instances = TArray<UMaterialInterface*>{};
    for (const auto* name : {TEXT("Distortion"), TEXT("RadialBlur"), TEXT("ChromaticAberration"), TEXT("Negative"), TEXT("Vignette"), TEXT("Flash")})
    {
        auto error = FString{};
        auto* instance = LiberaShippedAsset<UMaterialInstanceConstant>(TEXT("/LiberaRuntimeForUnreal/PostProcess/"), FString(TEXT("MI_Libera")) + name, error);
        if (instance) instances.Add(instance);
        else if (Error.IsEmpty()) Error = error + TEXT(". A level with a LIBERA Post Process Controller has it cooked.");
    }
    return instances;
}
}
