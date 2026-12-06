#pragma once

#include "CoreMinimal.h"
#include "DynamicMeshBuilder.h"
#include "RenderCommandFence.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/host/LbRibbonAdapter.h"

class AActor;
class UTexture;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class ULibraSpawnableComponent;
class FLibraNativeRibbonPrimitive;
class FJsonObject;

using FLibraRibbonHistoryScope = liberafx::ribbon_adapter::HistoryScope;
using FLibraRibbonRead = TFunction<LibraResult(const uint8*, double*, uint8&)>;
// Reads live particles of the draw's CPU particle system in its own scope (W3-2 particle source).
using FLibraRibbonParticleRead = TFunction<LibraResult(uint32 first, LibraCpuParticleSnapshot* output, uint32 capacity, uint32& written)>;

struct FLibraRibbonMaterialInput
{
    FName ParameterName;
    bool bScalar = true;
    liberafx::ribbon_adapter::Input Native;
};

struct FLibraRibbonDefinition
{
    liberafx::ribbon_adapter::Definition native;
    FString assetPath;
    FString proceduralTexture;
    FString proceduralMaterial;
    FString hostMaterialPath;
    TArray<TPair<FName, FString>> hostTextures;
    TArray<FLibraRibbonMaterialInput> materialInputs;
    FGuid nodeId;
};

// All calls and destruction must be on the game thread. Resolve texture and
// a compatible material explicitly before create; no fallback is substituted.
class FLibraRibbonRenderer final
{
public:
    static bool Prepare(const TSharedPtr<FJsonObject>& node, FLibraRibbonDefinition& output,
        FString& error);
    static bool Create(ULibraSpawnableComponent& owner, const FLibraRibbonDefinition& definition,
        UTexture* texture, UMaterialInterface* material, const FTransform& worldTransform,
        FName textureParameter,
        TUniquePtr<FLibraRibbonRenderer>& output, FString& error);
    ~FLibraRibbonRenderer();

    // Callback reads a root or a particular child VM; history is shared only
    // within that same root/child instance scope and reset on reuse/seek.
    bool Update(double time, const FTransform& worldTransform, const FVector& cameraWorld,
        const FLibraRibbonRead& read,
        FLibraRibbonHistoryScope& history, FString& error,
        const FLibraRibbonParticleRead& readParticles = FLibraRibbonParticleRead());
    bool UsesParticles() const { return definition_.native.particles; }
    // W4: >= 0 when the draw reads what a Field captured (index in the effect's Field table).
    int32 Field() const { return definition_.native.field; }
    FGuid ParticleSystem() const;
    void ResetTopology() { geometry_.reset(); }
    void SetOwnerPresentation(const FTransform& worldTransform, bool visible);
    void SetTexture(UTexture* texture, FName textureParameter = FName(TEXT("Texture")));
    uint64 GetSubmittedBytes() const;
private:
    struct FGeometryUploadBuffer
    {
        TArray<FDynamicMeshVertex> Vertices;
        TArray<uint32> Indices;
        // The proxy swaps its previous geometry into this slot; reuse it after the RT command.
        FRenderCommandFence Fence;
    };

    explicit FLibraRibbonRenderer(const FLibraRibbonDefinition& definition);
    FLibraRibbonDefinition definition_;
    liberafx::ribbon_adapter::Geometry geometry_;
    TStrongObjectPtr<UMaterialInstanceDynamic> materialInstance_;
    FGeometryUploadBuffer geometryUploadBuffers_[2];
    int32 nextGeometryUploadBuffer_ = 0;
    TUniquePtr<FLibraNativeRibbonPrimitive> primitive_;
};
