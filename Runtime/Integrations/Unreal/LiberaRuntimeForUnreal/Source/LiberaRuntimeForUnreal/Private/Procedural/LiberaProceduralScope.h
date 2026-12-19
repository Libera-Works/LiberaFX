#pragma once
#include "CoreMinimal.h"
#include "liberafx/LbDrawDescription.h"

class UTexture;
class UStaticMesh;
class ULiberaSpawnableComponent;
struct FLiberaProceduralDefinition;
struct FLiberaProceduralMaterialBinding;
class UMaterialInstanceDynamic;
namespace LiberaProcedural
{
// The procedural resources of a described render configuration.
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
    UTexture* GetResourceTexture(const FString& resourceId) const;
    // #181: a Model Renderer's Procedural Model (CPU and GPU) as a static mesh in host units with its pivot at the origin, rebuilt
    // when the model's vertices or triangles change (compare the pointer). Null when it is not a model of this scope.
    UStaticMesh* GetModelMesh(const FString& resourceId, FString& error);
    bool IsEmptyModel(const FString& resourceId) const; // a model of this scope without triangles now: nothing to draw
    bool IsAdditive(const FString& resourceId) const;   // a Procedural Material that blends additively
    bool ReadsLodFade(const FString& resourceId) const; // #285: a Procedural Material with the LOD Fade operation
    bool GetMaterialBinding(const FString& resourceId, FLiberaProceduralMaterialBinding& output) const;
    // timePerParticle: the draw carries the local time in its particle values (LiberaSpriteMaterials::SetLocalTime), not in
    // the material, so effects of any age draw with equal materials (#300).
    bool BindMaterial(const FString& resourceId, UMaterialInstanceDynamic* material, bool timePerParticle = false) const;
    float LocalTime() const; // of the last Update: the scope's age in effect time
private:
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};
