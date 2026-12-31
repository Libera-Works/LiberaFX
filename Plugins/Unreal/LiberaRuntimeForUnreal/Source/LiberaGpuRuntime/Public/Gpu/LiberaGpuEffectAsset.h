#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"
#include "LiberaGpuEffectAsset.generated.h"

class UAssetImportData;
class UTexture2D;

UENUM(BlueprintType)
enum class ELiberaGpuExecutionMode : uint8
{
    GpuRegisterInterpreter
};

USTRUCT()
struct FLiberaGpuKernelPacket
{
    GENERATED_BODY()

    UPROPERTY()
    FString Id;

    UPROPERTY()
    bool bUpdate = false;

    UPROPERTY()
    TArray<uint8> Bytes;
};

USTRUCT()
struct FLiberaGpuTextureBinding
{
    GENERATED_BODY()

    UPROPERTY()
    FString Id;

    UPROPERTY()
    TObjectPtr<UTexture2D> Texture;

    UPROPERTY()
    bool bBuiltinWhite = false;

    // Scene Depth slot (W7c, "builtin:sceneDepth"): the view's captured linear depth.
    UPROPERTY()
    bool bSceneDepth = false;

    UPROPERTY()
    FString GeneratedProducerNodeId;

    // The producer's fluid output (liberafx::gpu_payload::GeneratedOutput), as Core's payload reader gives it.
    UPROPERTY()
    uint32 GeneratedOutput = 0;

    bool IsGenerated() const { return !GeneratedProducerNodeId.IsEmpty(); }
    liberafx::gpu_payload::GeneratedOutput GetGeneratedOutput() const
    {
        return static_cast<liberafx::gpu_payload::GeneratedOutput>(GeneratedOutput);
    }
};

USTRUCT()
struct FLiberaGpuFlowStep
{
    GENERATED_BODY()
    UPROPERTY()
    bool bSpriteAnimation = false;
    UPROPERTY()
    int32 SpritePartCount = 0;
    UPROPERTY()
    TArray<float> SpriteValues;
    // Crossfade between flipbook frames (the blend channel follows the fractional frame).
    UPROPERTY()
    bool bFrameBlend = false;
    // #168 Sprite / Model: the per-particle draw order (0 none, 1 view depth, 2 distance, 3 oldest, 4 youngest first).
    UPROPERTY()
    int32 SortMode = 0;
    // #226 the method (0 exact, 1 cells, 2 buckets) and its resolution; Cells / Buckets cut the renderer's Fixed bounds
    // box (effect space; bSortBox false = no box, sorted exactly).
    UPROPERTY()
    int32 SortMethod = 0;
    UPROPERTY()
    int32 SortResolution = 0;
    UPROPERTY()
    bool bSortBox = false;
    UPROPERTY()
    FVector SortBoxCenter = FVector::ZeroVector;
    UPROPERTY()
    FVector SortBoxExtent = FVector::ZeroVector;

    UPROPERTY()
    FString Kind;

    UPROPERTY()
    FGuid RendererId;

    UPROPERTY()
    int32 Index = INDEX_NONE;

    UPROPERTY()
    FString Id;

    UPROPERTY()
    float SizeScale = 1;

    // Compiled Render Graph of a RenderSprite step: Render-stage register packet and the
    // float offsets of its Sprite contract outputs in the per-particle output row.
    UPROPERTY()
    TArray<uint8> RenderPacket;

    UPROPERTY()
    int32 RenderStride = 0;

    // #225, #394: which rows the particles have (LbGpuLayout.generated.h): the program's layout word, or
    // liberafx::gpu::gpuUploadLayout for uploaded CPU particles. Set at run time, never saved.
    uint32 ParticleLayout = liberafx::gpu::kLbGpuFullParticleLayout;

    UPROPERTY()
    int32 RenderPositionSlot = 0;

    UPROPERTY()
    int32 RenderRightSlot = 0;

    UPROPERTY()
    int32 RenderUpSlot = 0;

    UPROPERTY()
    int32 RenderSizeSlot = 0;

    UPROPERTY()
    int32 RenderColorSlot = 0;

    // A GPU Model Renderer step ("builtin:model"): no texture and no raster pass of its own; the
    // engine model draws through engine instancing. Its Render Graph declares position, xAxis
    // (RenderRightSlot), yAxis (RenderUpSlot), zAxis, scale and color.
    UPROPERTY()
    bool bModel = false;

    UPROPERTY()
    int32 RenderZAxisSlot = 0;

    UPROPERTY()
    int32 RenderScaleSlot = 0;

    // #300 Sprite / Model: the material parameters every instance holds (liberafx::draw::MaterialParameters): four custom
    // data channels per block from ParameterFirstChannel, read from the output row at the block's offset, or (offset
    // negative) the block's four values. No blocks: no parameters.
    UPROPERTY()
    int32 ParameterFirstChannel = 0;

    UPROPERTY()
    TArray<int32> ParameterOffsets;

    UPROPERTY()
    TArray<float> ParameterValues;

    // #351: the block with the place in a Vertex Animation (its offset is one number of the output row); -1: none.
    UPROPERTY()
    int32 ParameterAnimationBlock = INDEX_NONE;

    // A GPU Metaball Renderer step ("builtin:metaball"): extracts a fused Marching Cubes mesh
    // from position, radius (RenderRightSlot), weight (RenderUpSlot) and color (RenderColorSlot).
    UPROPERTY()
    bool bMetaball = false;

    UPROPERTY()
    float MetaballIsoLevel = 0.5f;

    UPROPERTY()
    float MetaballVoxelSize = 0.1f;

    UPROPERTY()
    int32 MetaballMaxGridResolution = 48;

    // #175 a GPU Decal Renderer step ("builtin:decal"): its Render Graph rows (position, xAxis (RenderRightSlot), yAxis
    // (RenderUpSlot), zAxis, size (RenderScaleSlot) and color) are read back and placed as engine decals.
    UPROPERTY()
    bool bDecal = false;

    // #150 a GPU Light Renderer step ("builtin:light"): its rows are position, color (RenderRightSlot), brightness (RenderUpSlot)
    // and radius (RenderZAxisSlot).
    UPROPERTY()
    bool bLight = false;

    // Its rows become objects of the scene: they are read back, and no instances are drawn.
    bool MakesObjects() const { return bDecal || bLight; }
};

// W6-3: this program's particles are a World Field source with these tags. While a Collect Libera
// Particles Field takes them, the runtime reduces the particles on the GPU to Slots coarse cells
// of size Cell (LiberaGpuFieldReduce.usf) and reads the table back asynchronously.
USTRUCT()
struct FLiberaGpuFieldSource
{
    GENERATED_BODY()
    UPROPERTY() TArray<FString> Tags;
    UPROPERTY() float Cell = 0.5f;
    UPROPERTY() int32 Slots = 0; // 0: not a source
    bool IsSource() const { return Slots > 0 && !Tags.IsEmpty(); }
};

// Particle Field (#120, docs/design/field-kinds.md §10.6): one Field this program's particles feed
// (GpuProgramDelivery.ParticleFields). While the Field takes the source, the runtime gathers the particles into the
// Field's grid on the GPU (LiberaGpuFieldGather.usf: fixed-point cloud-in-cell, 4 words a cell) and reads it back
// asynchronously. BoxMin and Cell are in effect world; the pass maps simulation positions there through the
// system's Draw Matrix (liberafx::particle_field::gridFromSimulation). Channel: 0 density, 1 velocity, 2 a custom
// attribute (CustomOffset, its first word in the particle; CustomWidth lanes).
USTRUCT()
struct FLiberaGpuParticleFieldGather
{
    GENERATED_BODY()
    UPROPERTY() int32 Field = 0; // the Field table row
    UPROPERTY() FVector BoxMin = FVector::ZeroVector;
    UPROPERTY() double Cell = 0.5;
    UPROPERTY() FIntVector Dims = FIntVector(1, 1, 1);
    UPROPERTY() int32 Channel = 0;
    UPROPERTY() int32 CustomOffset = 0;
    UPROPERTY() int32 CustomWidth = 0;
    int32 CellCount() const { return Dims.X * Dims.Y * Dims.Z; }
};

// #140 (docs/design/gpu-point-set-sources.md): a Point Set this program publishes (GpuProgramDelivery.pointSetPublishes).
// Set is the index in its scope's Point Set table; the source is the particles (Topology = -1) or the publish-only
// GetTopologyDraws()[Topology]. Points / Primitives are the region's capacities, Slots the elements the publish kernels
// walk (the particle capacity or the topology's point buffer), RegionWords + ScratchWords the snapshot buffer's words.
// Events (#175, docs/design/event-points.md §6): the event kinds of an Event Points publish (1 deaths | 2 Emit Event),
// 0 for Particle Points; an events publish walks the system's Events buffer (Slots = 2 x capacity). 4 (#193, alone): the
// links its Constraint broke (Slots = 10 x capacity; the last eight capacities are the links).
USTRUCT()
struct FLiberaGpuPointSetPublishDesc
{
    GENERATED_BODY()
    UPROPERTY() uint32 Set = 0;
    UPROPERTY() int32 Topology = -1;
    UPROPERTY() uint32 Points = 0;
    UPROPERTY() uint32 Primitives = 0;
    UPROPERTY() uint32 Slots = 0;
    UPROPERTY() uint32 RegionWords = 0;
    UPROPERTY() uint32 ScratchWords = 0;
    UPROPERTY() uint32 Events = 0;
};

// #399: a Point Set that the water of a Fluid 3D fills (docs/design/fluid-spray.md): Amount points a second from a square metre at
// full strength, FromSpeed m/s.
struct FLiberaGpuFluidSurfaceEvents
{
    FLiberaGpuPointSetPublishDesc Publish;
    float Amount = 0;
    float FromSpeed = 0;
};

// #108, #193, #469: one Constraint of the program (metadata.constraints, docs/design/constraint-domain.md), in the order they
// run. The runtime dispatches LiberaGpuConstraint.usf (LiberaGpuConstraints.h): Begin after Spawn, then for each Constraint its links
// (Reset / Gather of each link topology draw that names it / Link) and Solve Substeps x Iterations times and Finish; the first
// one's links before Update. Offsets count the 32-bit words of a particle from its start: LinkOffset and
// RestOffset are the Constraint's own; RestScaleOffset and TensionOffset are 0xffffffff when the program has no such attribute.
USTRUCT()
struct FLiberaGpuConstraints
{
    GENERATED_BODY()
    UPROPERTY() uint32 Iterations = 8;
    UPROPERTY() uint32 Substeps = 1;
    UPROPERTY() float Compliance = 0;
    UPROPERTY() float BendCompliance = 0.001f;
    UPROPERTY() float Damping = 0.01f;
    UPROPERTY() float BreakStretch = 0;
    UPROPERTY() uint32 IdOffset = 0;
    UPROPERTY() uint32 PrevOffset = 0;
    UPROPERTY() uint32 RestOffset = 0;
    UPROPERTY() uint32 InvMassOffset = 0;
    UPROPERTY() uint32 LinkOffset = 0;
    UPROPERTY() uint32 RestScaleOffset = 0xffffffffu;
    UPROPERTY() uint32 TensionOffset = 0xffffffffu;
    // For all shapes: the metres a particle keeps from a surface, and the share of its sliding a substep takes.
    UPROPERTY() float CollideRadius = 0;
    UPROPERTY() float CollideFriction = 0;
    // Constraint Shapes, two a shape: center and kind (0 Plane, 1 Sphere, 2 Box; + 4 inside), then the size.
    UPROPERTY() TArray<FVector4f> Shapes;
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
// Core's spray of a Fluid 3D as the runtime keeps it.
LIBERAGPURUNTIME_API TArray<FLiberaGpuFluidSurfaceEvents> LiberaGpuFluidSurfaceEventsFrom(const std::vector<liberafx::gpu_payload::SurfaceEvents>& events);
// Core's fluid grid (liberafx::gpu_payload::FluidField: tags, then the grid when they are set) as the runtime keeps it.
LIBERAGPURUNTIME_API FLiberaGpuFluidField LiberaGpuFluidFieldFrom(const liberafx::gpu_payload::FluidField& field);
// Core's Field source (GPU particles and Fluid 3D) as the runtime keeps it; absent: not a source.
LIBERAGPURUNTIME_API FLiberaGpuFieldSource LiberaGpuFieldSourceFrom(const std::optional<liberafx::gpu_payload::FieldSource>& source);
// A Core node id (compiler big-endian GUID bytes) as an FGuid.
LIBERAGPURUNTIME_API FGuid LiberaGpuGuid(const liberafx::gpu_payload::Id& id);

// W6-2: a Ribbon renderer of this program's particles. The runtime builds the Trail / Chain / Radial
// strips from the particle buffer on the GPU (LiberaGpuTopologyBuild.usf) and draws them with one
// indirect draw (LiberaGpuTopologyDraw.usf). Rule: 0 chain, 1 trail, 2 radial (LIBERA_RIBBON_TOPOLOGY_*).
USTRUCT()
struct FLiberaGpuTopologyDraw
{
    GENERATED_BODY()
    UPROPERTY() FGuid NodeId;
    UPROPERTY() uint32 Rule = 0;
    UPROPERTY() uint32 TrailPoints = 0;
    UPROPERTY() float MaxAge = 0;
    UPROPERTY() float MaxSegment = 0;
    UPROPERTY() float TailWidth = 1;
    UPROPERTY() float TailAlpha = 1;
    UPROPERTY() float MinDistance = 0;
    UPROPERTY() float MaxLength = 0; // #149 Trail Max Length (the kernels' Center.w)
    // Without a material: 0 follows the camera's exposure, 1 looks the same at every exposure (LiberaCompensatedLight).
    UPROPERTY() float ExposureCompensation = 0;
    // #409 Interpolate: the pieces of every link (1: no added points) and their curve (0 Catmull-Rom, 1 B-spline, 2 linear).
    UPROPERTY() uint32 Subdivisions = 1;
    UPROPERTY() uint32 Curve = 0;
    UPROPERTY() FVector3f Center = FVector3f::ZeroVector;
    UPROPERTY() float Width = 1;
    UPROPERTY() FLinearColor Tint = FLinearColor::White;
    UPROPERTY() bool bCameraFacing = true;
    UPROPERTY() bool bCrossRibbon = false;
    // #186: the renderer's Loop (Build closes every strip of three or more points).
    UPROPERTY() bool bLoop = false;
    // #286: drawn by a Direct Draw's card: built with DrawRows alone (identity when empty), not on top of the system's.
    UPROPERTY() bool bDirect = false;
    // #146/#185: the renderer's quality / LOD entry in its scope's drawLevels (-1 = every tier and band).
    UPROPERTY() int32 LodEntry = -1;
    UPROPERTY() FVector3f Up = FVector3f(0, 1, 0);
    // #89: LIBERA_RIBBON_UV_* and the shader's Uv constant (GpuShared/GpuRibbonUv.lsl).
    UPROPERTY() uint32 UvMode = 0;
    UPROPERTY() FVector4f Uv = FVector4f(0, 0, 0, 0);
    UPROPERTY() float SizeScale = 1;
    // Neighbour rules (3 spatial, 4 shortest path, 5 propagation; topology-ops-restore T2) and the Filter.
    UPROPERTY() float Radius = 0;
    UPROPERTY() uint32 MaxNeighbors = 0;
    UPROPERTY() float MaxDistance = 0;
    UPROPERTY() uint32 Metric = 0;
    UPROPERTY() uint32 Falloff = 0;
    UPROPERTY() uint32 Aggregate = 0;
    UPROPERTY() uint32 Passes = 0;
    UPROPERTY() float BlendWeight = 0;
    UPROPERTY() bool bIncludeSelf = false;
    UPROPERTY() float FilterLength = 0;
    // Custom Topology (rule 7, custom-topology-plan): the rule graph's Render-stage register packet,
    // its output row (Link To, Width and Color offsets), wrap, and per input (kind, pick, parameter, 0).
    UPROPERTY() TArray<uint8> CustomPacket;
    UPROPERTY() uint32 CustomStride = 0;
    UPROPERTY() uint32 CustomLinkTo = 0;
    UPROPERTY() uint32 CustomWidth = 0;
    UPROPERTY() uint32 CustomColor = 0;
    UPROPERTY() bool bCustomWrap = false;
    UPROPERTY() TArray<FVector4f> CustomInputs;
    // #92: the Ribbon renderer's own Draw Matrix rows (four FloatX4 values in the program's scope) when connected;
    // it applies on top of the system's Draw Matrix. Empty: identity.
    UPROPERTY() TArray<FGuid> DrawRows;
    // #562: the nodes of Width (Float) and Tint (FloatX4), read in every frame; empty: the numbers above.
    UPROPERTY() TArray<FGuid> LookNodes;
    // #128: the Ribbon renderer's non-default Render Graph (Render-stage register packet, Ribbon contract), its output
    // row of RenderStride floats (12, or 15 with a Width Direction, #494),
    // evaluated per built point by GpuTopologyRender. Empty: the default graph, the built points draw as they are.
    UPROPERTY() TArray<uint8> RenderPacket;
    UPROPERTY() uint32 RenderStride = 12;
    // #140: built only to publish GPU Topology Points (a pointSetPublishes entry names it); never drawn.
    UPROPERTY() bool bPublishOnly = false;
    // #193: a Constraint Solver link topology (publish-only): 1 Stretch, 2 Bend. Built with the identify bit.
    UPROPERTY() uint32 Links = 0;
    // #469: of one, the Constraint it feeds, and the number of Constraints that run before it is built (0: before Update).
    UPROPERTY() uint32 Constraint = 0;
    UPROPERTY() uint32 Group = 0;
    // #479 Surface Edges: the Point Set of the scope whose edges join the particles (SetTopologySurface).
    UPROPERTY() int32 SurfaceSet = -1;
    // #181, #341: a material on the card's Material pin: the spawnable component draws the strips as a surface with it
    // (ULiberaGpuEffectRuntime::WriteTopologySurface) and the strip pass skips it. Otherwise the strip pass draws it white.
    UPROPERTY() bool bSurface = false;
    // #341: the rows of particle values behind every point and trail point, for the Procedural Material and the Render Graph
    // (gpu::TopologyDraw::valueRows), and #225 the attributes that the lanes of all but the first hold (pointValues).
    UPROPERTY() uint32 ValueRows = 0;
    UPROPERTY() TArray<uint32> PointValues;
    // #181: the triangles' vertex capacity of a surface (TopologyDraw::surfaceVertices).
    UPROPERTY() uint32 SurfaceVertices = 0;
    uint32 Planes() const { return bCrossRibbon ? 2u : 1u; }
    bool Custom() const { return Rule == 7; }
    // Worst-case built points: a trail's history plus its head, two per radial line or path link,
    // two per neighbour pair (at most capacity x neighbours), one per chain point; a Loop (#186) adds a seam point per
    // ring (liberafx::gpu::TopologyDraw::builtCapacity).
    uint32 BuiltCapacity(int32 capacity) const
    {
        const uint32 points = uint32(capacity) * (Rule == 1 ? TrailPoints + 1 : Rule == 2 || Rule == 4 || Rule == 7 ? 2u : Rule == 3 || Rule == 5 ? 2u * MaxNeighbors : Rule == 9 ? 6u : 1u);
        return FMath::Max(bLoop ? points + points / 3u + 1u : points, 2u);
    }
    // Worst-case drawn and published points: with Interpolate Subdivisions times as many.
    uint32 PointCapacity(int32 capacity) const { return BuiltCapacity(capacity) * Subdivisions; }
    // The CurvePieces constant of the draw and of the Render Graph: only Catmull-Rom swings (TopologyDraw::curvePieces).
    uint32 CurvePieces() const { return Curve == 0 ? Subdivisions : 1u; }
};

UCLASS(BlueprintType)
class LIBERAGPURUNTIME_API ULiberaGpuEffectAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    float GetAuthoredSpawnRate() const { return AuthoredSpawnRate; }
    bool HasDynamicSpawnRate() const { return bDynamicSpawnRate; }
    static constexpr int32 MaximumBundleBytes = 16 * 1024 * 1024;
    // #225: register words per particle and kernel (liberafx::gpu::kLbGpuMaxRegisterWords).
    static constexpr int32 MaximumRegisters = 512;
    static constexpr uint64 MaximumGpuBytes = 256ull * 1024 * 1024;

    // A texture identity (an engine object path, or a package identity the caller resolves) to its UTexture2D; null
    // when it is missing or not a Texture2D. builtin:white and builtin:sceneDepth never reach it.
    using FTextureResolver = TFunctionRef<UTexture2D*(const FString& identity)>;
    // Import is transactional: no field changes unless the whole program reads. Core reads and checks it
    // (liberafx/engine/Gpu/LbGpuPayload.h); ImportBundle reads a standalone .lfxgpu file (an LFGE block with one program) and loads its
    // textures by object path.
    bool ImportBundle(TConstArrayView<uint8> bundle, FString& error);
    bool ImportProgram(const liberafx::gpu_payload::Program& program, FTextureResolver resolve, FString& error);
    bool ValidateProgram(FString& error) const;
    static ULiberaGpuEffectAsset* CreateInMemory(UObject* outer, TConstArrayView<uint8> bundle, FString& error);
    static ULiberaGpuEffectAsset* CreateInMemory(UObject* outer, const liberafx::gpu_payload::Program& program,
        FTextureResolver resolve, FString& error);
#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& context) const override;
#endif

    UFUNCTION(BlueprintPure, Category = "Libera GPU")
    int32 GetCapacity() const { return Capacity; }
    /// #274: why this program's instances cannot run in one dispatch per step (None: they can). Imported programs only.
    liberafx::gpu_batch::Fallback GetBatchFallback() const { return BatchFallback; }
    // #225: which rows of 16 bytes a particle has (LbGpuLayout.generated.h), from the header of the Spawn kernel.
    uint32 GetParticleLayout() const;

    UFUNCTION(BlueprintPure, Category = "Libera GPU")
    ELiberaGpuExecutionMode GetExecutionMode() const { return ELiberaGpuExecutionMode::GpuRegisterInterpreter; }

    const TArray<FLiberaGpuKernelPacket>& GetKernels() const { return Kernels; }
    const TArray<FLiberaGpuFlowStep>& GetFlow() const { return Flow; }
    const TArray<FLiberaGpuTextureBinding>& GetTextures() const { return Textures; }
    const TArray<FLiberaGpuTopologyDraw>& GetTopologyDraws() const { return TopologyDraws; }
    const FLiberaGpuFieldSource& GetFieldSource() const { return FieldSource; }
    const TArray<FLiberaGpuParticleFieldGather>& GetParticleFields() const { return ParticleFields; }
    const TArray<FLiberaGpuPointSetPublishDesc>& GetPointSetPublishes() const { return PointSetPublishes; }
    // #212: K children per event of the Event Points set at scope index GetEventSpawnSet(), on the GPU (0: none).
    uint32 GetEventSpawnSet() const { return EventSpawnSet; }
    uint32 GetEventSpawnPerEvent() const { return EventSpawnPerEvent; }
    const TArray<FLiberaGpuConstraints>& GetConstraints() const { return Constraints; }
    const FString& GetContentHash() const { return ContentHash; }

#if WITH_EDITORONLY_DATA
    UPROPERTY(VisibleAnywhere, Instanced, Category = "Import Settings")
    TObjectPtr<UAssetImportData> AssetImportData;
#endif

private:
    UPROPERTY()
    int32 Capacity = 0;
    liberafx::gpu_batch::Fallback BatchFallback = liberafx::gpu_batch::Fallback::Disabled; // #274: set by ImportProgram
    UPROPERTY()
    float AuthoredSpawnRate = -1;
    UPROPERTY()
    bool bDynamicSpawnRate = false;

    UPROPERTY()
    FString ContentHash;

    UPROPERTY()
    TArray<FLiberaGpuKernelPacket> Kernels;

    UPROPERTY()
    TArray<FLiberaGpuFlowStep> Flow;

    UPROPERTY()
    TArray<FLiberaGpuTextureBinding> Textures;

    UPROPERTY()
    TArray<FLiberaGpuTopologyDraw> TopologyDraws;

    UPROPERTY()
    FLiberaGpuFieldSource FieldSource;

    UPROPERTY()
    TArray<FLiberaGpuParticleFieldGather> ParticleFields;

    UPROPERTY()
    TArray<FLiberaGpuPointSetPublishDesc> PointSetPublishes;

    UPROPERTY()
    uint32 EventSpawnSet = 0;

    UPROPERTY()
    uint32 EventSpawnPerEvent = 0;

    UPROPERTY()
    TArray<FLiberaGpuConstraints> Constraints;
};
