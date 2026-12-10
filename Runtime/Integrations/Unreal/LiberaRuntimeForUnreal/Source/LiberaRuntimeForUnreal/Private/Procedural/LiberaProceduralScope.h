#pragma once
#include "CoreMinimal.h"
#include "liberafx/host/LbProceduralAdapter.h"

class FJsonObject;
class UTexture;
class ULiberaSpawnableComponent;
struct FLiberaProceduralDefinition;
struct FLiberaProceduralMaterialBinding;
struct FLiberaDrawPlacement;
class UMaterialInstanceDynamic;
namespace LiberaProcedural
{
bool Prepare(const TSharedPtr<FJsonObject>& config, TSharedPtr<FLiberaProceduralDefinition>& output, FString& error);
uint64 Bytes(const TSharedPtr<FLiberaProceduralDefinition>& definition);
int32 DrawCount(const TSharedPtr<FLiberaProceduralDefinition>& definition);
}
class FLiberaProceduralScope final
{
public:
    FLiberaProceduralScope();
    ~FLiberaProceduralScope();
    bool Create(ULiberaSpawnableComponent& owner, const TSharedPtr<FLiberaProceduralDefinition>& definition, FString& error);
    bool Update(const liberafx::procedural_adapter::Read& read, double time,
        const FTransform& ownerTransform, bool visible, FString& error);
    void SetPresentation(const FTransform& transform, bool visible);
    int32 DrawCount() const;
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
