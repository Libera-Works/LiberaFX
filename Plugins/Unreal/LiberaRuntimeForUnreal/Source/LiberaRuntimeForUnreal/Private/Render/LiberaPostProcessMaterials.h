#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
namespace liberafx::post_process { struct ModuleProperty; }

/** #526: the shipped materials of the screen, /LiberaRuntimeForUnreal/PostProcess: M_Libera<Module> and its instance MI_Libera<Module>. An
    editor that does not find one makes and saves it; commit only what the oldest supported Unreal has saved (#248). */
namespace LiberaPostProcessMaterials
{
/** The instances, in the shipped order. Error names what is missing. */
TArray<UMaterialInterface*> Shipped(FString& Error);

/** The names that a material reads: LiberaRadialBlurStrength and so on. */
LIBERARUNTIMEFORUNREAL_API FName ParameterName(const liberafx::post_process::ModuleProperty& Property);
inline const TCHAR* DistortionBuffer = TEXT("LiberaDistortion");
inline const TCHAR* DistortionStrength = TEXT("LiberaDistortionStrength");
}
