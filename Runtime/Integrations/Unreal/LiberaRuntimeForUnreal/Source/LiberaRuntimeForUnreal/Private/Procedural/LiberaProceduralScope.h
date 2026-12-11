#pragma once
#include "CoreMinimal.h"
#include "liberafx/LbDrawDescription.h"

class UTexture;
class ULiberaSpawnableComponent;
struct FLiberaProceduralDefinition;
struct FLiberaProceduralMaterialBinding;
struct FLiberaDrawPlacement;
class UMaterialInstanceDynamic;
namespace LiberaProcedural
{
// The procedural resources of a described render configuration, and the Model renderers drawing them.
void Prepare(const liberafx::draw::RenderDescription& description, TSharedPtr<FLiberaProceduralDefinition>& output);
uint64 Bytes(const TSharedPtr<FLiberaProceduralDefinition>& definition);
}
class FLiberaProceduralScope final
{
public:
    FLiberaProceduralScope();
    ~FLiberaProceduralScope();
    bool Create(ULiberaSpawnableComponent& owner, const TSharedPtr<FLiberaProceduralDefinition>& definition, FString& error);
    bool Update(const liberafx::procedural_adapter::Read& read, double time, FString& error);
    // A Model Renderer drawing a Procedural Model: one procedural mesh per instance, at these host-world transforms.
    bool PresentModel(const FString& system, TConstArrayView<FTransform> transforms,
        TConstArrayView<FLinearColor> colors, bool visible, FString& error, const FLiberaDrawPlacement* placement = nullptr);
    UTexture* GetResourceTexture(const FString& resourceId) const;
    bool GetMaterialBinding(const FString& resourceId, FLiberaProceduralMaterialBinding& output) const;
    bool BindMaterial(const FString& resourceId, UMaterialInstanceDynamic* material) const;
private:
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};
