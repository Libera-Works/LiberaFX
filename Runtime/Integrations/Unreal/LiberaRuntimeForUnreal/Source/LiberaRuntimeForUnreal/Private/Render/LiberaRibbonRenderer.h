#pragma once

#include "CoreMinimal.h"
#include "DynamicMeshBuilder.h"
#include "RenderCommandFence.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/host/LbRibbonAdapter.h"
#include "liberafx/LbDrawDescription.h"
#include "LiberaDrawPlacement.h"
#include "Gpu/LiberaGpuTopologyCompute.h"

class AActor;
class UTexture;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class ULiberaSpawnableComponent;
class FLiberaNativeRibbonPrimitive;
struct FLiberaNativePrimitiveSortInfo;

using FLiberaRibbonHistoryScope = liberafx::ribbon_adapter::HistoryScope;
using FLiberaRibbonRead = TFunction<LiberaResult(const uint8*, double*, uint8&)>;

// The camera a ribbon is drawn for (#124): location and unit forward in host world, and the Render View projection in
// effect space (liberafx::renderProjectionFromHost) that the ribbon's Render Graph reads.
struct FLiberaRibbonCamera
{
    FVector Location = FVector::ZeroVector;
    FVector Forward = FVector::ForwardVector;
    double Projection[4]{liberafx::kLbDefaultRenderProjection[0], liberafx::kLbDefaultRenderProjection[1],
        liberafx::kLbDefaultRenderProjection[2], liberafx::kLbDefaultRenderProjection[3]};
};
// Reads live particles of the draw's CPU particle system in its own scope (W3-2 particle source).
using FLiberaRibbonParticleRead = TFunction<LiberaResult(uint32 first, LiberaCpuParticleSnapshot* output, uint32 capacity, uint32& written)>;

struct FLiberaRibbonMaterialInput
{
    FName ParameterName;
    bool bScalar = true;
    liberafx::ribbon_adapter::Input Native;
};

struct FLiberaRibbonDefinition
{
    liberafx::ribbon_adapter::Definition native;
    FString assetPath;
    FString proceduralTexture;
    FString proceduralMaterial;
    FString hostMaterialPath;
    TArray<TPair<FName, FString>> hostTextures;
    TArray<FLiberaRibbonMaterialInput> materialInputs;
    FGuid nodeId;
    // #130 / #133: the Ribbon renderer's draw order and bounds (read by the render state).
    FLiberaDrawPlacement placement;
};

// All calls and destruction must be on the game thread. Resolve texture and
// a compatible material explicitly before create; no fallback is substituted.
class FLiberaRibbonRenderer final
{
public:
    // A Ribbon renderer from Core's draw description (kind Ribbon).
    static bool Prepare(const liberafx::draw::Draw& node, FLiberaRibbonDefinition& output, FString& error);
    static bool Create(ULiberaSpawnableComponent& owner, const FLiberaRibbonDefinition& definition,
        UTexture* texture, UMaterialInterface* material, const FTransform& worldTransform,
        FName textureParameter,
        TUniquePtr<FLiberaRibbonRenderer>& output, FString& error);
    ~FLiberaRibbonRenderer();

    // Callback reads a root or a particular child VM; history is shared only
    // within that same root/child instance scope and reset on reuse/seek.
    // camera: the drawing camera in host world (#124: camera-facing strips turn along -Forward when orthographic).
    bool Update(double time, const FTransform& worldTransform, const FLiberaRibbonCamera& camera,
        const FLiberaRibbonRead& read,
        FLiberaRibbonHistoryScope& history, FString& error,
        const FLiberaRibbonParticleRead& readParticles = FLiberaRibbonParticleRead());
    bool UsesParticles() const { return definition_.native.particles; }
    // W4: >= 0 when the draw reads what a Field captured (index in the effect's Field table).
    int32 Field() const { return definition_.native.field; }
    FGuid ParticleSystem() const;
    void ResetTopology() { geometry_.reset(); }
    // #88: where the last update built the topology (tests and diagnostics).
    const liberafx::ribbon_adapter::TopologyStatus& TopologyStatus() const { return geometry_.topologyStatus(); }
    const liberafx::ribbon_adapter::Geometry& Geometry() const { return geometry_; }
    void SetOwnerPresentation(const FTransform& worldTransform, bool visible);
    // #258 (quality-lod.md §8.2.8): the LOD Fade the next Update's Render Graph reads (the main primitive's group of views),
    // whether the Render Graph reads it at all, and one primitive per further group (UpdateVariants, after Update; groups
    // = LiberaLodViews::FadeVariants, 1 removes them). #254: SetBuildMesh(false) keeps Trail history and the topology
    // running but builds no strip.
    void SetLodFade(const double fade[4]);
    bool ReadsLodFade() const;
    void SetBuildMesh(bool build) { geometry_.setBuildMesh(build); }
    bool UpdateVariants(ULiberaSpawnableComponent& owner, const FTransform& worldTransform, int32 groups,
        TFunctionRef<void(int32, double*)> fadeOf, TFunctionRef<FPrimitiveComponentId(int32)> tokenOf, FString& error);
    int32 VariantCount() const { return variants_.Num(); }
    void SetTexture(UTexture* texture, FName textureParameter = FName(TEXT("Texture")));
    uint64 GetSubmittedBytes() const;
    // #130 / #133: the sort keys and bounds its primitive got (tests).
    bool GetSortInfo(FLiberaNativePrimitiveSortInfo& info) const;
private:
    struct FGeometryUploadBuffer
    {
        TArray<FDynamicMeshVertex> Vertices;
        TArray<uint32> Indices;
        // The proxy swaps its previous geometry into this slot; reuse it after the RT command.
        FRenderCommandFence Fence;
    };

    explicit FLiberaRibbonRenderer(const FLiberaRibbonDefinition& definition);
    static bool Upload(FLiberaNativeRibbonPrimitive& primitive, FGeometryUploadBuffer (&buffers)[2], int32& next,
        const LiberaSpriteVertex* vertices, const uint32* indices, LiberaRibbonCounts counts, const FTransform& worldTransform,
        FString& error);
    struct FVariant
    {
        FGeometryUploadBuffer Buffers[2]; // destroyed after the primitive, like the main one's
        TUniquePtr<FLiberaNativeRibbonPrimitive> Primitive;
        int32 Next = 0;
        liberafx::ribbon_adapter::Geometry::Mesh Mesh;
    };
    TArray<TUniquePtr<FVariant>> variants_;
    bool visible_ = true;
    FLiberaRibbonDefinition definition_;
    liberafx::ribbon_adapter::Geometry geometry_;
    TUniquePtr<FLiberaGpuTopologyCompute> topologyCompute_; // #88 ComputeOnly with compute available
    uint32 lastTopologyFallback_ = LIBERA_TOPOLOGY_FALLBACK_NONE;
    TStrongObjectPtr<UMaterialInstanceDynamic> materialInstance_;
    FGeometryUploadBuffer geometryUploadBuffers_[2];
    int32 nextGeometryUploadBuffer_ = 0;
    TUniquePtr<FLiberaNativeRibbonPrimitive> primitive_;
};
