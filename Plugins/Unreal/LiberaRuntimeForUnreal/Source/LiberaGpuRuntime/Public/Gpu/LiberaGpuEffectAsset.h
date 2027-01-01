#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <memory>
#include "LiberaGpuEffectAsset.generated.h"

class UAssetImportData;
class UTexture2D;

UENUM(BlueprintType)
enum class ELiberaGpuExecutionMode : uint8
{
    GpuRegisterInterpreter
};

// One step of a program as the draws take it, made from Core's renderer when the program is read. CPU sprites make their own.
struct FLiberaGpuFlowStep
{
    bool bSpriteAnimation = false;
    int32 SpritePartCount = 0;
    TArray<float> SpriteValues;
    // Crossfade between flipbook frames (the blend channel follows the fractional frame).
    bool bFrameBlend = false;
    // #168 Sprite / Model: the per-particle draw order (0 none, 1 view depth, 2 distance, 3 oldest, 4 youngest first).
    int32 SortMode = 0;
    // #226 the method (0 exact, 1 cells, 2 buckets) and its resolution; Cells / Buckets cut the renderer's Fixed bounds
    // box (effect space; bSortBox false = no box, sorted exactly).
    int32 SortMethod = 0;
    int32 SortResolution = 0;
    bool bSortBox = false;
    FVector SortBoxCenter = FVector::ZeroVector;
    FVector SortBoxExtent = FVector::ZeroVector;
    FString Kind;
    int32 Index = INDEX_NONE;
    FString Id;
    float SizeScale = 1;

    // Compiled Render Graph of a RenderSprite step: Render-stage register packet and the
    // float offsets of its Sprite contract outputs in the per-particle output row.
    TArray<uint8> RenderPacket;
    int32 RenderStride = 0;

    // #225, #394: which rows the particles have (LbGpuLayout.generated.h): the program's layout word, or
    // liberafx::gpu::gpuUploadLayout for uploaded CPU particles. 
    uint32 ParticleLayout = liberafx::gpu::kLbGpuFullParticleLayout;
    int32 RenderPositionSlot = 0;
    int32 RenderRightSlot = 0;
    int32 RenderUpSlot = 0;
    int32 RenderSizeSlot = 0;
    int32 RenderColorSlot = 0;

    // A GPU Model Renderer step ("builtin:model"): no texture and no raster pass of its own; the
    // engine model draws through engine instancing. Its Render Graph declares position, xAxis
    // (RenderRightSlot), yAxis (RenderUpSlot), zAxis, scale and color.
    bool bModel = false;
    int32 RenderZAxisSlot = 0;
    int32 RenderScaleSlot = 0;

    // #300 Sprite / Model: the material parameters every instance holds (liberafx::draw::MaterialParameters): four custom
    // data channels per block from ParameterFirstChannel, read from the output row at the block's offset, or (offset
    // negative) the block's four values. No blocks: no parameters.
    int32 ParameterFirstChannel = 0;
    TArray<int32> ParameterOffsets;
    TArray<float> ParameterValues;

    // #351: the block with the place in a Vertex Animation (its offset is one number of the output row); -1: none.
    int32 ParameterAnimationBlock = INDEX_NONE;

    // A GPU Metaball Renderer step ("builtin:metaball"): extracts a fused Marching Cubes mesh
    // from position, radius (RenderRightSlot), weight (RenderUpSlot) and color (RenderColorSlot).
    bool bMetaball = false;
    float MetaballIsoLevel = 0.5f;
    float MetaballVoxelSize = 0.1f;
    int32 MetaballMaxGridResolution = 48;

    // #175 a GPU Decal Renderer step ("builtin:decal"): its Render Graph rows (position, xAxis (RenderRightSlot), yAxis
    // (RenderUpSlot), zAxis, size (RenderScaleSlot) and color) are read back and placed as engine decals.
    bool bDecal = false;

    // #150 a GPU Light Renderer step ("builtin:light"): its rows are position, color (RenderRightSlot), brightness (RenderUpSlot)
    // and radius (RenderZAxisSlot).
    bool bLight = false;

    // Its rows become objects of the scene: they are read back, and no instances are drawn.
    bool MakesObjects() const { return bDecal || bLight; }
};

// W6-3: this program's particles are a World Field source with these tags. While a Collect Libera
// Particles Field takes them, the runtime reduces the particles on the GPU to Slots coarse cells
// of size Cell (LiberaGpuFieldReduce.usf) and reads the table back asynchronously.
struct FLiberaGpuFieldSource
{
    TArray<FString> Tags;
    float Cell = 0.5f;
    int32 Slots = 0; // 0: not a source
    bool IsSource() const { return Slots > 0 && !Tags.IsEmpty(); }
};

// Particle Field (#120, docs/design/field-kinds.md §10.6): one Field this program's particles feed
// (GpuProgramDelivery.ParticleFields). While the Field takes the source, the runtime gathers the particles into the
// Field's grid on the GPU (LiberaGpuFieldGather.usf: fixed-point cloud-in-cell, 4 words a cell) and reads it back
// asynchronously. BoxMin and Cell are in effect world; the pass maps simulation positions there through the
// system's Draw Matrix (liberafx::particle_field::gridFromSimulation). Channel: 0 density, 1 velocity, 2 a custom
// attribute (CustomOffset, its first word in the particle; CustomWidth lanes).
struct FLiberaGpuParticleFieldGather
{
    int32 Field = 0; // the Field table row
    FVector BoxMin = FVector::ZeroVector;
    double Cell = 0.5;
    FIntVector Dims = FIntVector(1, 1, 1);
    int32 Channel = 0;
    int32 CustomOffset = 0;
    int32 CustomWidth = 0;
    int32 CellCount() const { return Dims.X * Dims.Y * Dims.Z; }
};

// #140 (docs/design/gpu-point-set-sources.md): a Point Set this program publishes (GpuProgramDelivery.pointSetPublishes).
// Set is the index in its scope's Point Set table; the source is the particles (Topology = -1) or the publish-only
// Program::topologyDraws[Topology]. Points / Primitives are the region's capacities, Slots the elements the publish kernels
// walk (the particle capacity or the topology's point buffer), RegionWords + ScratchWords the snapshot buffer's words.
// Events (#175, docs/design/event-points.md §6): the event kinds of an Event Points publish (1 deaths | 2 Emit Event),
// 0 for Particle Points; an events publish walks the system's Events buffer (Slots = 2 x capacity). 4 (#193, alone): the
// links its Constraint broke (Slots = 10 x capacity; the last eight capacities are the links).
struct FLiberaGpuPointSetPublishDesc
{
    uint32 Set = 0;
    int32 Topology = -1;
    uint32 Points = 0;
    uint32 Primitives = 0;
    uint32 Slots = 0;
    uint32 RegionWords = 0;
    uint32 ScratchWords = 0;
    uint32 Events = 0;
};

// #399: a Point Set that the water of a Fluid 3D fills (docs/design/fluid-spray.md): Amount points a second from a square metre at
// full strength, FromSpeed m/s.
struct FLiberaGpuFluidSurfaceEvents
{
    FLiberaGpuPointSetPublishDesc Publish;
    float Amount = 0;
    float FromSpeed = 0;
};

// Fluid Field (docs/design/field-kinds.md §7.1): a tagged Fluid 2D / 3D's coarse grid for Collect Libera
// Fluids (GpuFluidField). While a Field takes the tags, the FieldGrid kernel reduces the simulation into
// its Divergence scratch: GPU readers copy it on the GPU, for the CPU it is read back asynchronously.
struct FLiberaGpuFluidField
{
    TArray<FString> Tags;
    int32 Factor = 0; // 0: not a source
    FIntVector Dims = FIntVector(1, 1, 1);
    double BoxMin[3] = {0, 0, 0}, BoxSize[3] = {1, 1, 1}; // domain metres; SetFluidField writes them
    // The finer grid for GPU readers (liberafx::gpu::kLbFluidFieldGpuLimit), written with the box.
    uint32 GpuDims[3] = {1, 1, 1};
    double GpuBoxMin[3] = {0, 0, 0}, GpuBoxSize[3] = {1, 1, 1};
    bool IsSource() const { return Factor > 0 && !Tags.IsEmpty(); }
    int32 CellCount() const { return Dims.X * Dims.Y * Dims.Z; }
};
// Core's Point Set of a program or of a Fluid 3D as the runtime keeps it.
LIBERAGPURUNTIME_API FLiberaGpuPointSetPublishDesc LiberaGpuPointSetPublishFrom(const liberafx::gpu_payload::PointSetPublish& publish);
// Core's Particle Field of a program as the runtime keeps it.
LIBERAGPURUNTIME_API FLiberaGpuParticleFieldGather LiberaGpuParticleFieldFrom(const liberafx::gpu_payload::ParticleField& field);
// Core's spray of a Fluid 3D as the runtime keeps it.
LIBERAGPURUNTIME_API TArray<FLiberaGpuFluidSurfaceEvents> LiberaGpuFluidSurfaceEventsFrom(const std::vector<liberafx::gpu_payload::SurfaceEvents>& events);
// Core's fluid grid (liberafx::gpu_payload::FluidField: tags, then the grid when they are set) as the runtime keeps it.
LIBERAGPURUNTIME_API FLiberaGpuFluidField LiberaGpuFluidFieldFrom(const liberafx::gpu_payload::FluidField& field);
// Core's Field source (GPU particles and Fluid 3D) as the runtime keeps it; absent: not a source.
LIBERAGPURUNTIME_API FLiberaGpuFieldSource LiberaGpuFieldSourceFrom(const std::optional<liberafx::gpu_payload::FieldSource>& source);
// A Core node id (compiler big-endian GUID bytes) as an FGuid.
LIBERAGPURUNTIME_API FGuid LiberaGpuGuid(const liberafx::gpu_payload::Id& id);

// A GPU particle program. Core reads and checks it (liberafx/engine/Gpu/LbGpuPayload.h), and everything that runs it reads Core's
// Program in place. Saved are only the bytes of an imported .lfxgpu file, which are read again when the asset loads, and the textures.
UCLASS(BlueprintType)
class LIBERAGPURUNTIME_API ULiberaGpuEffectAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    using FProgram = std::shared_ptr<const liberafx::gpu_payload::Program>;
    static constexpr int32 MaximumBundleBytes = 16 * 1024 * 1024;
    static constexpr uint64 MaximumGpuBytes = 256ull * 1024 * 1024;

    // A texture identity (an engine object path, or a package identity the caller resolves) to its UTexture2D; null
    // when it is missing or not a Texture2D. builtin:white and builtin:sceneDepth never reach it.
    using FTextureResolver = TFunctionRef<UTexture2D*(const FString& identity)>;
    // Transactional: nothing changes unless the whole program reads. A .lfxgpu file is an LFGE block with one program; its textures
    // are loaded by object path.
    bool ImportBundle(TConstArrayView<uint8> bundle, FString& error);
    bool SetProgram(FProgram program, FTextureResolver resolve, FString& error);
    // Whether the asset has a program and all its textures.
    bool ValidateProgram(FString& error) const;
    static ULiberaGpuEffectAsset* CreateInMemory(UObject* outer, TConstArrayView<uint8> bundle, FString& error);
    static ULiberaGpuEffectAsset* CreateInMemory(UObject* outer, FProgram program, FTextureResolver resolve, FString& error);
    virtual void PostLoad() override;
#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& context) const override;
#endif

    UFUNCTION(BlueprintPure, Category = "Libera GPU")
    int32 GetCapacity() const { return Program ? int32(Program->capacity) : 0; }

    UFUNCTION(BlueprintPure, Category = "Libera GPU")
    ELiberaGpuExecutionMode GetExecutionMode() const { return ELiberaGpuExecutionMode::GpuRegisterInterpreter; }

    const FProgram& GetProgram() const { return Program; } // null: nothing was imported
    const TArray<FLiberaGpuFlowStep>& GetFlow() const { return Flow; }
    // By the index of Program::resources; null for a builtin or a generated one.
    const TArray<TObjectPtr<UTexture2D>>& GetTextures() const { return Textures; }

#if WITH_EDITORONLY_DATA
    UPROPERTY(VisibleAnywhere, Instanced, Category = "Import Settings")
    TObjectPtr<UAssetImportData> AssetImportData;
#endif

private:
    UPROPERTY()
    TArray<uint8> Bundle;
    UPROPERTY()
    TArray<TObjectPtr<UTexture2D>> Textures;
    FProgram Program;
    TArray<FLiberaGpuFlowStep> Flow;
    FString LoadError;
};
