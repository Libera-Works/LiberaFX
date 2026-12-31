#pragma once

#include <memory>
#include "CoreMinimal.h"
#include "DynamicMeshBuilder.h"
#include "RenderCommandFence.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/engine/Renderer/LbRibbonStrip.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Host/LbHostSignalContext.h"
#include "LiberaDrawPlacement.h"
#include "Gpu/LiberaGpuTopologyCompute.h"
#include "LiberaMaterialValues.h"

namespace liberafx { class SpawnableHost; struct SpawnableScope; }
class AActor;
class UTexture;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class ULiberaSpawnableComponent;
class FLiberaNativeRibbonPrimitive;
struct FLiberaNativePrimitiveSortInfo;

using FLiberaRibbonHistoryScope = liberafx::ribbon_adapter::HistoryScope;
using FLiberaRibbonCamera = liberafx::ribbon_adapter::HostCamera;

// One group of views a ribbon has a primitive for (FLiberaRibbonRenderer::UpdateGroups).
struct FLiberaRibbonGroup
{
    FLiberaRibbonCamera Camera; // per view: the view's
    FLiberaViewFilter Views;    // per view: which view draws it
    FPrimitiveComponentId FadeToken; // else: which LOD Fade group
    FVector3f Fade = FVector3f::ZeroVector; // LiberaMaterialLodFade::Stored
};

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
    bool bPicture = false; // liberafx::draw::Draw::showsPicture, with M_LiberaRibbon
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

    // One update from the host that plays the draw's scope (ribbon_adapter::updateFromHost). history is shared only within that
    // scope and reset on reuse or seek. camera: the drawing camera in host world.
    bool Update(const ULiberaSpawnableComponent& owner, const liberafx::SpawnableHost& host, const liberafx::SpawnableScope& scope,
        double time, const FTransform& worldTransform, const FLiberaRibbonCamera& camera, FLiberaRibbonHistoryScope& history,
        FString& error);
    // Its own material instance; a Procedural Material's program is bound to it every update (FLiberaProceduralScope).
    UMaterialInstanceDynamic* Material() const { return materialInstance_.Get(); }
    bool UsesParticles() const { return definition_.native.particles; }
    void ResetTopology() { geometry_.reset(); }
    liberafx::EffectFinishState Finish; // #290: what Finish State in its Render Graph reads at the next Update
    // #88: where the last update built the topology (tests and diagnostics).
    const liberafx::ribbon_adapter::TopologyStatus& TopologyStatus() const { return geometry_.topologyStatus(); }
    const liberafx::ribbon_adapter::Geometry& Geometry() const { return geometry_; }
    void SetOwnerPresentation(const FTransform& worldTransform, bool visible);
    // Whether its material reads LOD Fade (quality-lod.md §8.2.9).
    bool ReadsLodFade() const;
    // What the next Update does with the strip.
    void SetBuild(liberafx::ribbon_adapter::StripBuild build)
    {
        geometry_.setBuildMesh(build == liberafx::ribbon_adapter::StripBuild::Build);
        keepLast_ = build == liberafx::ribbon_adapter::StripBuild::KeepLast;
    }
    // For the visibility skip (LiberaSpawnableRenderVisibility.cpp): whether there is a strip to see, and when a view last drew it.
    bool HasStrip() const { return hasStrip_; }
    float LastDrawnTime() const;
    // #285 (camera-views.md "Per-view evaluation"), after Update: the ribbon's own primitive and one more per further
    // group of views, as groupOf(index) describes them. perView: each group is one view, whose strip is built from the
    // same points for that view's camera; else the groups differ by the LOD Fade their material reads and share one strip.
    bool UpdateGroups(ULiberaSpawnableComponent& owner, const FTransform& worldTransform, int32 groups, bool perView,
        TFunctionRef<bool(int32, FLiberaRibbonGroup&)> groupOf, FString& error);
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
    bool NativeCamera(const ULiberaSpawnableComponent& owner, const FTransform& worldTransform, const FLiberaRibbonCamera& view,
        liberafx::ribbon_adapter::Camera& out, FString& error) const;
    bool Upload(FLiberaNativeRibbonPrimitive& primitive, FGeometryUploadBuffer (&buffers)[2], int32& next,
        const liberafx::ribbon_adapter::Strip& strip, const FTransform& worldTransform, FString& error, int32 firstRow);
    // #341: the value rows of every view's strip, one after the other, in the textures its material reads.
    struct FValues
    {
        TArray<LiberaParticleMaterialValues> ParticleValues;
        TArray<float> ExtraValues;
        uint32 ExtraCount = 0;
        TStrongObjectPtr<UTexture2D> ParticleValuesTexture, ExtraTexture;
        UMaterialInstanceDynamic* Material = nullptr;
        // Returns the row the strip's own rows start at.
        int32 Add(const liberafx::ribbon_adapter::MaterialRows& rows);
    } values_;
    bool Valued() const { return definition_.native.materialFloats() != 0; }
    bool keepLast_ = false, hasStrip_ = false;
    struct FVariant
    {
        FGeometryUploadBuffer Buffers[2]; // destroyed after the primitive, like the main one's
        TUniquePtr<FLiberaNativeRibbonPrimitive> Primitive;
        int32 Next = 0;
        liberafx::ribbon_adapter::Geometry::Mesh Mesh;
    };
    TArray<TUniquePtr<FVariant>> variants_;
    bool perView_ = false; // variants_ are one per view
    bool visible_ = true;
    FLiberaRibbonDefinition definition_;
    liberafx::ribbon_adapter::Geometry geometry_;
    TUniquePtr<FLiberaGpuTopologyCompute> topologyCompute_; // #88 ComputeOnly with compute available
    TStrongObjectPtr<UMaterialInstanceDynamic> materialInstance_;
    FGeometryUploadBuffer geometryUploadBuffers_[2];
    int32 nextGeometryUploadBuffer_ = 0;
    TUniquePtr<FLiberaNativeRibbonPrimitive> primitive_;
};
