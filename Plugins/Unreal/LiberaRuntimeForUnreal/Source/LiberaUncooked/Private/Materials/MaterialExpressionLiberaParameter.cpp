#include "MaterialExpressionLiberaParameter.h"

#include "LiberaMaterialParameterList.h"
#if WITH_EDITOR
#include "MaterialCompiler.h"
#include "Misc/EngineVersionComparison.h"
#if UE_VERSION_OLDER_THAN(5, 9, 0)
#include "Materials/MaterialIREmitter.h"
#else
#include "Materials/MIR/MIREmitter.h"
#endif
#endif

#define LOCTEXT_NAMESPACE "MaterialExpressionLiberaParameter"

UMaterialExpressionLiberaParameter::UMaterialExpressionLiberaParameter(const FObjectInitializer& initializer) : Super(initializer)
{
#if WITH_EDITORONLY_DATA
    MenuCategories.Add(LOCTEXT("Category", "LIBERA FX"));
    Outputs.Reset();
    Outputs.Add(FExpressionOutput(TEXT("")));
    for (const auto* lane : {TEXT("X"), TEXT("Y"), TEXT("Z"), TEXT("W")}) Outputs.Add(FExpressionOutput(lane));
    bShowOutputNameOnPin = true;
#endif
}

TArray<FString> UMaterialExpressionLiberaParameter::GetParameterNames() const
{
    auto names = TArray<FString>{};
#if WITH_EDITOR
    for (const auto& parameter : LiberaMaterialParameterList::All()) names.Add(parameter.Name);
#endif
    return names;
}

#if WITH_EDITOR
int32 UMaterialExpressionLiberaParameter::Compile(FMaterialCompiler* compiler, int32 outputIndex)
{
    if (Parameter.IsEmpty()) return compiler->Errorf(TEXT("Libera Parameter: pick a parameter."));
    auto parameter = LiberaMaterialParameterList::FParameter{};
    if (const auto error = LiberaMaterialParameterList::Find(Parameter, parameter); !error.IsEmpty())
        return compiler->Errorf(TEXT("%s"), *error);
    const auto& value = parameter.Default;
    if (outputIndex >= 1 && outputIndex <= 4)
        return compiler->PerInstanceCustomData(parameter.Channel + outputIndex - 1, compiler->Constant(value[outputIndex - 1]));
    return compiler->AppendVector(
        compiler->PerInstanceCustomData3Vector(parameter.Channel, compiler->Constant3(value.X, value.Y, value.Z)),
        compiler->PerInstanceCustomData(parameter.Channel + 3, compiler->Constant(value.W)));
}

// The prototype translator (r.Material.Translator.EnableNew) gives materials no per-instance custom data.
void UMaterialExpressionLiberaParameter::Build(MIR::FEmitter& emitter)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 9
    Super::Build(emitter); // UE 5.8 does not export the emitter's errors: its own "Unsupported material expression."
#else
    emitter.Error(TEXTVIEW("Libera Parameter needs the standard material translator: set r.Material.Translator.EnableNew to 0."));
#endif
}

void UMaterialExpressionLiberaParameter::GetCaption(TArray<FString>& captions) const
{
    captions.Add(Parameter.IsEmpty() ? FString(TEXT("Libera Parameter")) : Parameter);
    if (!Parameter.IsEmpty()) captions.Add(TEXT("Libera Parameter"));
}

void UMaterialExpressionLiberaParameter::GetConnectorToolTip(int32 inputIndex, int32 outputIndex, TArray<FString>& toolTip)
{
    auto parameter = LiberaMaterialParameterList::FParameter{};
    if (outputIndex == INDEX_NONE || !LiberaMaterialParameterList::Find(Parameter, parameter).IsEmpty())
        return Super::GetConnectorToolTip(inputIndex, outputIndex, toolTip);
    auto lanes = TArray<FString>{};
    parameter.Lanes.ParseIntoArray(lanes, TEXT(", "));
    if (outputIndex == 0) toolTip.Add(parameter.Lanes.IsEmpty() ? parameter.Meaning : parameter.Lanes);
    else if (lanes.IsValidIndex(outputIndex - 1)) toolTip.Add(lanes[outputIndex - 1]);
}

void UMaterialExpressionLiberaParameter::GetExpressionToolTip(TArray<FString>& toolTip)
{
    auto parameter = LiberaMaterialParameterList::FParameter{};
    const auto error = Parameter.IsEmpty() ? FString(TEXT("A named material parameter of the LIBERA FX particle being drawn."))
        : LiberaMaterialParameterList::Find(Parameter, parameter);
    toolTip.Add(!error.IsEmpty() ? error : parameter.Meaning.IsEmpty() ? Parameter : Parameter + TEXT(": ") + parameter.Meaning);
}

EMaterialValueType UMaterialExpressionLiberaParameter::GetOutputValueType(int32 outputIndex)
{
    return outputIndex == 0 ? MCT_Float4 : MCT_Float1;
}

// The list's file becomes part of the material's shader key: a changed channel or default compiles the material again.
void UMaterialExpressionLiberaParameter::GetIncludeFilePaths(TSet<FString>& paths) const
{
    auto parameter = LiberaMaterialParameterList::FParameter{};
    if (!Parameter.IsEmpty() && LiberaMaterialParameterList::Find(Parameter, parameter).IsEmpty()) paths.Add(parameter.IncludePath);
}

FText UMaterialExpressionLiberaParameter::GetKeywords() const
{
    return LOCTEXT("Keywords", "liberafx material parameter particle instance custom data");
}
#endif

#undef LOCTEXT_NAMESPACE
