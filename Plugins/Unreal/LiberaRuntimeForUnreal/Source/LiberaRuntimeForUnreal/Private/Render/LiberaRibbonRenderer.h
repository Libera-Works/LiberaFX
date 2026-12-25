#pragma once

#include <memory>
#include "CoreMinimal.h"
#include "DynamicMeshBuilder.h"
#include "RenderCommandFence.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Host/LbHostSignalContext.h"
#include "LiberaDrawPlacement.h"
#include "Gpu/LiberaGpuTopologyCompute.h"
#include "LiberaMaterialValues.h"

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
// One group of views a ribbon has a primitive for (FLiberaRibbonRenderer::UpdateGroups).
struct FLiberaRibbonGroup
{
    FLiberaRibbonCamera Camera; // per view: the view's
    FLiberaViewFilter Views;    // per view: which view draws it
    FPrimitiveComponentId FadeToken; // else: which LOD Fade group
    FVector3f Fade = FVector3f::ZeroVector; // LiberaMaterialLodFade::Stored
};
// Reads live particles of the draw's CPU particle system in its own scope (W3-2 particle source).
using FLiberaRibbonParticleRead = TFunction<LiberaResult(uint32 first, LiberaCpuParticleSnapshot* output, uint32 capacity, uint32& written)>;

// #341: the rows of particle values its Procedural Material reads, in the same order (liberafx::ribbon_adapter::ReadParticleValues).
using FLiberaRibbonValueRead = TFunction<LiberaResult(uint32 first, float* output, uint32 capacity, uint32& written)>;

// #193: the links a Constraint broke in the draw's particles or Point Set, two point ids a link; the ribbon tears there.
namespace liberafx::point_set { struct SurfaceEdges; }
using FLiberaRibbonBrokenRead = TFunction<LiberaResult(std::vector<uint64_t>& pairs)>;
/** #479: the edges of the surface that the rule Surface Edges draws; null while the surface is not there. */
using FLiberaRibbonSurfaceRead = TFunction<LiberaResult(std::shared_ptr<const liberafx::point_set::SurfaceEdges>& edges)>;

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
        const FLiberaRibbonParticleRead& readParticles = FLiberaRibbonParticleRead(),
        const FLiberaRibbonValueRead& readValues = FLiberaRibbonValueRead(),
        const FLiberaRibbonBrokenRead& readBrokenLinks = FLiberaRibbonBrokenRead(),
        const FLiberaRibbonSurfaceRead& readSurface = FLiberaRibbonSurfaceRead());
    // Its own material instance; a Procedural Material's program is bound to it every update (FLiberaProceduralScope).
    UMaterialInstanceDynamic* Material() const { return materialInstance_.Get(); }
    bool UsesParticles() const { return definition_.native.particles; }
    // W4: >= 0 when the draw reads what a Field captured (index in the effect's Field table).
    int32 Field() const { return definition_.native.field; }
    FGuid ParticleSystem() const;
    void ResetTopology() { geometry_.reset(); }
    liberafx::EffectFinishState Finish; // #290: what Finish State in its Render Graph reads at the next Update
    // #88: where the last update built the topology (tests and diagnostics).
    const liberafx::ribbon_adapter::TopologyStatus& TopologyStatus() const { return geometry_.topologyStatus(); }
    const liberafx::ribbon_adapter::Geometry& Geometry() const { return geometry_; }
    void SetOwnerPresentation(const FTransform& worldTransform, bool visible);
    // Whether its material reads LOD Fade (quality-lod.md §8.2.9). #254: SetBuildMesh(false) keeps Trail history and the
    // topology running but builds no strip.
    bool ReadsLodFade() const;
    // keepLast (#487): what is drawn stays the strip built last, with its bounds, so that a view can find it again; else nothing is drawn.
    void SetBuildMesh(bool build, bool keepLast = false) { geometry_.setBuildMesh(build); keepLast_ = !build && keepLast; }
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
    bool NativeCamera(const FTransform& worldTransform, const FLiberaRibbonCamera& view, liberafx::ribbon_adapter::Camera& out,
        FString& error) const;
    static bool Upload(FLiberaNativeRibbonPrimitive& primitive, FGeometryUploadBuffer (&buffers)[2], int32& next,
        const LiberaSpriteVertex* vertices, const uint32* indices, LiberaRibbonCounts counts, const FTransform& worldTransform,
        FString& error, const liberafx::ribbon_adapter::MaterialRows& rows, int32 firstRow,
        const std::vector<float>& surfaceNormals);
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
    uint32 lastTopologyFallback_ = LIBERA_TOPOLOGY_FALLBACK_NONE;
    TStrongObjectPtr<UMaterialInstanceDynamic> materialInstance_;
    FGeometryUploadBuffer geometryUploadBuffers_[2];
    int32 nextGeometryUploadBuffer_ = 0;
    TUniquePtr<FLiberaNativeRibbonPrimitive> primitive_;
};
