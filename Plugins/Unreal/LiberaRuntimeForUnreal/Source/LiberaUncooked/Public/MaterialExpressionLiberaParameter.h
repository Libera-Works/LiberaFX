// #300 (docs/design/shared-materials.md, section 5.2): the material node "Libera Parameter".
#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialExpression.h"
#include "MaterialExpressionLiberaParameter.generated.h"

/// A named material parameter of the particle being drawn: LIBERA FX's own (libera.params/...) or the project's
/// (<owner>.params/..., from <Project>/LiberaFx/Shaders/<owner>.ush). The value is the instance's, so effects that share the
/// material still merge; a mesh that is no LIBERA FX instance gives the default. Needs "Used with Instanced Static Meshes".
UCLASS(collapsecategories, hidecategories = Object, MinimalAPI, meta = (DisplayName = "Libera Parameter"))
class UMaterialExpressionLiberaParameter : public UMaterialExpression
{
    GENERATED_BODY()

public:
    LIBERAUNCOOKED_API UMaterialExpressionLiberaParameter(const FObjectInitializer& initializer);

    /// The parameter's full name, e.g. studio.params/Glow.
    UPROPERTY(EditAnywhere, Category = "Libera Parameter", meta = (GetOptions = "GetParameterNames"))
    FString Parameter;

    UFUNCTION()
    LIBERAUNCOOKED_API TArray<FString> GetParameterNames() const;

#if WITH_EDITOR
    virtual int32 Compile(FMaterialCompiler* compiler, int32 outputIndex) override;
    virtual void Build(MIR::FEmitter& emitter) override;
    virtual void GetCaption(TArray<FString>& captions) const override;
    virtual void GetConnectorToolTip(int32 inputIndex, int32 outputIndex, TArray<FString>& toolTip) override;
    virtual void GetExpressionToolTip(TArray<FString>& toolTip) override;
    virtual EMaterialValueType GetOutputValueType(int32 outputIndex) override;
    virtual void GetIncludeFilePaths(TSet<FString>& paths) const override;
    virtual FText GetKeywords() const override;
#endif
};
