#pragma once

// Generated from Editor/Assets/Package/Blocks.json by Tools/Write-PackageBlocks.py. DO NOT EDIT.

#include "liberafx/engine/Package/LbPackageBlock.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace liberafx::blocks {

enum class GpuStage : std::uint32_t { Spawn, Update };
enum class GpuFlowKind : std::uint32_t { Spawn, Update, RenderSprite };
enum class GpuResourceKind : std::uint32_t { Texture2D, SceneDepth };
enum class GpuFluidOutput : std::uint32_t { DyeOutput, ColorOutput, FieldOutput };
enum class GpuRendererKind : std::uint32_t { Sprite, Model, Metaball, Decal, Light };
enum class GpuSortMode : std::uint32_t { None, ViewDepth, Distance, OldestFirst, YoungestFirst };
enum class GpuSortMethod : std::uint32_t { Exact, Cells, Buckets };
enum class GpuTopologyRule : std::uint32_t { Chain, Trail, Radial, Spatial, ShortestPath, Propagation, Sequential, Custom, SurfaceEdges };
enum class GpuLightType : std::uint32_t { Fake, Engine };
enum class GpuParameterKind : std::uint32_t { None, Scalar, Vector };
enum class GpuTargetKind : std::uint32_t { Framebuffer, RenderTexture };
enum class GpuBlend : std::uint32_t { None, Add, Max, Alpha, Multiply };
enum class GpuBoundsMode : std::uint32_t { Auto, Fixed, Camera };
enum class GpuFluid2DModel : std::uint32_t { Smoke, FreeSurface, ShallowWater, Combustion, FlowMap };
enum class GpuFluid3DModel : std::uint32_t { Smoke, Combustion, Water };
enum class GpuLightSource : std::uint32_t { None, Scene, Own };
enum class GpuLightDetail : std::uint32_t { Fine, Coarse };
enum class GpuForceKind : std::uint32_t { Acceleration, Noise, CurlNoise, CellPosition, Time, Density, Temperature, Add, Multiply, Sine, Smoothstep };
enum class GpuProducerKind : std::uint32_t { Fluid2D, Fluid3D };

// LFGE: The GPU work of one scope: its programs, fluids and their draws. A scope without any has no block.

struct GpuScopeRecord;
struct GpuContainerRecord;
struct GpuProgramRecord;
struct GpuMetadataRecord;
struct GpuKernelRecord;
struct GpuKernelInfoRecord;
struct GpuFlowStepRecord;
struct GpuResourceRecord;
struct GpuResourcePathRecord;
struct GpuGeneratedResourceRecord;
struct GpuConstraintRecord;
struct GpuConstraintShapeRecord;
struct GpuRendererRecord;
struct GpuTopologyDrawRecord;
struct GpuPointValueRecord;
struct GpuCustomTopologyRecord;
struct GpuRenderGraphRecord;
struct GpuRenderOutputRecord;
struct GpuOperatorRecord;
struct GpuOperatorPackRecord;
struct GpuSpriteAnimationRecord;
struct GpuSoftParticlesRecord;
struct GpuMaterialParameterRecord;
struct GpuMetaballRecord;
struct GpuDecalRecord;
struct GpuLightRecord;
struct GpuModelRecord;
struct GpuMaterialRecord;
struct GpuTextureRecord;
struct GpuInputRecord;
struct GpuInputParameterRecord;
struct GpuTargetRecord;
struct GpuBoundsRecord;
struct GpuParticleFieldRecord;
struct GpuPointSetPublishRecord;
struct GpuPublishedValueRecord;
struct GpuEventSpawnRecord;
struct GpuFluid2DRecord;
struct GpuFluid2DSettingsRecord;
struct GpuFluidLookRecord;
struct GpuFluid3DRecord;
struct GpuFieldSourceRecord;
struct GpuFluid3DSettingsRecord;
struct GpuFluidLightRecord;
struct GpuForceRecord;
struct GpuFluidGridRecord;
struct GpuSurfaceEventsRecord;
struct GpuTagRecord;
struct GpuGeneratedDrawBindingRecord;
struct GpuAncestorProducerRecord;
struct GpuParentScopeRecord;

// The GPU work of one scope; the only record of its table.
struct GpuScopeRecord final
{
    static constexpr std::uint32_t kLbTable = 0;
    Rows<GpuContainerRecord> containers;
    Rows<GpuProgramRecord> programs;
    Rows<GpuFluid2DRecord> fluids2D;
    Rows<GpuFluid3DRecord> fluids3D;
    Rows<GpuGeneratedDrawBindingRecord> generatedDrawBindings;
    Rows<GpuAncestorProducerRecord> ancestorProducers;
    Rows<GpuParentScopeRecord> parentScopes;
};
static_assert(sizeof(GpuScopeRecord) == 56 && alignof(GpuScopeRecord) == 4 && std::is_trivially_copyable_v<GpuScopeRecord>);
static_assert(offsetof(GpuScopeRecord, containers) == 0);
static_assert(offsetof(GpuScopeRecord, programs) == 8);
static_assert(offsetof(GpuScopeRecord, fluids2D) == 16);
static_assert(offsetof(GpuScopeRecord, fluids3D) == 24);
static_assert(offsetof(GpuScopeRecord, generatedDrawBindings) == 32);
static_assert(offsetof(GpuScopeRecord, ancestorProducers) == 40);
static_assert(offsetof(GpuScopeRecord, parentScopes) == 48);
inline constexpr FieldInfo kLbGpuScopeFields[] = {
    {"containers", FieldType::Rows, false, 1u, 0u, 1u, 16u},
    {"programs", FieldType::Rows, false, 1u, 8u, 2u, 16u},
    {"fluidPrograms", FieldType::Rows, true, 1u, 16u, 37u, 16u},
    {"fluid3DPrograms", FieldType::Rows, true, 1u, 24u, 40u, 16u},
    {"generatedDrawBindings", FieldType::Rows, true, 1u, 32u, 48u, 64u},
    {"ancestorProducers", FieldType::Rows, true, 1u, 40u, 49u, 4294967295u},
    {"parentScopes", FieldType::Rows, true, 1u, 48u, 50u, 128u},
};

// A GPU card of the scope, in the order of the graph.
struct GpuContainerRecord final
{
    static constexpr std::uint32_t kLbTable = 1;
    Id id;
};
static_assert(sizeof(GpuContainerRecord) == 16 && alignof(GpuContainerRecord) == 1 && std::is_trivially_copyable_v<GpuContainerRecord>);
static_assert(offsetof(GpuContainerRecord, id) == 0);
inline constexpr FieldInfo kLbGpuContainerFields[] = {
    {"id", FieldType::Id, false, 1u, 0u, 0u, 0u},
};

// A GPU particle system. A program that is delivered alone may have no nodeId.
struct GpuProgramRecord final
{
    static constexpr std::uint32_t kLbTable = 2;
    Id nodeId; // or none
    Rows<GpuMetadataRecord> metadata;
    Rows<GpuKernelRecord> registerKernels;
    Rows<GpuResourcePathRecord> resourceAssetPaths;
    Rows<GpuGeneratedResourceRecord> generatedResources;
    Rows<GpuRendererRecord> rendererBindings;
    Rows<GpuTopologyDrawRecord> topologyDraws;
    Rows<GpuFieldSourceRecord> fieldSource;
    Rows<GpuParticleFieldRecord> particleFields;
    Rows<GpuPointSetPublishRecord> pointSetPublishes;
    Rows<GpuEventSpawnRecord> eventSpawn;
};
static_assert(sizeof(GpuProgramRecord) == 96 && alignof(GpuProgramRecord) == 4 && std::is_trivially_copyable_v<GpuProgramRecord>);
static_assert(offsetof(GpuProgramRecord, nodeId) == 0);
static_assert(offsetof(GpuProgramRecord, metadata) == 16);
static_assert(offsetof(GpuProgramRecord, registerKernels) == 24);
static_assert(offsetof(GpuProgramRecord, resourceAssetPaths) == 32);
static_assert(offsetof(GpuProgramRecord, generatedResources) == 40);
static_assert(offsetof(GpuProgramRecord, rendererBindings) == 48);
static_assert(offsetof(GpuProgramRecord, topologyDraws) == 56);
static_assert(offsetof(GpuProgramRecord, fieldSource) == 64);
static_assert(offsetof(GpuProgramRecord, particleFields) == 72);
static_assert(offsetof(GpuProgramRecord, pointSetPublishes) == 80);
static_assert(offsetof(GpuProgramRecord, eventSpawn) == 88);
inline constexpr FieldInfo kLbGpuProgramFields[] = {
    {"nodeId", FieldType::Id, true, 1u, 0u, 0u, 0u},
    {"metadata", FieldType::Row, false, 1u, 16u, 3u, 1u},
    {"registerKernels", FieldType::Rows, false, 1u, 24u, 4u, 2u},
    {"resourceAssetPaths", FieldType::Rows, false, 1u, 32u, 8u, 4u},
    {"generatedResources", FieldType::Rows, true, 1u, 40u, 9u, 4u},
    {"rendererBindings", FieldType::Rows, false, 1u, 48u, 12u, 64u},
    {"topologyDraws", FieldType::Rows, true, 1u, 56u, 13u, 8u},
    {"fieldSource", FieldType::Row, true, 1u, 64u, 41u, 1u},
    {"particleFields", FieldType::Rows, true, 1u, 72u, 33u, 256u},
    {"pointSetPublishes", FieldType::Rows, true, 1u, 80u, 34u, 8u},
    {"eventSpawn", FieldType::Row, true, 1u, 88u, 36u, 1u},
};

// What an engine needs beside the packets of a program.
struct GpuMetadataRecord final
{
    static constexpr std::uint32_t kLbTable = 3;
    double spawnRate;
    Name programId;
    Name contentHash;
    std::uint32_t capacity;
    std::uint32_t particleStride;
    std::uint32_t customFloatStride;
    std::uint32_t hasSpawnRate;
    std::uint32_t dynamicSpawnRate;
    Rows<GpuKernelInfoRecord> kernels;
    Rows<GpuFlowStepRecord> flow;
    Rows<GpuResourceRecord> resources;
    Rows<GpuConstraintRecord> constraints;
    std::uint32_t zero;
};
static_assert(sizeof(GpuMetadataRecord) == 72 && alignof(GpuMetadataRecord) == 8 && std::is_trivially_copyable_v<GpuMetadataRecord>);
static_assert(offsetof(GpuMetadataRecord, spawnRate) == 0);
static_assert(offsetof(GpuMetadataRecord, programId) == 8);
static_assert(offsetof(GpuMetadataRecord, contentHash) == 12);
static_assert(offsetof(GpuMetadataRecord, capacity) == 16);
static_assert(offsetof(GpuMetadataRecord, particleStride) == 20);
static_assert(offsetof(GpuMetadataRecord, customFloatStride) == 24);
static_assert(offsetof(GpuMetadataRecord, hasSpawnRate) == 28);
static_assert(offsetof(GpuMetadataRecord, dynamicSpawnRate) == 32);
static_assert(offsetof(GpuMetadataRecord, kernels) == 36);
static_assert(offsetof(GpuMetadataRecord, flow) == 44);
static_assert(offsetof(GpuMetadataRecord, resources) == 52);
static_assert(offsetof(GpuMetadataRecord, constraints) == 60);
inline constexpr FieldInfo kLbGpuMetadataFields[] = {
    {"spawnRate", FieldType::F64, false, 1u, 0u, 0u, 0u},
    {"programId", FieldType::Name, false, 1u, 8u, 1024u, 0u},
    {"contentHash", FieldType::Name, false, 1u, 12u, 64u, 64u},
    {"capacity", FieldType::U32, false, 1u, 16u, 0u, 0u},
    {"particleStride", FieldType::U32, false, 1u, 20u, 0u, 0u},
    {"customFloatStride", FieldType::U32, false, 1u, 24u, 0u, 0u},
    {"hasSpawnRate", FieldType::Bool, false, 1u, 28u, 0u, 0u},
    {"dynamicSpawnRate", FieldType::Bool, false, 1u, 32u, 0u, 0u},
    {"kernels", FieldType::Rows, false, 1u, 36u, 5u, 2u},
    {"flow", FieldType::Rows, false, 1u, 44u, 6u, 256u},
    {"resources", FieldType::Rows, false, 1u, 52u, 7u, 4u},
    {"constraints", FieldType::Rows, true, 1u, 60u, 10u, 8u},
};

// A simulation kernel: its LGPK packet and the names of its operators.
struct GpuKernelRecord final
{
    static constexpr std::uint32_t kLbTable = 4;
    Name id;
    GpuStage stage;
    Data packet;
    Rows<GpuOperatorRecord> operators;
    Rows<GpuOperatorPackRecord> operatorPacks;
};
static_assert(sizeof(GpuKernelRecord) == 32 && alignof(GpuKernelRecord) == 4 && std::is_trivially_copyable_v<GpuKernelRecord>);
static_assert(offsetof(GpuKernelRecord, id) == 0);
static_assert(offsetof(GpuKernelRecord, stage) == 4);
static_assert(offsetof(GpuKernelRecord, packet) == 8);
static_assert(offsetof(GpuKernelRecord, operators) == 16);
static_assert(offsetof(GpuKernelRecord, operatorPacks) == 24);
inline constexpr FieldInfo kLbGpuKernelFields[] = {
    {"id", FieldType::Name, false, 1u, 0u, 128u, 128u},
    {"stage", FieldType::Enum, false, 1u, 4u, 2u, 0u},
    {"base64", FieldType::Bytes, false, 1u, 8u, 0u, 0u},
    {"operators", FieldType::Rows, false, 1u, 16u, 18u, 65536u},
    {"operatorPacks", FieldType::Rows, false, 1u, 24u, 19u, 256u},
};

// A kernel as the metadata tells of it.
struct GpuKernelInfoRecord final
{
    static constexpr std::uint32_t kLbTable = 5;
    Name id;
    GpuStage stage;
    std::uint32_t dispatchGroupsX;
};
static_assert(sizeof(GpuKernelInfoRecord) == 12 && alignof(GpuKernelInfoRecord) == 4 && std::is_trivially_copyable_v<GpuKernelInfoRecord>);
static_assert(offsetof(GpuKernelInfoRecord, id) == 0);
static_assert(offsetof(GpuKernelInfoRecord, stage) == 4);
static_assert(offsetof(GpuKernelInfoRecord, dispatchGroupsX) == 8);
inline constexpr FieldInfo kLbGpuKernelInfoFields[] = {
    {"id", FieldType::Name, false, 1u, 0u, 128u, 128u},
    {"stage", FieldType::Enum, false, 1u, 4u, 2u, 0u},
    {"dispatchGroupsX", FieldType::U32, false, 1u, 8u, 0u, 0u},
};

// A step of the program: Spawn, Update, then one for each renderer.
struct GpuFlowStepRecord final
{
    static constexpr std::uint32_t kLbTable = 6;
    Name id;
    GpuFlowKind kind;
    Name kernelId;
};
static_assert(sizeof(GpuFlowStepRecord) == 12 && alignof(GpuFlowStepRecord) == 4 && std::is_trivially_copyable_v<GpuFlowStepRecord>);
static_assert(offsetof(GpuFlowStepRecord, id) == 0);
static_assert(offsetof(GpuFlowStepRecord, kind) == 4);
static_assert(offsetof(GpuFlowStepRecord, kernelId) == 8);
inline constexpr FieldInfo kLbGpuFlowStepFields[] = {
    {"id", FieldType::Name, false, 1u, 0u, 128u, 128u},
    {"kind", FieldType::Enum, false, 1u, 4u, 3u, 0u},
    {"kernelId", FieldType::Name, false, 1u, 8u, 128u, 128u},
};

// A texture slot of the kernels.
struct GpuResourceRecord final
{
    static constexpr std::uint32_t kLbTable = 7;
    Name id;
    GpuResourceKind kind;
    std::uint32_t slot;
};
static_assert(sizeof(GpuResourceRecord) == 12 && alignof(GpuResourceRecord) == 4 && std::is_trivially_copyable_v<GpuResourceRecord>);
static_assert(offsetof(GpuResourceRecord, id) == 0);
static_assert(offsetof(GpuResourceRecord, kind) == 4);
static_assert(offsetof(GpuResourceRecord, slot) == 8);
inline constexpr FieldInfo kLbGpuResourceFields[] = {
    {"id", FieldType::Name, false, 1u, 0u, 128u, 128u},
    {"kind", FieldType::Enum, false, 1u, 4u, 2u, 0u},
    {"register", FieldType::U32, false, 1u, 8u, 0u, 0u},
};

// The engine texture of a slot.
struct GpuResourcePathRecord final
{
    static constexpr std::uint32_t kLbTable = 8;
    Name id;
    Name path;
};
static_assert(sizeof(GpuResourcePathRecord) == 8 && alignof(GpuResourcePathRecord) == 4 && std::is_trivially_copyable_v<GpuResourcePathRecord>);
static_assert(offsetof(GpuResourcePathRecord, id) == 0);
static_assert(offsetof(GpuResourcePathRecord, path) == 4);
inline constexpr FieldInfo kLbGpuResourcePathFields[] = {
    {"id", FieldType::Name, false, 1u, 0u, 128u, 128u},
    {"path", FieldType::Name, false, 1u, 4u, 1024u, 0u},
};

// The fluid that a slot shows.
struct GpuGeneratedResourceRecord final
{
    static constexpr std::uint32_t kLbTable = 9;
    Name id;
    Id producerNodeId;
    GpuFluidOutput outputId;
};
static_assert(sizeof(GpuGeneratedResourceRecord) == 24 && alignof(GpuGeneratedResourceRecord) == 4 && std::is_trivially_copyable_v<GpuGeneratedResourceRecord>);
static_assert(offsetof(GpuGeneratedResourceRecord, id) == 0);
static_assert(offsetof(GpuGeneratedResourceRecord, producerNodeId) == 4);
static_assert(offsetof(GpuGeneratedResourceRecord, outputId) == 20);
inline constexpr FieldInfo kLbGpuGeneratedResourceFields[] = {
    {"id", FieldType::Name, false, 1u, 0u, 128u, 128u},
    {"producerNodeId", FieldType::Id, false, 1u, 4u, 0u, 0u},
    {"outputId", FieldType::Enum, false, 1u, 20u, 3u, 0u},
};

// A Constraint of the system, in the order they run.
struct GpuConstraintRecord final
{
    static constexpr std::uint32_t kLbTable = 10;
    std::uint32_t iterations;
    std::uint32_t substeps;
    float compliance;
    float bendCompliance;
    float damping;
    float breakStretch;
    float collideRadius;
    float collideFriction;
    Rows<GpuConstraintShapeRecord> shapes;
    std::uint32_t idOffset;
    std::uint32_t prevOffset;
    std::uint32_t linkOffset;
    std::uint32_t restOffset;
    std::uint32_t invMassOffset;
    std::int32_t restScaleOffset;
    std::int32_t tensionOffset;
};
static_assert(sizeof(GpuConstraintRecord) == 68 && alignof(GpuConstraintRecord) == 4 && std::is_trivially_copyable_v<GpuConstraintRecord>);
static_assert(offsetof(GpuConstraintRecord, iterations) == 0);
static_assert(offsetof(GpuConstraintRecord, substeps) == 4);
static_assert(offsetof(GpuConstraintRecord, compliance) == 8);
static_assert(offsetof(GpuConstraintRecord, bendCompliance) == 12);
static_assert(offsetof(GpuConstraintRecord, damping) == 16);
static_assert(offsetof(GpuConstraintRecord, breakStretch) == 20);
static_assert(offsetof(GpuConstraintRecord, collideRadius) == 24);
static_assert(offsetof(GpuConstraintRecord, collideFriction) == 28);
static_assert(offsetof(GpuConstraintRecord, shapes) == 32);
static_assert(offsetof(GpuConstraintRecord, idOffset) == 40);
static_assert(offsetof(GpuConstraintRecord, prevOffset) == 44);
static_assert(offsetof(GpuConstraintRecord, linkOffset) == 48);
static_assert(offsetof(GpuConstraintRecord, restOffset) == 52);
static_assert(offsetof(GpuConstraintRecord, invMassOffset) == 56);
static_assert(offsetof(GpuConstraintRecord, restScaleOffset) == 60);
static_assert(offsetof(GpuConstraintRecord, tensionOffset) == 64);
inline constexpr FieldInfo kLbGpuConstraintFields[] = {
    {"iterations", FieldType::U32, false, 1u, 0u, 0u, 0u},
    {"substeps", FieldType::U32, false, 1u, 4u, 0u, 0u},
    {"compliance", FieldType::F32, false, 1u, 8u, 0u, 0u},
    {"bendCompliance", FieldType::F32, false, 1u, 12u, 0u, 0u},
    {"damping", FieldType::F32, false, 1u, 16u, 0u, 0u},
    {"breakStretch", FieldType::F32, false, 1u, 20u, 0u, 0u},
    {"collideRadius", FieldType::F32, false, 1u, 24u, 0u, 0u},
    {"collideFriction", FieldType::F32, false, 1u, 28u, 0u, 0u},
    {"shapes", FieldType::Rows, false, 1u, 32u, 11u, 8u},
    {"idOffset", FieldType::U32, false, 1u, 40u, 0u, 0u},
    {"prevOffset", FieldType::U32, false, 1u, 44u, 0u, 0u},
    {"linkOffset", FieldType::U32, false, 1u, 48u, 0u, 0u},
    {"restOffset", FieldType::U32, false, 1u, 52u, 0u, 0u},
    {"invMassOffset", FieldType::U32, false, 1u, 56u, 0u, 0u},
    {"restScaleOffset", FieldType::I32, false, 1u, 60u, 0u, 0u},
    {"tensionOffset", FieldType::I32, false, 1u, 64u, 0u, 0u},
};

// Center and kind, then the size and 0.
struct GpuConstraintShapeRecord final
{
    static constexpr std::uint32_t kLbTable = 11;
    std::array<float, 8> values;
};
static_assert(sizeof(GpuConstraintShapeRecord) == 32 && alignof(GpuConstraintShapeRecord) == 4 && std::is_trivially_copyable_v<GpuConstraintShapeRecord>);
static_assert(offsetof(GpuConstraintShapeRecord, values) == 0);
inline constexpr FieldInfo kLbGpuConstraintShapeFields[] = {
    {"values", FieldType::F32, false, 8u, 0u, 0u, 0u},
};

// A renderer of the particles: one for each render step.
struct GpuRendererRecord final
{
    static constexpr std::uint32_t kLbTable = 12;
    double sizeScale;
    Name flowId;
    GpuRendererKind kind;
    Name material;
    Id proceduralMaterial; // or none
    Id proceduralTexture; // or none
    Id proceduralModel; // or none
    Rows<GpuMaterialRecord> materials;
    Rows<GpuTextureRecord> textures;
    Rows<GpuInputRecord> inputs;
    std::uint32_t frameBlend;
    GpuSortMode sortMode;
    GpuSortMethod sortMethod;
    std::uint32_t sortResolution;
    std::uint32_t viewDependent;
    std::int32_t animationOffset;
    Rows<GpuSpriteAnimationRecord> spriteAnimation;
    Rows<GpuSoftParticlesRecord> softParticles;
    Rows<GpuRenderGraphRecord> renderGraph;
    Rows<GpuMaterialParameterRecord> materialParameters;
    Rows<GpuTargetRecord> target;
    Rows<GpuBoundsRecord> bounds;
    Rows<GpuMetaballRecord> metaball;
    Rows<GpuDecalRecord> decal;
    Rows<GpuLightRecord> light;
    Rows<GpuModelRecord> model;
    std::uint32_t zero;
};
static_assert(sizeof(GpuRendererRecord) == 200 && alignof(GpuRendererRecord) == 8 && std::is_trivially_copyable_v<GpuRendererRecord>);
static_assert(offsetof(GpuRendererRecord, sizeScale) == 0);
static_assert(offsetof(GpuRendererRecord, flowId) == 8);
static_assert(offsetof(GpuRendererRecord, kind) == 12);
static_assert(offsetof(GpuRendererRecord, material) == 16);
static_assert(offsetof(GpuRendererRecord, proceduralMaterial) == 20);
static_assert(offsetof(GpuRendererRecord, proceduralTexture) == 36);
static_assert(offsetof(GpuRendererRecord, proceduralModel) == 52);
static_assert(offsetof(GpuRendererRecord, materials) == 68);
static_assert(offsetof(GpuRendererRecord, textures) == 76);
static_assert(offsetof(GpuRendererRecord, inputs) == 84);
static_assert(offsetof(GpuRendererRecord, frameBlend) == 92);
static_assert(offsetof(GpuRendererRecord, sortMode) == 96);
static_assert(offsetof(GpuRendererRecord, sortMethod) == 100);
static_assert(offsetof(GpuRendererRecord, sortResolution) == 104);
static_assert(offsetof(GpuRendererRecord, viewDependent) == 108);
static_assert(offsetof(GpuRendererRecord, animationOffset) == 112);
static_assert(offsetof(GpuRendererRecord, spriteAnimation) == 116);
static_assert(offsetof(GpuRendererRecord, softParticles) == 124);
static_assert(offsetof(GpuRendererRecord, renderGraph) == 132);
static_assert(offsetof(GpuRendererRecord, materialParameters) == 140);
static_assert(offsetof(GpuRendererRecord, target) == 148);
static_assert(offsetof(GpuRendererRecord, bounds) == 156);
static_assert(offsetof(GpuRendererRecord, metaball) == 164);
static_assert(offsetof(GpuRendererRecord, decal) == 172);
static_assert(offsetof(GpuRendererRecord, light) == 180);
static_assert(offsetof(GpuRendererRecord, model) == 188);
inline constexpr FieldInfo kLbGpuRendererFields[] = {
    {"sizeScale", FieldType::F64, false, 1u, 0u, 0u, 0u},
    {"flowId", FieldType::Name, false, 1u, 8u, 128u, 128u},
    {"renderer", FieldType::Enum, false, 1u, 12u, 5u, 0u},
    {"material", FieldType::Name, false, 1u, 16u, 1024u, 0u},
    {"proceduralMaterial", FieldType::Id, true, 1u, 20u, 0u, 0u},
    {"proceduralTexture", FieldType::Id, true, 1u, 36u, 0u, 0u},
    {"proceduralModel", FieldType::Id, true, 1u, 52u, 0u, 0u},
    {"materials", FieldType::Rows, true, 1u, 68u, 27u, 4294967295u},
    {"textures", FieldType::Rows, true, 1u, 76u, 28u, 4294967295u},
    {"inputs", FieldType::Rows, true, 1u, 84u, 29u, 256u},
    {"frameBlend", FieldType::Bool, false, 1u, 92u, 0u, 0u},
    {"sortMode", FieldType::Enum, false, 1u, 96u, 5u, 0u},
    {"sortMethod", FieldType::Enum, false, 1u, 100u, 3u, 0u},
    {"sortResolution", FieldType::U32, false, 1u, 104u, 0u, 0u},
    {"viewDependent", FieldType::U32, false, 1u, 108u, 0u, 0u},
    {"animationOffset", FieldType::I32, false, 1u, 112u, 0u, 0u},
    {"spriteAnimation", FieldType::Row, true, 1u, 116u, 20u, 1u},
    {"softParticles", FieldType::Row, true, 1u, 124u, 21u, 1u},
    {"renderGraph", FieldType::Row, false, 1u, 132u, 16u, 1u},
    {"materialParameters", FieldType::Rows, true, 1u, 140u, 22u, 36u},
    {"target", FieldType::Row, true, 1u, 148u, 31u, 1u},
    {"bounds", FieldType::Row, true, 1u, 156u, 32u, 1u},
    {"metaball", FieldType::Row, true, 1u, 164u, 23u, 1u},
    {"decal", FieldType::Row, true, 1u, 172u, 24u, 1u},
    {"light", FieldType::Row, true, 1u, 180u, 25u, 1u},
    {"model", FieldType::Row, true, 1u, 188u, 26u, 1u},
};

// A Ribbon renderer of the particles, a Point Set made of their links, or the links of a Constraint.
struct GpuTopologyDrawRecord final
{
    static constexpr std::uint32_t kLbTable = 13;
    Id nodeId;
    GpuTopologyRule rule;
    std::uint32_t trailPoints;
    float maxAge;
    float maxSegment;
    float tailWidth;
    float tailAlpha;
    float minDistance;
    std::uint32_t subdivisions;
    std::uint32_t curve;
    std::array<float, 3> center;
    float width;
    std::array<float, 4> tint;
    std::uint32_t cameraFacing;
    std::uint32_t crossRibbon;
    std::array<float, 3> up;
    std::uint32_t uvMode;
    std::array<float, 4> uvParams;
    float sizeScale;
    Name material;
    Id proceduralMaterial; // or none
    Rows<GpuMaterialRecord> materials;
    Rows<GpuTextureRecord> textures;
    Rows<GpuInputRecord> inputs;
    float radius;
    std::int32_t surface;
    std::uint32_t maxNeighbors;
    float maxDistance;
    std::uint32_t metric;
    std::uint32_t falloff;
    std::uint32_t aggregate;
    std::uint32_t passes;
    float blendWeight;
    std::uint32_t includeSelf;
    float filterLength;
    float maxLength;
    float exposureCompensation;
    Rows<GpuCustomTopologyRecord> custom;
    Rows<GpuPointValueRecord> pointValues;
    std::array<Id, 4> drawMatrixRowNodeIds; // or none
    std::uint32_t direct;
    Rows<GpuTargetRecord> target;
    Rows<GpuRenderGraphRecord> renderGraph;
    Rows<GpuBoundsRecord> bounds;
    std::uint32_t publishOnly;
    std::uint32_t links;
    std::uint32_t constraint;
    std::uint32_t group;
    std::uint32_t loop;
    std::uint32_t viewDependent;
};
static_assert(sizeof(GpuTopologyDrawRecord) == 356 && alignof(GpuTopologyDrawRecord) == 4 && std::is_trivially_copyable_v<GpuTopologyDrawRecord>);
static_assert(offsetof(GpuTopologyDrawRecord, nodeId) == 0);
static_assert(offsetof(GpuTopologyDrawRecord, rule) == 16);
static_assert(offsetof(GpuTopologyDrawRecord, trailPoints) == 20);
static_assert(offsetof(GpuTopologyDrawRecord, maxAge) == 24);
static_assert(offsetof(GpuTopologyDrawRecord, maxSegment) == 28);
static_assert(offsetof(GpuTopologyDrawRecord, tailWidth) == 32);
static_assert(offsetof(GpuTopologyDrawRecord, tailAlpha) == 36);
static_assert(offsetof(GpuTopologyDrawRecord, minDistance) == 40);
static_assert(offsetof(GpuTopologyDrawRecord, subdivisions) == 44);
static_assert(offsetof(GpuTopologyDrawRecord, curve) == 48);
static_assert(offsetof(GpuTopologyDrawRecord, center) == 52);
static_assert(offsetof(GpuTopologyDrawRecord, width) == 64);
static_assert(offsetof(GpuTopologyDrawRecord, tint) == 68);
static_assert(offsetof(GpuTopologyDrawRecord, cameraFacing) == 84);
static_assert(offsetof(GpuTopologyDrawRecord, crossRibbon) == 88);
static_assert(offsetof(GpuTopologyDrawRecord, up) == 92);
static_assert(offsetof(GpuTopologyDrawRecord, uvMode) == 104);
static_assert(offsetof(GpuTopologyDrawRecord, uvParams) == 108);
static_assert(offsetof(GpuTopologyDrawRecord, sizeScale) == 124);
static_assert(offsetof(GpuTopologyDrawRecord, material) == 128);
static_assert(offsetof(GpuTopologyDrawRecord, proceduralMaterial) == 132);
static_assert(offsetof(GpuTopologyDrawRecord, materials) == 148);
static_assert(offsetof(GpuTopologyDrawRecord, textures) == 156);
static_assert(offsetof(GpuTopologyDrawRecord, inputs) == 164);
static_assert(offsetof(GpuTopologyDrawRecord, radius) == 172);
static_assert(offsetof(GpuTopologyDrawRecord, surface) == 176);
static_assert(offsetof(GpuTopologyDrawRecord, maxNeighbors) == 180);
static_assert(offsetof(GpuTopologyDrawRecord, maxDistance) == 184);
static_assert(offsetof(GpuTopologyDrawRecord, metric) == 188);
static_assert(offsetof(GpuTopologyDrawRecord, falloff) == 192);
static_assert(offsetof(GpuTopologyDrawRecord, aggregate) == 196);
static_assert(offsetof(GpuTopologyDrawRecord, passes) == 200);
static_assert(offsetof(GpuTopologyDrawRecord, blendWeight) == 204);
static_assert(offsetof(GpuTopologyDrawRecord, includeSelf) == 208);
static_assert(offsetof(GpuTopologyDrawRecord, filterLength) == 212);
static_assert(offsetof(GpuTopologyDrawRecord, maxLength) == 216);
static_assert(offsetof(GpuTopologyDrawRecord, exposureCompensation) == 220);
static_assert(offsetof(GpuTopologyDrawRecord, custom) == 224);
static_assert(offsetof(GpuTopologyDrawRecord, pointValues) == 232);
static_assert(offsetof(GpuTopologyDrawRecord, drawMatrixRowNodeIds) == 240);
static_assert(offsetof(GpuTopologyDrawRecord, direct) == 304);
static_assert(offsetof(GpuTopologyDrawRecord, target) == 308);
static_assert(offsetof(GpuTopologyDrawRecord, renderGraph) == 316);
static_assert(offsetof(GpuTopologyDrawRecord, bounds) == 324);
static_assert(offsetof(GpuTopologyDrawRecord, publishOnly) == 332);
static_assert(offsetof(GpuTopologyDrawRecord, links) == 336);
static_assert(offsetof(GpuTopologyDrawRecord, constraint) == 340);
static_assert(offsetof(GpuTopologyDrawRecord, group) == 344);
static_assert(offsetof(GpuTopologyDrawRecord, loop) == 348);
static_assert(offsetof(GpuTopologyDrawRecord, viewDependent) == 352);
inline constexpr FieldInfo kLbGpuTopologyDrawFields[] = {
    {"nodeId", FieldType::Id, false, 1u, 0u, 0u, 0u},
    {"rule", FieldType::Enum, false, 1u, 16u, 9u, 0u},
    {"trailPoints", FieldType::U32, false, 1u, 20u, 0u, 0u},
    {"maxAge", FieldType::F32, false, 1u, 24u, 0u, 0u},
    {"maxSegment", FieldType::F32, false, 1u, 28u, 0u, 0u},
    {"tailWidth", FieldType::F32, false, 1u, 32u, 0u, 0u},
    {"tailAlpha", FieldType::F32, false, 1u, 36u, 0u, 0u},
    {"minDistance", FieldType::F32, false, 1u, 40u, 0u, 0u},
    {"subdivisions", FieldType::U32, false, 1u, 44u, 0u, 0u},
    {"curve", FieldType::U32, false, 1u, 48u, 0u, 0u},
    {"center", FieldType::F32, false, 3u, 52u, 0u, 0u},
    {"width", FieldType::F32, false, 1u, 64u, 0u, 0u},
    {"tint", FieldType::F32, false, 4u, 68u, 0u, 0u},
    {"cameraFacing", FieldType::Bool, false, 1u, 84u, 0u, 0u},
    {"crossRibbon", FieldType::Bool, false, 1u, 88u, 0u, 0u},
    {"up", FieldType::F32, false, 3u, 92u, 0u, 0u},
    {"uvMode", FieldType::U32, false, 1u, 104u, 0u, 0u},
    {"uvParams", FieldType::F32, false, 4u, 108u, 0u, 0u},
    {"sizeScale", FieldType::F32, false, 1u, 124u, 0u, 0u},
    {"material", FieldType::Name, false, 1u, 128u, 1024u, 0u},
    {"proceduralMaterial", FieldType::Id, true, 1u, 132u, 0u, 0u},
    {"materials", FieldType::Rows, true, 1u, 148u, 27u, 4294967295u},
    {"textures", FieldType::Rows, true, 1u, 156u, 28u, 4294967295u},
    {"inputs", FieldType::Rows, true, 1u, 164u, 29u, 256u},
    {"radius", FieldType::F32, false, 1u, 172u, 0u, 0u},
    {"surface", FieldType::I32, false, 1u, 176u, 0u, 0u},
    {"maxNeighbors", FieldType::U32, false, 1u, 180u, 0u, 0u},
    {"maxDistance", FieldType::F32, false, 1u, 184u, 0u, 0u},
    {"metric", FieldType::U32, false, 1u, 188u, 0u, 0u},
    {"falloff", FieldType::U32, false, 1u, 192u, 0u, 0u},
    {"aggregate", FieldType::U32, false, 1u, 196u, 0u, 0u},
    {"passes", FieldType::U32, false, 1u, 200u, 0u, 0u},
    {"blendWeight", FieldType::F32, false, 1u, 204u, 0u, 0u},
    {"includeSelf", FieldType::Bool, false, 1u, 208u, 0u, 0u},
    {"filterLength", FieldType::F32, false, 1u, 212u, 0u, 0u},
    {"maxLength", FieldType::F32, false, 1u, 216u, 0u, 0u},
    {"exposureCompensation", FieldType::F32, false, 1u, 220u, 0u, 0u},
    {"custom", FieldType::Row, true, 1u, 224u, 15u, 1u},
    {"pointValues", FieldType::Rows, true, 1u, 232u, 14u, 16u},
    {"drawMatrixRowNodeIds", FieldType::Id, true, 4u, 240u, 0u, 0u},
    {"direct", FieldType::Bool, false, 1u, 304u, 0u, 0u},
    {"target", FieldType::Row, true, 1u, 308u, 31u, 1u},
    {"renderGraph", FieldType::Row, true, 1u, 316u, 16u, 1u},
    {"bounds", FieldType::Row, true, 1u, 324u, 32u, 1u},
    {"publishOnly", FieldType::Bool, false, 1u, 332u, 0u, 0u},
    {"links", FieldType::U32, false, 1u, 336u, 0u, 0u},
    {"constraint", FieldType::U32, false, 1u, 340u, 0u, 0u},
    {"group", FieldType::U32, false, 1u, 344u, 0u, 0u},
    {"loop", FieldType::Bool, false, 1u, 348u, 0u, 0u},
    {"viewDependent", FieldType::U32, false, 1u, 352u, 0u, 0u},
};

// A particle value that the points of a ribbon hold: a scalar attribute, or a word of a named one.
struct GpuPointValueRecord final
{
    static constexpr std::uint32_t kLbTable = 14;
    std::uint32_t slot;
    std::uint32_t type;
};
static_assert(sizeof(GpuPointValueRecord) == 8 && alignof(GpuPointValueRecord) == 4 && std::is_trivially_copyable_v<GpuPointValueRecord>);
static_assert(offsetof(GpuPointValueRecord, slot) == 0);
static_assert(offsetof(GpuPointValueRecord, type) == 4);
inline constexpr FieldInfo kLbGpuPointValueFields[] = {
    {"slot", FieldType::U32, false, 1u, 0u, 0u, 0u},
    {"type", FieldType::U32, false, 1u, 4u, 0u, 0u},
};

// The rule graph of a Custom Topology: a packet that runs once for each particle.
struct GpuCustomTopologyRecord final
{
    static constexpr std::uint32_t kLbTable = 15;
    Data packet;
    std::uint32_t stride;
    std::uint32_t linkTo;
    std::uint32_t width;
    std::uint32_t color;
    std::uint32_t wrap;
    Data inputs;
    Rows<GpuOperatorRecord> operators;
    Rows<GpuOperatorPackRecord> operatorPacks;
};
static_assert(sizeof(GpuCustomTopologyRecord) == 52 && alignof(GpuCustomTopologyRecord) == 4 && std::is_trivially_copyable_v<GpuCustomTopologyRecord>);
static_assert(offsetof(GpuCustomTopologyRecord, packet) == 0);
static_assert(offsetof(GpuCustomTopologyRecord, stride) == 8);
static_assert(offsetof(GpuCustomTopologyRecord, linkTo) == 12);
static_assert(offsetof(GpuCustomTopologyRecord, width) == 16);
static_assert(offsetof(GpuCustomTopologyRecord, color) == 20);
static_assert(offsetof(GpuCustomTopologyRecord, wrap) == 24);
static_assert(offsetof(GpuCustomTopologyRecord, inputs) == 28);
static_assert(offsetof(GpuCustomTopologyRecord, operators) == 36);
static_assert(offsetof(GpuCustomTopologyRecord, operatorPacks) == 44);
inline constexpr FieldInfo kLbGpuCustomTopologyFields[] = {
    {"packet", FieldType::Bytes, false, 1u, 0u, 0u, 0u},
    {"stride", FieldType::U32, false, 1u, 8u, 0u, 0u},
    {"linkTo", FieldType::U32, false, 1u, 12u, 0u, 0u},
    {"width", FieldType::U32, false, 1u, 16u, 0u, 0u},
    {"color", FieldType::U32, false, 1u, 20u, 0u, 0u},
    {"wrap", FieldType::Bool, false, 1u, 24u, 0u, 0u},
    {"inputs", FieldType::DataF32, false, 1u, 28u, 0u, 0u},
    {"operators", FieldType::Rows, false, 1u, 36u, 18u, 65536u},
    {"operatorPacks", FieldType::Rows, false, 1u, 44u, 19u, 256u},
};

// A Render Graph: its packet and the places of its outputs.
struct GpuRenderGraphRecord final
{
    static constexpr std::uint32_t kLbTable = 16;
    Data packet;
    std::uint32_t stride;
    Rows<GpuRenderOutputRecord> outputs;
    Rows<GpuOperatorRecord> operators;
    Rows<GpuOperatorPackRecord> operatorPacks;
};
static_assert(sizeof(GpuRenderGraphRecord) == 36 && alignof(GpuRenderGraphRecord) == 4 && std::is_trivially_copyable_v<GpuRenderGraphRecord>);
static_assert(offsetof(GpuRenderGraphRecord, packet) == 0);
static_assert(offsetof(GpuRenderGraphRecord, stride) == 8);
static_assert(offsetof(GpuRenderGraphRecord, outputs) == 12);
static_assert(offsetof(GpuRenderGraphRecord, operators) == 20);
static_assert(offsetof(GpuRenderGraphRecord, operatorPacks) == 28);
inline constexpr FieldInfo kLbGpuRenderGraphFields[] = {
    {"base64", FieldType::Bytes, false, 1u, 0u, 0u, 0u},
    {"stride", FieldType::U32, false, 1u, 8u, 0u, 0u},
    {"outputs", FieldType::Rows, false, 1u, 12u, 17u, 64u},
    {"operators", FieldType::Rows, false, 1u, 20u, 18u, 65536u},
    {"operatorPacks", FieldType::Rows, false, 1u, 28u, 19u, 256u},
};

// An output in the row of a Render Graph.
struct GpuRenderOutputRecord final
{
    static constexpr std::uint32_t kLbTable = 17;
    Name id;
    std::uint32_t offset;
    std::uint32_t width;
};
static_assert(sizeof(GpuRenderOutputRecord) == 12 && alignof(GpuRenderOutputRecord) == 4 && std::is_trivially_copyable_v<GpuRenderOutputRecord>);
static_assert(offsetof(GpuRenderOutputRecord, id) == 0);
static_assert(offsetof(GpuRenderOutputRecord, offset) == 4);
static_assert(offsetof(GpuRenderOutputRecord, width) == 8);
inline constexpr FieldInfo kLbGpuRenderOutputFields[] = {
    {"id", FieldType::Name, false, 1u, 0u, 128u, 128u},
    {"offset", FieldType::U32, false, 1u, 4u, 0u, 0u},
    {"width", FieldType::U32, false, 1u, 8u, 0u, 0u},
};

// The full name of a number in a packet.
struct GpuOperatorRecord final
{
    static constexpr std::uint32_t kLbTable = 18;
    std::uint32_t op;
    Name name;
};
static_assert(sizeof(GpuOperatorRecord) == 8 && alignof(GpuOperatorRecord) == 4 && std::is_trivially_copyable_v<GpuOperatorRecord>);
static_assert(offsetof(GpuOperatorRecord, op) == 0);
static_assert(offsetof(GpuOperatorRecord, name) == 4);
inline constexpr FieldInfo kLbGpuOperatorFields[] = {
    {"op", FieldType::U32, false, 1u, 0u, 0u, 0u},
    {"name", FieldType::Name, false, 1u, 4u, 512u, 512u},
};

// A node pack whose operators a packet uses.
struct GpuOperatorPackRecord final
{
    static constexpr std::uint32_t kLbTable = 19;
    Name id;
    Name table;
    Name version;
    Name source;
};
static_assert(sizeof(GpuOperatorPackRecord) == 16 && alignof(GpuOperatorPackRecord) == 4 && std::is_trivially_copyable_v<GpuOperatorPackRecord>);
static_assert(offsetof(GpuOperatorPackRecord, id) == 0);
static_assert(offsetof(GpuOperatorPackRecord, table) == 4);
static_assert(offsetof(GpuOperatorPackRecord, version) == 8);
static_assert(offsetof(GpuOperatorPackRecord, source) == 12);
inline constexpr FieldInfo kLbGpuOperatorPackFields[] = {
    {"id", FieldType::Name, false, 1u, 0u, 128u, 128u},
    {"table", FieldType::Name, false, 1u, 4u, 8u, 8u},
    {"version", FieldType::Name, false, 1u, 8u, 64u, 64u},
    {"source", FieldType::Name, false, 1u, 12u, 8u, 8u},
};

// The timeline of a sprite: its numbers, or the entry of the package's library that has them.
struct GpuSpriteAnimationRecord final
{
    static constexpr std::uint32_t kLbTable = 20;
    std::uint32_t partCount;
    Id library; // or none
    Data values;
};
static_assert(sizeof(GpuSpriteAnimationRecord) == 28 && alignof(GpuSpriteAnimationRecord) == 4 && std::is_trivially_copyable_v<GpuSpriteAnimationRecord>);
static_assert(offsetof(GpuSpriteAnimationRecord, partCount) == 0);
static_assert(offsetof(GpuSpriteAnimationRecord, library) == 4);
static_assert(offsetof(GpuSpriteAnimationRecord, values) == 20);
inline constexpr FieldInfo kLbGpuSpriteAnimationFields[] = {
    {"partCount", FieldType::U32, false, 1u, 0u, 0u, 0u},
    {"library", FieldType::Id, true, 1u, 4u, 0u, 0u},
    {"values", FieldType::DataF64, false, 1u, 20u, 0u, 0u},
};

// Soft particles and camera fade, in metres.
struct GpuSoftParticlesRecord final
{
    static constexpr std::uint32_t kLbTable = 21;
    double distance;
    double cameraFadeStart;
    double cameraFadeLength;
};
static_assert(sizeof(GpuSoftParticlesRecord) == 24 && alignof(GpuSoftParticlesRecord) == 8 && std::is_trivially_copyable_v<GpuSoftParticlesRecord>);
static_assert(offsetof(GpuSoftParticlesRecord, distance) == 0);
static_assert(offsetof(GpuSoftParticlesRecord, cameraFadeStart) == 8);
static_assert(offsetof(GpuSoftParticlesRecord, cameraFadeLength) == 16);
inline constexpr FieldInfo kLbGpuSoftParticlesFields[] = {
    {"distance", FieldType::F64, false, 1u, 0u, 0u, 0u},
    {"cameraFadeStart", FieldType::F64, false, 1u, 8u, 0u, 0u},
    {"cameraFadeLength", FieldType::F64, false, 1u, 16u, 0u, 0u},
};

// A material parameter that every instance holds.
struct GpuMaterialParameterRecord final
{
    static constexpr std::uint32_t kLbTable = 22;
    Name name;
    std::uint32_t channel;
    std::array<float, 4> values;
    std::int32_t offset;
};
static_assert(sizeof(GpuMaterialParameterRecord) == 28 && alignof(GpuMaterialParameterRecord) == 4 && std::is_trivially_copyable_v<GpuMaterialParameterRecord>);
static_assert(offsetof(GpuMaterialParameterRecord, name) == 0);
static_assert(offsetof(GpuMaterialParameterRecord, channel) == 4);
static_assert(offsetof(GpuMaterialParameterRecord, values) == 8);
static_assert(offsetof(GpuMaterialParameterRecord, offset) == 24);
inline constexpr FieldInfo kLbGpuMaterialParameterFields[] = {
    {"name", FieldType::Name, false, 1u, 0u, 256u, 256u},
    {"channel", FieldType::U32, false, 1u, 4u, 0u, 0u},
    {"default", FieldType::F32, false, 4u, 8u, 0u, 0u},
    {"offset", FieldType::I32, false, 1u, 24u, 0u, 0u},
};

// The surface of a metaball renderer.
struct GpuMetaballRecord final
{
    static constexpr std::uint32_t kLbTable = 23;
    double isoLevel;
    double voxelSize;
    std::uint32_t maxGridResolution;
    std::uint32_t zero;
};
static_assert(sizeof(GpuMetaballRecord) == 24 && alignof(GpuMetaballRecord) == 8 && std::is_trivially_copyable_v<GpuMetaballRecord>);
static_assert(offsetof(GpuMetaballRecord, isoLevel) == 0);
static_assert(offsetof(GpuMetaballRecord, voxelSize) == 8);
static_assert(offsetof(GpuMetaballRecord, maxGridResolution) == 16);
inline constexpr FieldInfo kLbGpuMetaballFields[] = {
    {"isoLevel", FieldType::F64, false, 1u, 0u, 0u, 0u},
    {"voxelSize", FieldType::F64, false, 1u, 8u, 0u, 0u},
    {"maxGridResolution", FieldType::U32, false, 1u, 16u, 0u, 0u},
};

// A decal renderer.
struct GpuDecalRecord final
{
    static constexpr std::uint32_t kLbTable = 24;
    double maxAngle;
};
static_assert(sizeof(GpuDecalRecord) == 8 && alignof(GpuDecalRecord) == 8 && std::is_trivially_copyable_v<GpuDecalRecord>);
static_assert(offsetof(GpuDecalRecord, maxAngle) == 0);
inline constexpr FieldInfo kLbGpuDecalFields[] = {
    {"maxAngle", FieldType::F64, false, 1u, 0u, 0u, 0u},
};

// A light renderer.
struct GpuLightRecord final
{
    static constexpr std::uint32_t kLbTable = 25;
    GpuLightType lightType;
    std::uint32_t maxLights;
};
static_assert(sizeof(GpuLightRecord) == 8 && alignof(GpuLightRecord) == 4 && std::is_trivially_copyable_v<GpuLightRecord>);
static_assert(offsetof(GpuLightRecord, lightType) == 0);
static_assert(offsetof(GpuLightRecord, maxLights) == 4);
inline constexpr FieldInfo kLbGpuLightFields[] = {
    {"lightType", FieldType::Enum, false, 1u, 0u, 2u, 0u},
    {"maxLights", FieldType::U32, false, 1u, 4u, 0u, 0u},
};

// The model of a model renderer.
struct GpuModelRecord final
{
    static constexpr std::uint32_t kLbTable = 26;
    Name assetPath;
    Rows<GpuMaterialRecord> materials;
    Rows<GpuTextureRecord> textures;
    Rows<GpuInputRecord> inputs;
};
static_assert(sizeof(GpuModelRecord) == 28 && alignof(GpuModelRecord) == 4 && std::is_trivially_copyable_v<GpuModelRecord>);
static_assert(offsetof(GpuModelRecord, assetPath) == 0);
static_assert(offsetof(GpuModelRecord, materials) == 4);
static_assert(offsetof(GpuModelRecord, textures) == 12);
static_assert(offsetof(GpuModelRecord, inputs) == 20);
inline constexpr FieldInfo kLbGpuModelFields[] = {
    {"assetPath", FieldType::Name, false, 1u, 0u, 1024u, 0u},
    {"materials", FieldType::Rows, false, 1u, 4u, 27u, 4294967295u},
    {"textures", FieldType::Rows, false, 1u, 12u, 28u, 4294967295u},
    {"inputs", FieldType::Rows, false, 1u, 20u, 29u, 256u},
};

// An engine material on a slot.
struct GpuMaterialRecord final
{
    static constexpr std::uint32_t kLbTable = 27;
    std::int32_t slot;
    Name path;
};
static_assert(sizeof(GpuMaterialRecord) == 8 && alignof(GpuMaterialRecord) == 4 && std::is_trivially_copyable_v<GpuMaterialRecord>);
static_assert(offsetof(GpuMaterialRecord, slot) == 0);
static_assert(offsetof(GpuMaterialRecord, path) == 4);
inline constexpr FieldInfo kLbGpuMaterialFields[] = {
    {"slot", FieldType::I32, false, 1u, 0u, 0u, 0u},
    {"path", FieldType::Name, false, 1u, 4u, 1024u, 0u},
};

// A texture parameter of an engine material.
struct GpuTextureRecord final
{
    static constexpr std::uint32_t kLbTable = 28;
    Name name;
    std::int32_t slot;
    Name path;
    std::int32_t association;
    std::int32_t index;
};
static_assert(sizeof(GpuTextureRecord) == 20 && alignof(GpuTextureRecord) == 4 && std::is_trivially_copyable_v<GpuTextureRecord>);
static_assert(offsetof(GpuTextureRecord, name) == 0);
static_assert(offsetof(GpuTextureRecord, slot) == 4);
static_assert(offsetof(GpuTextureRecord, path) == 8);
static_assert(offsetof(GpuTextureRecord, association) == 12);
static_assert(offsetof(GpuTextureRecord, index) == 16);
inline constexpr FieldInfo kLbGpuTextureFields[] = {
    {"name", FieldType::Name, false, 1u, 0u, 1024u, 0u},
    {"slot", FieldType::I32, false, 1u, 4u, 0u, 0u},
    {"path", FieldType::Name, false, 1u, 8u, 1024u, 0u},
    {"association", FieldType::I32, false, 1u, 12u, 0u, 0u},
    {"index", FieldType::I32, false, 1u, 16u, 0u, 0u},
};

// An input of a draw: a placement, or a parameter of an engine material.
struct GpuInputRecord final
{
    static constexpr std::uint32_t kLbTable = 29;
    std::array<double, 4> defaults;
    Name id;
    std::uint32_t width;
    Id sourceNodeId; // or none
    std::uint32_t sourceComponent;
    Rows<GpuInputParameterRecord> materialParameter;
    std::uint32_t zero;
};
static_assert(sizeof(GpuInputRecord) == 72 && alignof(GpuInputRecord) == 8 && std::is_trivially_copyable_v<GpuInputRecord>);
static_assert(offsetof(GpuInputRecord, defaults) == 0);
static_assert(offsetof(GpuInputRecord, id) == 32);
static_assert(offsetof(GpuInputRecord, width) == 36);
static_assert(offsetof(GpuInputRecord, sourceNodeId) == 40);
static_assert(offsetof(GpuInputRecord, sourceComponent) == 56);
static_assert(offsetof(GpuInputRecord, materialParameter) == 60);
inline constexpr FieldInfo kLbGpuInputFields[] = {
    {"defaults", FieldType::F64, false, 4u, 0u, 0u, 0u},
    {"id", FieldType::Name, false, 1u, 32u, 1024u, 0u},
    {"width", FieldType::U32, false, 1u, 36u, 0u, 0u},
    {"sourceNodeId", FieldType::Id, true, 1u, 40u, 0u, 0u},
    {"sourceComponent", FieldType::U32, false, 1u, 56u, 0u, 0u},
    {"materialParameter", FieldType::Row, true, 1u, 60u, 30u, 1u},
};

// The engine material's parameter that an input sets.
struct GpuInputParameterRecord final
{
    static constexpr std::uint32_t kLbTable = 30;
    Name name;
    GpuParameterKind kind;
    std::int32_t slot;
    std::int32_t association;
    std::int32_t index;
};
static_assert(sizeof(GpuInputParameterRecord) == 20 && alignof(GpuInputParameterRecord) == 4 && std::is_trivially_copyable_v<GpuInputParameterRecord>);
static_assert(offsetof(GpuInputParameterRecord, name) == 0);
static_assert(offsetof(GpuInputParameterRecord, kind) == 4);
static_assert(offsetof(GpuInputParameterRecord, slot) == 8);
static_assert(offsetof(GpuInputParameterRecord, association) == 12);
static_assert(offsetof(GpuInputParameterRecord, index) == 16);
inline constexpr FieldInfo kLbGpuInputParameterFields[] = {
    {"name", FieldType::Name, false, 1u, 0u, 1024u, 0u},
    {"kind", FieldType::Enum, false, 1u, 4u, 3u, 0u},
    {"slot", FieldType::I32, false, 1u, 8u, 0u, 0u},
    {"association", FieldType::I32, false, 1u, 12u, 0u, 0u},
    {"index", FieldType::I32, false, 1u, 16u, 0u, 0u},
};

// The Target that a renderer sits under.
struct GpuTargetRecord final
{
    static constexpr std::uint32_t kLbTable = 31;
    GpuTargetKind kind;
    Name slot;
    GpuBlend blend;
    std::int32_t group;
    std::uint32_t order;
    std::int32_t levels;
};
static_assert(sizeof(GpuTargetRecord) == 24 && alignof(GpuTargetRecord) == 4 && std::is_trivially_copyable_v<GpuTargetRecord>);
static_assert(offsetof(GpuTargetRecord, kind) == 0);
static_assert(offsetof(GpuTargetRecord, slot) == 4);
static_assert(offsetof(GpuTargetRecord, blend) == 8);
static_assert(offsetof(GpuTargetRecord, group) == 12);
static_assert(offsetof(GpuTargetRecord, order) == 16);
static_assert(offsetof(GpuTargetRecord, levels) == 20);
inline constexpr FieldInfo kLbGpuTargetFields[] = {
    {"kind", FieldType::Enum, false, 1u, 0u, 2u, 0u},
    {"slot", FieldType::Name, false, 1u, 4u, 1024u, 0u},
    {"blend", FieldType::Enum, false, 1u, 8u, 5u, 0u},
    {"group", FieldType::I32, false, 1u, 12u, 0u, 0u},
    {"order", FieldType::U32, false, 1u, 16u, 0u, 0u},
    {"levels", FieldType::I32, false, 1u, 20u, 0u, 0u},
};

// Bounds, in metres.
struct GpuBoundsRecord final
{
    static constexpr std::uint32_t kLbTable = 32;
    double padding;
    std::array<double, 3> center;
    std::array<double, 3> extent;
    GpuBoundsMode mode;
    std::uint32_t zero;
};
static_assert(sizeof(GpuBoundsRecord) == 64 && alignof(GpuBoundsRecord) == 8 && std::is_trivially_copyable_v<GpuBoundsRecord>);
static_assert(offsetof(GpuBoundsRecord, padding) == 0);
static_assert(offsetof(GpuBoundsRecord, center) == 8);
static_assert(offsetof(GpuBoundsRecord, extent) == 32);
static_assert(offsetof(GpuBoundsRecord, mode) == 56);
inline constexpr FieldInfo kLbGpuBoundsFields[] = {
    {"padding", FieldType::F64, false, 1u, 0u, 0u, 0u},
    {"center", FieldType::F64, false, 3u, 8u, 0u, 0u},
    {"extent", FieldType::F64, false, 3u, 32u, 0u, 0u},
    {"mode", FieldType::Enum, false, 1u, 56u, 3u, 0u},
};

// A Particle Field that the program feeds.
struct GpuParticleFieldRecord final
{
    static constexpr std::uint32_t kLbTable = 33;
    std::array<double, 3> boxMin;
    double cell;
    std::uint32_t field;
    std::array<std::uint32_t, 3> dims;
    std::uint32_t channel;
    std::uint32_t customOffset;
    std::uint32_t customWidth;
    std::uint32_t zero;
};
static_assert(sizeof(GpuParticleFieldRecord) == 64 && alignof(GpuParticleFieldRecord) == 8 && std::is_trivially_copyable_v<GpuParticleFieldRecord>);
static_assert(offsetof(GpuParticleFieldRecord, boxMin) == 0);
static_assert(offsetof(GpuParticleFieldRecord, cell) == 24);
static_assert(offsetof(GpuParticleFieldRecord, field) == 32);
static_assert(offsetof(GpuParticleFieldRecord, dims) == 36);
static_assert(offsetof(GpuParticleFieldRecord, channel) == 48);
static_assert(offsetof(GpuParticleFieldRecord, customOffset) == 52);
static_assert(offsetof(GpuParticleFieldRecord, customWidth) == 56);
inline constexpr FieldInfo kLbGpuParticleFieldFields[] = {
    {"boxMin", FieldType::F64, false, 3u, 0u, 0u, 0u},
    {"cell", FieldType::F64, false, 1u, 24u, 0u, 0u},
    {"field", FieldType::U32, false, 1u, 32u, 0u, 0u},
    {"dims", FieldType::U32, false, 3u, 36u, 0u, 0u},
    {"channel", FieldType::U32, false, 1u, 48u, 0u, 0u},
    {"customOffset", FieldType::U32, false, 1u, 52u, 0u, 0u},
    {"customWidth", FieldType::U32, false, 1u, 56u, 0u, 0u},
};

// A Point Set that the program publishes.
struct GpuPointSetPublishRecord final
{
    static constexpr std::uint32_t kLbTable = 34;
    std::uint32_t set;
    std::int32_t topology;
    std::uint32_t points;
    std::uint32_t primitives;
    std::uint32_t events;
    Rows<GpuPublishedValueRecord> values;
    std::uint32_t names;
};
static_assert(sizeof(GpuPointSetPublishRecord) == 32 && alignof(GpuPointSetPublishRecord) == 4 && std::is_trivially_copyable_v<GpuPointSetPublishRecord>);
static_assert(offsetof(GpuPointSetPublishRecord, set) == 0);
static_assert(offsetof(GpuPointSetPublishRecord, topology) == 4);
static_assert(offsetof(GpuPointSetPublishRecord, points) == 8);
static_assert(offsetof(GpuPointSetPublishRecord, primitives) == 12);
static_assert(offsetof(GpuPointSetPublishRecord, events) == 16);
static_assert(offsetof(GpuPointSetPublishRecord, values) == 20);
static_assert(offsetof(GpuPointSetPublishRecord, names) == 28);
inline constexpr FieldInfo kLbGpuPointSetPublishFields[] = {
    {"set", FieldType::U32, false, 1u, 0u, 0u, 0u},
    {"topology", FieldType::I32, false, 1u, 4u, 0u, 0u},
    {"points", FieldType::U32, false, 1u, 8u, 0u, 0u},
    {"primitives", FieldType::U32, false, 1u, 12u, 0u, 0u},
    {"events", FieldType::U32, false, 1u, 16u, 0u, 0u},
    {"values", FieldType::Rows, true, 1u, 20u, 35u, 1u},
    {"names", FieldType::U32, false, 1u, 28u, 0u, 0u},
};

// A value of the particles that a Point Set stores, by its slot.
struct GpuPublishedValueRecord final
{
    static constexpr std::uint32_t kLbTable = 35;
    std::uint32_t slot;
};
static_assert(sizeof(GpuPublishedValueRecord) == 4 && alignof(GpuPublishedValueRecord) == 4 && std::is_trivially_copyable_v<GpuPublishedValueRecord>);
static_assert(offsetof(GpuPublishedValueRecord, slot) == 0);
inline constexpr FieldInfo kLbGpuPublishedValueFields[] = {
    {"slot", FieldType::U32, false, 1u, 0u, 0u, 0u},
};

// Children for each event of a Point Set.
struct GpuEventSpawnRecord final
{
    static constexpr std::uint32_t kLbTable = 36;
    std::uint32_t set;
    std::uint32_t perEvent;
};
static_assert(sizeof(GpuEventSpawnRecord) == 8 && alignof(GpuEventSpawnRecord) == 4 && std::is_trivially_copyable_v<GpuEventSpawnRecord>);
static_assert(offsetof(GpuEventSpawnRecord, set) == 0);
static_assert(offsetof(GpuEventSpawnRecord, perEvent) == 4);
inline constexpr FieldInfo kLbGpuEventSpawnFields[] = {
    {"set", FieldType::U32, false, 1u, 0u, 0u, 0u},
    {"perEvent", FieldType::U32, false, 1u, 4u, 0u, 0u},
};

// A Fluid 2D.
struct GpuFluid2DRecord final
{
    static constexpr std::uint32_t kLbTable = 37;
    Id nodeId;
    Rows<GpuFluid2DSettingsRecord> settings;
    Rows<GpuFluidLookRecord> look;
    std::int32_t pushedBy;
    std::uint32_t stepOrder;
    std::uint32_t inLoop;
    std::uint32_t automaticPlane;
    Rows<GpuFluidGridRecord> fieldGrid;
    Name texture;
};
static_assert(sizeof(GpuFluid2DRecord) == 60 && alignof(GpuFluid2DRecord) == 4 && std::is_trivially_copyable_v<GpuFluid2DRecord>);
static_assert(offsetof(GpuFluid2DRecord, nodeId) == 0);
static_assert(offsetof(GpuFluid2DRecord, settings) == 16);
static_assert(offsetof(GpuFluid2DRecord, look) == 24);
static_assert(offsetof(GpuFluid2DRecord, pushedBy) == 32);
static_assert(offsetof(GpuFluid2DRecord, stepOrder) == 36);
static_assert(offsetof(GpuFluid2DRecord, inLoop) == 40);
static_assert(offsetof(GpuFluid2DRecord, automaticPlane) == 44);
static_assert(offsetof(GpuFluid2DRecord, fieldGrid) == 48);
static_assert(offsetof(GpuFluid2DRecord, texture) == 56);
inline constexpr FieldInfo kLbGpuFluid2DFields[] = {
    {"nodeId", FieldType::Id, false, 1u, 0u, 0u, 0u},
    {"settings", FieldType::Row, false, 1u, 16u, 38u, 1u},
    {"renderer", FieldType::Row, false, 1u, 24u, 39u, 1u},
    {"pushedBy", FieldType::I32, false, 1u, 32u, 0u, 0u},
    {"stepOrder", FieldType::U32, false, 1u, 36u, 0u, 0u},
    {"inLoop", FieldType::Bool, false, 1u, 40u, 0u, 0u},
    {"automaticPlane", FieldType::Bool, false, 1u, 44u, 0u, 0u},
    {"fieldGrid", FieldType::Row, true, 1u, 48u, 45u, 1u},
    {"texture", FieldType::Name, false, 1u, 56u, 1024u, 0u},
};

// The settings of a Fluid 2D (gpu::Fluid2DSettings).
struct GpuFluid2DSettingsRecord final
{
    static constexpr std::uint32_t kLbTable = 38;
    std::uint32_t width;
    std::uint32_t height;
    float domainWidth;
    float domainHeight;
    std::uint32_t pressureIterations;
    float maximumStep;
    std::uint32_t maximumSubsteps;
    float velocityDissipation;
    float densityDissipation;
    std::uint32_t sourceEnabled;
    float sourceX;
    float sourceY;
    float sourceRadius;
    float sourceDensity;
    float sourceVelocityX;
    float sourceVelocityY;
    float buoyancy;
    float vorticity;
    GpuFluid2DModel model;
    float gravity;
    float initialWaterDepth;
    float maximumWaterSpeed;
    float fuelBurnRate;
    float ignitionTemperature;
    float heatYield;
    float coolingRate;
    float sourceTemperature;
    Rows<GpuForceRecord> forces;
    float colorR;
    float colorG;
    float colorB;
    float colorA;
    float exposureCompensation;
    float fieldDepth;
};
static_assert(sizeof(GpuFluid2DSettingsRecord) == 140 && alignof(GpuFluid2DSettingsRecord) == 4 && std::is_trivially_copyable_v<GpuFluid2DSettingsRecord>);
static_assert(offsetof(GpuFluid2DSettingsRecord, width) == 0);
static_assert(offsetof(GpuFluid2DSettingsRecord, height) == 4);
static_assert(offsetof(GpuFluid2DSettingsRecord, domainWidth) == 8);
static_assert(offsetof(GpuFluid2DSettingsRecord, domainHeight) == 12);
static_assert(offsetof(GpuFluid2DSettingsRecord, pressureIterations) == 16);
static_assert(offsetof(GpuFluid2DSettingsRecord, maximumStep) == 20);
static_assert(offsetof(GpuFluid2DSettingsRecord, maximumSubsteps) == 24);
static_assert(offsetof(GpuFluid2DSettingsRecord, velocityDissipation) == 28);
static_assert(offsetof(GpuFluid2DSettingsRecord, densityDissipation) == 32);
static_assert(offsetof(GpuFluid2DSettingsRecord, sourceEnabled) == 36);
static_assert(offsetof(GpuFluid2DSettingsRecord, sourceX) == 40);
static_assert(offsetof(GpuFluid2DSettingsRecord, sourceY) == 44);
static_assert(offsetof(GpuFluid2DSettingsRecord, sourceRadius) == 48);
static_assert(offsetof(GpuFluid2DSettingsRecord, sourceDensity) == 52);
static_assert(offsetof(GpuFluid2DSettingsRecord, sourceVelocityX) == 56);
static_assert(offsetof(GpuFluid2DSettingsRecord, sourceVelocityY) == 60);
static_assert(offsetof(GpuFluid2DSettingsRecord, buoyancy) == 64);
static_assert(offsetof(GpuFluid2DSettingsRecord, vorticity) == 68);
static_assert(offsetof(GpuFluid2DSettingsRecord, model) == 72);
static_assert(offsetof(GpuFluid2DSettingsRecord, gravity) == 76);
static_assert(offsetof(GpuFluid2DSettingsRecord, initialWaterDepth) == 80);
static_assert(offsetof(GpuFluid2DSettingsRecord, maximumWaterSpeed) == 84);
static_assert(offsetof(GpuFluid2DSettingsRecord, fuelBurnRate) == 88);
static_assert(offsetof(GpuFluid2DSettingsRecord, ignitionTemperature) == 92);
static_assert(offsetof(GpuFluid2DSettingsRecord, heatYield) == 96);
static_assert(offsetof(GpuFluid2DSettingsRecord, coolingRate) == 100);
static_assert(offsetof(GpuFluid2DSettingsRecord, sourceTemperature) == 104);
static_assert(offsetof(GpuFluid2DSettingsRecord, forces) == 108);
static_assert(offsetof(GpuFluid2DSettingsRecord, colorR) == 116);
static_assert(offsetof(GpuFluid2DSettingsRecord, colorG) == 120);
static_assert(offsetof(GpuFluid2DSettingsRecord, colorB) == 124);
static_assert(offsetof(GpuFluid2DSettingsRecord, colorA) == 128);
static_assert(offsetof(GpuFluid2DSettingsRecord, exposureCompensation) == 132);
static_assert(offsetof(GpuFluid2DSettingsRecord, fieldDepth) == 136);
inline constexpr FieldInfo kLbGpuFluid2DSettingsFields[] = {
    {"width", FieldType::U32, false, 1u, 0u, 0u, 0u},
    {"height", FieldType::U32, false, 1u, 4u, 0u, 0u},
    {"domainWidth", FieldType::F32, false, 1u, 8u, 0u, 0u},
    {"domainHeight", FieldType::F32, false, 1u, 12u, 0u, 0u},
    {"pressureIterations", FieldType::U32, false, 1u, 16u, 0u, 0u},
    {"maximumStep", FieldType::F32, false, 1u, 20u, 0u, 0u},
    {"maximumSubsteps", FieldType::U32, false, 1u, 24u, 0u, 0u},
    {"velocityDissipation", FieldType::F32, false, 1u, 28u, 0u, 0u},
    {"densityDissipation", FieldType::F32, false, 1u, 32u, 0u, 0u},
    {"sourceEnabled", FieldType::Bool, false, 1u, 36u, 0u, 0u},
    {"sourceX", FieldType::F32, false, 1u, 40u, 0u, 0u},
    {"sourceY", FieldType::F32, false, 1u, 44u, 0u, 0u},
    {"sourceRadius", FieldType::F32, false, 1u, 48u, 0u, 0u},
    {"sourceDensity", FieldType::F32, false, 1u, 52u, 0u, 0u},
    {"sourceVelocityX", FieldType::F32, false, 1u, 56u, 0u, 0u},
    {"sourceVelocityY", FieldType::F32, false, 1u, 60u, 0u, 0u},
    {"buoyancy", FieldType::F32, false, 1u, 64u, 0u, 0u},
    {"vorticity", FieldType::F32, false, 1u, 68u, 0u, 0u},
    {"model", FieldType::Enum, false, 1u, 72u, 5u, 0u},
    {"gravity", FieldType::F32, false, 1u, 76u, 0u, 0u},
    {"initialWaterDepth", FieldType::F32, false, 1u, 80u, 0u, 0u},
    {"maximumWaterSpeed", FieldType::F32, false, 1u, 84u, 0u, 0u},
    {"fuelBurnRate", FieldType::F32, false, 1u, 88u, 0u, 0u},
    {"ignitionTemperature", FieldType::F32, false, 1u, 92u, 0u, 0u},
    {"heatYield", FieldType::F32, false, 1u, 96u, 0u, 0u},
    {"coolingRate", FieldType::F32, false, 1u, 100u, 0u, 0u},
    {"sourceTemperature", FieldType::F32, false, 1u, 104u, 0u, 0u},
    {"forces", FieldType::Rows, true, 1u, 108u, 44u, 8u},
    {"colorR", FieldType::F32, false, 1u, 116u, 0u, 0u},
    {"colorG", FieldType::F32, false, 1u, 120u, 0u, 0u},
    {"colorB", FieldType::F32, false, 1u, 124u, 0u, 0u},
    {"colorA", FieldType::F32, false, 1u, 128u, 0u, 0u},
    {"exposureCompensation", FieldType::F32, false, 1u, 132u, 0u, 0u},
    {"fieldDepth", FieldType::F32, false, 1u, 136u, 0u, 0u},
};

// How the plane of a Fluid 2D is drawn.
struct GpuFluidLookRecord final
{
    static constexpr std::uint32_t kLbTable = 39;
    double sizeScale;
    Name material;
    std::uint32_t zero;
};
static_assert(sizeof(GpuFluidLookRecord) == 16 && alignof(GpuFluidLookRecord) == 8 && std::is_trivially_copyable_v<GpuFluidLookRecord>);
static_assert(offsetof(GpuFluidLookRecord, sizeScale) == 0);
static_assert(offsetof(GpuFluidLookRecord, material) == 8);
inline constexpr FieldInfo kLbGpuFluidLookFields[] = {
    {"sizeScale", FieldType::F64, false, 1u, 0u, 0u, 0u},
    {"material", FieldType::Name, false, 1u, 8u, 128u, 128u},
};

// A Fluid 3D.
struct GpuFluid3DRecord final
{
    static constexpr std::uint32_t kLbTable = 40;
    Id nodeId;
    Rows<GpuFluid3DSettingsRecord> settings;
    std::int32_t pushedBy;
    std::uint32_t stepOrder;
    std::uint32_t inLoop;
    Rows<GpuFieldSourceRecord> fieldSource;
    Rows<GpuFluidGridRecord> fieldGrid;
    Rows<GpuSurfaceEventsRecord> surfaceEvents;
};
static_assert(sizeof(GpuFluid3DRecord) == 60 && alignof(GpuFluid3DRecord) == 4 && std::is_trivially_copyable_v<GpuFluid3DRecord>);
static_assert(offsetof(GpuFluid3DRecord, nodeId) == 0);
static_assert(offsetof(GpuFluid3DRecord, settings) == 16);
static_assert(offsetof(GpuFluid3DRecord, pushedBy) == 24);
static_assert(offsetof(GpuFluid3DRecord, stepOrder) == 28);
static_assert(offsetof(GpuFluid3DRecord, inLoop) == 32);
static_assert(offsetof(GpuFluid3DRecord, fieldSource) == 36);
static_assert(offsetof(GpuFluid3DRecord, fieldGrid) == 44);
static_assert(offsetof(GpuFluid3DRecord, surfaceEvents) == 52);
inline constexpr FieldInfo kLbGpuFluid3DFields[] = {
    {"nodeId", FieldType::Id, false, 1u, 0u, 0u, 0u},
    {"settings", FieldType::Row, false, 1u, 16u, 42u, 1u},
    {"pushedBy", FieldType::I32, false, 1u, 24u, 0u, 0u},
    {"stepOrder", FieldType::U32, false, 1u, 28u, 0u, 0u},
    {"inLoop", FieldType::Bool, false, 1u, 32u, 0u, 0u},
    {"fieldSource", FieldType::Row, true, 1u, 36u, 41u, 1u},
    {"fieldGrid", FieldType::Row, true, 1u, 44u, 45u, 1u},
    {"surfaceEvents", FieldType::Rows, true, 1u, 52u, 46u, 8u},
};

// Tags under which particles or dense cells are a World Field.
struct GpuFieldSourceRecord final
{
    static constexpr std::uint32_t kLbTable = 41;
    double cell;
    Rows<GpuTagRecord> tags;
    std::uint32_t slots;
    std::uint32_t zero;
};
static_assert(sizeof(GpuFieldSourceRecord) == 24 && alignof(GpuFieldSourceRecord) == 8 && std::is_trivially_copyable_v<GpuFieldSourceRecord>);
static_assert(offsetof(GpuFieldSourceRecord, cell) == 0);
static_assert(offsetof(GpuFieldSourceRecord, tags) == 8);
static_assert(offsetof(GpuFieldSourceRecord, slots) == 16);
inline constexpr FieldInfo kLbGpuFieldSourceFields[] = {
    {"cell", FieldType::F64, false, 1u, 0u, 0u, 0u},
    {"tags", FieldType::Rows, false, 1u, 8u, 47u, 64u},
    {"slots", FieldType::U32, false, 1u, 16u, 0u, 0u},
};

// The settings of a Fluid 3D (gpu::Fluid3DSettings).
struct GpuFluid3DSettingsRecord final
{
    static constexpr std::uint32_t kLbTable = 42;
    GpuFluid3DModel model;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t depth;
    float domainWidth;
    float domainHeight;
    float domainDepth;
    std::uint32_t pressureIterations;
    float maximumStep;
    std::uint32_t maximumSubsteps;
    float velocityDissipation;
    float densityDissipation;
    float buoyancy;
    float vorticity;
    std::uint32_t sourceEnabled;
    float sourceSeconds;
    float sourceX;
    float sourceY;
    float sourceZ;
    float sourceRadius;
    float sourceAmount;
    float sourceVelocityX;
    float sourceVelocityY;
    float sourceVelocityZ;
    float fuelBurnRate;
    float ignitionTemperature;
    float heatYield;
    float coolingRate;
    float sourceTemperature;
    float gravity;
    float initialWaterLevel;
    float maximumWaterSpeed;
    float colorR;
    float colorG;
    float colorB;
    float colorA;
    float absorption;
    std::uint32_t marchSteps;
    float emission;
    float foam;
    float exposureCompensation;
    float publishThreshold;
    Rows<GpuForceRecord> forces;
    Rows<GpuFluidLightRecord> light;
};
static_assert(sizeof(GpuFluid3DSettingsRecord) == 184 && alignof(GpuFluid3DSettingsRecord) == 4 && std::is_trivially_copyable_v<GpuFluid3DSettingsRecord>);
static_assert(offsetof(GpuFluid3DSettingsRecord, model) == 0);
static_assert(offsetof(GpuFluid3DSettingsRecord, width) == 4);
static_assert(offsetof(GpuFluid3DSettingsRecord, height) == 8);
static_assert(offsetof(GpuFluid3DSettingsRecord, depth) == 12);
static_assert(offsetof(GpuFluid3DSettingsRecord, domainWidth) == 16);
static_assert(offsetof(GpuFluid3DSettingsRecord, domainHeight) == 20);
static_assert(offsetof(GpuFluid3DSettingsRecord, domainDepth) == 24);
static_assert(offsetof(GpuFluid3DSettingsRecord, pressureIterations) == 28);
static_assert(offsetof(GpuFluid3DSettingsRecord, maximumStep) == 32);
static_assert(offsetof(GpuFluid3DSettingsRecord, maximumSubsteps) == 36);
static_assert(offsetof(GpuFluid3DSettingsRecord, velocityDissipation) == 40);
static_assert(offsetof(GpuFluid3DSettingsRecord, densityDissipation) == 44);
static_assert(offsetof(GpuFluid3DSettingsRecord, buoyancy) == 48);
static_assert(offsetof(GpuFluid3DSettingsRecord, vorticity) == 52);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceEnabled) == 56);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceSeconds) == 60);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceX) == 64);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceY) == 68);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceZ) == 72);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceRadius) == 76);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceAmount) == 80);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceVelocityX) == 84);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceVelocityY) == 88);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceVelocityZ) == 92);
static_assert(offsetof(GpuFluid3DSettingsRecord, fuelBurnRate) == 96);
static_assert(offsetof(GpuFluid3DSettingsRecord, ignitionTemperature) == 100);
static_assert(offsetof(GpuFluid3DSettingsRecord, heatYield) == 104);
static_assert(offsetof(GpuFluid3DSettingsRecord, coolingRate) == 108);
static_assert(offsetof(GpuFluid3DSettingsRecord, sourceTemperature) == 112);
static_assert(offsetof(GpuFluid3DSettingsRecord, gravity) == 116);
static_assert(offsetof(GpuFluid3DSettingsRecord, initialWaterLevel) == 120);
static_assert(offsetof(GpuFluid3DSettingsRecord, maximumWaterSpeed) == 124);
static_assert(offsetof(GpuFluid3DSettingsRecord, colorR) == 128);
static_assert(offsetof(GpuFluid3DSettingsRecord, colorG) == 132);
static_assert(offsetof(GpuFluid3DSettingsRecord, colorB) == 136);
static_assert(offsetof(GpuFluid3DSettingsRecord, colorA) == 140);
static_assert(offsetof(GpuFluid3DSettingsRecord, absorption) == 144);
static_assert(offsetof(GpuFluid3DSettingsRecord, marchSteps) == 148);
static_assert(offsetof(GpuFluid3DSettingsRecord, emission) == 152);
static_assert(offsetof(GpuFluid3DSettingsRecord, foam) == 156);
static_assert(offsetof(GpuFluid3DSettingsRecord, exposureCompensation) == 160);
static_assert(offsetof(GpuFluid3DSettingsRecord, publishThreshold) == 164);
static_assert(offsetof(GpuFluid3DSettingsRecord, forces) == 168);
static_assert(offsetof(GpuFluid3DSettingsRecord, light) == 176);
inline constexpr FieldInfo kLbGpuFluid3DSettingsFields[] = {
    {"model", FieldType::Enum, false, 1u, 0u, 3u, 0u},
    {"width", FieldType::U32, false, 1u, 4u, 0u, 0u},
    {"height", FieldType::U32, false, 1u, 8u, 0u, 0u},
    {"depth", FieldType::U32, false, 1u, 12u, 0u, 0u},
    {"domainWidth", FieldType::F32, false, 1u, 16u, 0u, 0u},
    {"domainHeight", FieldType::F32, false, 1u, 20u, 0u, 0u},
    {"domainDepth", FieldType::F32, false, 1u, 24u, 0u, 0u},
    {"pressureIterations", FieldType::U32, false, 1u, 28u, 0u, 0u},
    {"maximumStep", FieldType::F32, false, 1u, 32u, 0u, 0u},
    {"maximumSubsteps", FieldType::U32, false, 1u, 36u, 0u, 0u},
    {"velocityDissipation", FieldType::F32, false, 1u, 40u, 0u, 0u},
    {"densityDissipation", FieldType::F32, false, 1u, 44u, 0u, 0u},
    {"buoyancy", FieldType::F32, false, 1u, 48u, 0u, 0u},
    {"vorticity", FieldType::F32, false, 1u, 52u, 0u, 0u},
    {"sourceEnabled", FieldType::Bool, false, 1u, 56u, 0u, 0u},
    {"sourceSeconds", FieldType::F32, false, 1u, 60u, 0u, 0u},
    {"sourceX", FieldType::F32, false, 1u, 64u, 0u, 0u},
    {"sourceY", FieldType::F32, false, 1u, 68u, 0u, 0u},
    {"sourceZ", FieldType::F32, false, 1u, 72u, 0u, 0u},
    {"sourceRadius", FieldType::F32, false, 1u, 76u, 0u, 0u},
    {"sourceAmount", FieldType::F32, false, 1u, 80u, 0u, 0u},
    {"sourceVelocityX", FieldType::F32, false, 1u, 84u, 0u, 0u},
    {"sourceVelocityY", FieldType::F32, false, 1u, 88u, 0u, 0u},
    {"sourceVelocityZ", FieldType::F32, false, 1u, 92u, 0u, 0u},
    {"fuelBurnRate", FieldType::F32, false, 1u, 96u, 0u, 0u},
    {"ignitionTemperature", FieldType::F32, false, 1u, 100u, 0u, 0u},
    {"heatYield", FieldType::F32, false, 1u, 104u, 0u, 0u},
    {"coolingRate", FieldType::F32, false, 1u, 108u, 0u, 0u},
    {"sourceTemperature", FieldType::F32, false, 1u, 112u, 0u, 0u},
    {"gravity", FieldType::F32, false, 1u, 116u, 0u, 0u},
    {"initialWaterLevel", FieldType::F32, false, 1u, 120u, 0u, 0u},
    {"maximumWaterSpeed", FieldType::F32, false, 1u, 124u, 0u, 0u},
    {"colorR", FieldType::F32, false, 1u, 128u, 0u, 0u},
    {"colorG", FieldType::F32, false, 1u, 132u, 0u, 0u},
    {"colorB", FieldType::F32, false, 1u, 136u, 0u, 0u},
    {"colorA", FieldType::F32, false, 1u, 140u, 0u, 0u},
    {"absorption", FieldType::F32, false, 1u, 144u, 0u, 0u},
    {"marchSteps", FieldType::U32, false, 1u, 148u, 0u, 0u},
    {"emission", FieldType::F32, false, 1u, 152u, 0u, 0u},
    {"foam", FieldType::F32, false, 1u, 156u, 0u, 0u},
    {"exposureCompensation", FieldType::F32, false, 1u, 160u, 0u, 0u},
    {"publishThreshold", FieldType::F32, false, 1u, 164u, 0u, 0u},
    {"forces", FieldType::Rows, true, 1u, 168u, 44u, 8u},
    {"light", FieldType::Row, true, 1u, 176u, 43u, 1u},
};

// The light on smoke and fire.
struct GpuFluidLightRecord final
{
    static constexpr std::uint32_t kLbTable = 43;
    GpuLightSource source;
    GpuLightDetail detail;
    float directionX;
    float directionY;
    float directionZ;
    float colorR;
    float colorG;
    float colorB;
    float strength;
    float ambientR;
    float ambientG;
    float ambientB;
    float shadowStrength;
    float shadowR;
    float shadowG;
    float shadowB;
    float through;
    float smokeR;
    float smokeG;
    float smokeB;
    float fireStrength;
    float fireReach;
};
static_assert(sizeof(GpuFluidLightRecord) == 88 && alignof(GpuFluidLightRecord) == 4 && std::is_trivially_copyable_v<GpuFluidLightRecord>);
static_assert(offsetof(GpuFluidLightRecord, source) == 0);
static_assert(offsetof(GpuFluidLightRecord, detail) == 4);
static_assert(offsetof(GpuFluidLightRecord, directionX) == 8);
static_assert(offsetof(GpuFluidLightRecord, directionY) == 12);
static_assert(offsetof(GpuFluidLightRecord, directionZ) == 16);
static_assert(offsetof(GpuFluidLightRecord, colorR) == 20);
static_assert(offsetof(GpuFluidLightRecord, colorG) == 24);
static_assert(offsetof(GpuFluidLightRecord, colorB) == 28);
static_assert(offsetof(GpuFluidLightRecord, strength) == 32);
static_assert(offsetof(GpuFluidLightRecord, ambientR) == 36);
static_assert(offsetof(GpuFluidLightRecord, ambientG) == 40);
static_assert(offsetof(GpuFluidLightRecord, ambientB) == 44);
static_assert(offsetof(GpuFluidLightRecord, shadowStrength) == 48);
static_assert(offsetof(GpuFluidLightRecord, shadowR) == 52);
static_assert(offsetof(GpuFluidLightRecord, shadowG) == 56);
static_assert(offsetof(GpuFluidLightRecord, shadowB) == 60);
static_assert(offsetof(GpuFluidLightRecord, through) == 64);
static_assert(offsetof(GpuFluidLightRecord, smokeR) == 68);
static_assert(offsetof(GpuFluidLightRecord, smokeG) == 72);
static_assert(offsetof(GpuFluidLightRecord, smokeB) == 76);
static_assert(offsetof(GpuFluidLightRecord, fireStrength) == 80);
static_assert(offsetof(GpuFluidLightRecord, fireReach) == 84);
inline constexpr FieldInfo kLbGpuFluidLightFields[] = {
    {"source", FieldType::Enum, false, 1u, 0u, 3u, 0u},
    {"detail", FieldType::Enum, false, 1u, 4u, 2u, 0u},
    {"directionX", FieldType::F32, false, 1u, 8u, 0u, 0u},
    {"directionY", FieldType::F32, false, 1u, 12u, 0u, 0u},
    {"directionZ", FieldType::F32, false, 1u, 16u, 0u, 0u},
    {"colorR", FieldType::F32, false, 1u, 20u, 0u, 0u},
    {"colorG", FieldType::F32, false, 1u, 24u, 0u, 0u},
    {"colorB", FieldType::F32, false, 1u, 28u, 0u, 0u},
    {"strength", FieldType::F32, false, 1u, 32u, 0u, 0u},
    {"ambientR", FieldType::F32, false, 1u, 36u, 0u, 0u},
    {"ambientG", FieldType::F32, false, 1u, 40u, 0u, 0u},
    {"ambientB", FieldType::F32, false, 1u, 44u, 0u, 0u},
    {"shadowStrength", FieldType::F32, false, 1u, 48u, 0u, 0u},
    {"shadowR", FieldType::F32, false, 1u, 52u, 0u, 0u},
    {"shadowG", FieldType::F32, false, 1u, 56u, 0u, 0u},
    {"shadowB", FieldType::F32, false, 1u, 60u, 0u, 0u},
    {"through", FieldType::F32, false, 1u, 64u, 0u, 0u},
    {"smokeR", FieldType::F32, false, 1u, 68u, 0u, 0u},
    {"smokeG", FieldType::F32, false, 1u, 72u, 0u, 0u},
    {"smokeB", FieldType::F32, false, 1u, 76u, 0u, 0u},
    {"fireStrength", FieldType::F32, false, 1u, 80u, 0u, 0u},
    {"fireReach", FieldType::F32, false, 1u, 84u, 0u, 0u},
};

// A node of a fluid's forces; its inputs are earlier nodes.
struct GpuForceRecord final
{
    static constexpr std::uint32_t kLbTable = 44;
    Id id;
    Id inputA; // or none
    Id inputB; // or none
    GpuForceKind kind;
    float x;
    float y;
    float z;
    float strength;
    float frequency;
    std::uint32_t seed;
    std::uint32_t octaves;
    float roughness;
    float animationSpeed;
};
static_assert(sizeof(GpuForceRecord) == 88 && alignof(GpuForceRecord) == 4 && std::is_trivially_copyable_v<GpuForceRecord>);
static_assert(offsetof(GpuForceRecord, id) == 0);
static_assert(offsetof(GpuForceRecord, inputA) == 16);
static_assert(offsetof(GpuForceRecord, inputB) == 32);
static_assert(offsetof(GpuForceRecord, kind) == 48);
static_assert(offsetof(GpuForceRecord, x) == 52);
static_assert(offsetof(GpuForceRecord, y) == 56);
static_assert(offsetof(GpuForceRecord, z) == 60);
static_assert(offsetof(GpuForceRecord, strength) == 64);
static_assert(offsetof(GpuForceRecord, frequency) == 68);
static_assert(offsetof(GpuForceRecord, seed) == 72);
static_assert(offsetof(GpuForceRecord, octaves) == 76);
static_assert(offsetof(GpuForceRecord, roughness) == 80);
static_assert(offsetof(GpuForceRecord, animationSpeed) == 84);
inline constexpr FieldInfo kLbGpuForceFields[] = {
    {"id", FieldType::Id, false, 1u, 0u, 0u, 0u},
    {"inputA", FieldType::Id, true, 1u, 16u, 0u, 0u},
    {"inputB", FieldType::Id, true, 1u, 32u, 0u, 0u},
    {"kind", FieldType::Enum, false, 1u, 48u, 11u, 0u},
    {"x", FieldType::F32, false, 1u, 52u, 0u, 0u},
    {"y", FieldType::F32, false, 1u, 56u, 0u, 0u},
    {"z", FieldType::F32, false, 1u, 60u, 0u, 0u},
    {"strength", FieldType::F32, false, 1u, 64u, 0u, 0u},
    {"frequency", FieldType::F32, false, 1u, 68u, 0u, 0u},
    {"seed", FieldType::U32, false, 1u, 72u, 0u, 0u},
    {"octaves", FieldType::U32, false, 1u, 76u, 0u, 0u},
    {"roughness", FieldType::F32, false, 1u, 80u, 0u, 0u},
    {"animationSpeed", FieldType::F32, false, 1u, 84u, 0u, 0u},
};

// The coarse grid of a fluid that is a Field.
struct GpuFluidGridRecord final
{
    static constexpr std::uint32_t kLbTable = 45;
    Rows<GpuTagRecord> tags;
    std::uint32_t factor;
    std::array<std::uint32_t, 3> dims;
};
static_assert(sizeof(GpuFluidGridRecord) == 24 && alignof(GpuFluidGridRecord) == 4 && std::is_trivially_copyable_v<GpuFluidGridRecord>);
static_assert(offsetof(GpuFluidGridRecord, tags) == 0);
static_assert(offsetof(GpuFluidGridRecord, factor) == 8);
static_assert(offsetof(GpuFluidGridRecord, dims) == 12);
inline constexpr FieldInfo kLbGpuFluidGridFields[] = {
    {"tags", FieldType::Rows, false, 1u, 0u, 47u, 64u},
    {"factor", FieldType::U32, false, 1u, 8u, 0u, 0u},
    {"dims", FieldType::U32, false, 3u, 12u, 0u, 0u},
};

// A Point Set that the surface of water fills.
struct GpuSurfaceEventsRecord final
{
    static constexpr std::uint32_t kLbTable = 46;
    std::uint32_t set;
    std::uint32_t points;
    float amount;
    float fromSpeed;
};
static_assert(sizeof(GpuSurfaceEventsRecord) == 16 && alignof(GpuSurfaceEventsRecord) == 4 && std::is_trivially_copyable_v<GpuSurfaceEventsRecord>);
static_assert(offsetof(GpuSurfaceEventsRecord, set) == 0);
static_assert(offsetof(GpuSurfaceEventsRecord, points) == 4);
static_assert(offsetof(GpuSurfaceEventsRecord, amount) == 8);
static_assert(offsetof(GpuSurfaceEventsRecord, fromSpeed) == 12);
inline constexpr FieldInfo kLbGpuSurfaceEventsFields[] = {
    {"set", FieldType::U32, false, 1u, 0u, 0u, 0u},
    {"points", FieldType::U32, false, 1u, 4u, 0u, 0u},
    {"amount", FieldType::F32, false, 1u, 8u, 0u, 0u},
    {"fromSpeed", FieldType::F32, false, 1u, 12u, 0u, 0u},
};

// A tag.
struct GpuTagRecord final
{
    static constexpr std::uint32_t kLbTable = 47;
    Name tag;
};
static_assert(sizeof(GpuTagRecord) == 4 && alignof(GpuTagRecord) == 4 && std::is_trivially_copyable_v<GpuTagRecord>);
static_assert(offsetof(GpuTagRecord, tag) == 0);
inline constexpr FieldInfo kLbGpuTagFields[] = {
    {"tag", FieldType::Name, false, 1u, 0u, 256u, 256u},
};

// A fluid as the texture of a draw.
struct GpuGeneratedDrawBindingRecord final
{
    static constexpr std::uint32_t kLbTable = 48;
    Id nodeId;
    Id producerNodeId;
    std::int32_t slot;
    Name name;
    GpuFluidOutput outputId;
    std::uint32_t mainTexture;
};
static_assert(sizeof(GpuGeneratedDrawBindingRecord) == 48 && alignof(GpuGeneratedDrawBindingRecord) == 4 && std::is_trivially_copyable_v<GpuGeneratedDrawBindingRecord>);
static_assert(offsetof(GpuGeneratedDrawBindingRecord, nodeId) == 0);
static_assert(offsetof(GpuGeneratedDrawBindingRecord, producerNodeId) == 16);
static_assert(offsetof(GpuGeneratedDrawBindingRecord, slot) == 32);
static_assert(offsetof(GpuGeneratedDrawBindingRecord, name) == 36);
static_assert(offsetof(GpuGeneratedDrawBindingRecord, outputId) == 40);
static_assert(offsetof(GpuGeneratedDrawBindingRecord, mainTexture) == 44);
inline constexpr FieldInfo kLbGpuGeneratedDrawBindingFields[] = {
    {"nodeId", FieldType::Id, false, 1u, 0u, 0u, 0u},
    {"producerNodeId", FieldType::Id, false, 1u, 16u, 0u, 0u},
    {"slot", FieldType::I32, false, 1u, 32u, 0u, 0u},
    {"name", FieldType::Name, false, 1u, 36u, 256u, 256u},
    {"outputId", FieldType::Enum, false, 1u, 40u, 3u, 0u},
    {"mainTexture", FieldType::Bool, false, 1u, 44u, 0u, 0u},
};

// A fluid of a scope above this one.
struct GpuAncestorProducerRecord final
{
    static constexpr std::uint32_t kLbTable = 49;
    Id nodeId;
    Id containerId; // or none
    GpuProducerKind kind;
};
static_assert(sizeof(GpuAncestorProducerRecord) == 36 && alignof(GpuAncestorProducerRecord) == 4 && std::is_trivially_copyable_v<GpuAncestorProducerRecord>);
static_assert(offsetof(GpuAncestorProducerRecord, nodeId) == 0);
static_assert(offsetof(GpuAncestorProducerRecord, containerId) == 16);
static_assert(offsetof(GpuAncestorProducerRecord, kind) == 32);
inline constexpr FieldInfo kLbGpuAncestorProducerFields[] = {
    {"nodeId", FieldType::Id, false, 1u, 0u, 0u, 0u},
    {"containerId", FieldType::Id, true, 1u, 16u, 0u, 0u},
    {"kind", FieldType::Enum, false, 1u, 32u, 2u, 0u},
};

// A scope above this one; no id: the root.
struct GpuParentScopeRecord final
{
    static constexpr std::uint32_t kLbTable = 50;
    Id id; // or none
};
static_assert(sizeof(GpuParentScopeRecord) == 16 && alignof(GpuParentScopeRecord) == 1 && std::is_trivially_copyable_v<GpuParentScopeRecord>);
static_assert(offsetof(GpuParentScopeRecord, id) == 0);
inline constexpr FieldInfo kLbGpuParentScopeFields[] = {
    {"id", FieldType::Id, true, 1u, 0u, 0u, 0u},
};

inline constexpr RecordInfo kLbGpuBlockRecords[] = {
    {"GpuScope", 56u, 0u, 7u, kLbGpuScopeFields},
    {"GpuContainer", 16u, 0u, 1u, kLbGpuContainerFields},
    {"GpuProgram", 96u, 0u, 11u, kLbGpuProgramFields},
    {"GpuMetadata", 72u, 4u, 12u, kLbGpuMetadataFields},
    {"GpuKernel", 32u, 0u, 5u, kLbGpuKernelFields},
    {"GpuKernelInfo", 12u, 0u, 3u, kLbGpuKernelInfoFields},
    {"GpuFlowStep", 12u, 0u, 3u, kLbGpuFlowStepFields},
    {"GpuResource", 12u, 0u, 3u, kLbGpuResourceFields},
    {"GpuResourcePath", 8u, 0u, 2u, kLbGpuResourcePathFields},
    {"GpuGeneratedResource", 24u, 0u, 3u, kLbGpuGeneratedResourceFields},
    {"GpuConstraint", 68u, 0u, 16u, kLbGpuConstraintFields},
    {"GpuConstraintShape", 32u, 0u, 1u, kLbGpuConstraintShapeFields},
    {"GpuRenderer", 200u, 4u, 26u, kLbGpuRendererFields},
    {"GpuTopologyDraw", 356u, 0u, 50u, kLbGpuTopologyDrawFields},
    {"GpuPointValue", 8u, 0u, 2u, kLbGpuPointValueFields},
    {"GpuCustomTopology", 52u, 0u, 9u, kLbGpuCustomTopologyFields},
    {"GpuRenderGraph", 36u, 0u, 5u, kLbGpuRenderGraphFields},
    {"GpuRenderOutput", 12u, 0u, 3u, kLbGpuRenderOutputFields},
    {"GpuOperator", 8u, 0u, 2u, kLbGpuOperatorFields},
    {"GpuOperatorPack", 16u, 0u, 4u, kLbGpuOperatorPackFields},
    {"GpuSpriteAnimation", 28u, 0u, 3u, kLbGpuSpriteAnimationFields},
    {"GpuSoftParticles", 24u, 0u, 3u, kLbGpuSoftParticlesFields},
    {"GpuMaterialParameter", 28u, 0u, 4u, kLbGpuMaterialParameterFields},
    {"GpuMetaball", 24u, 4u, 3u, kLbGpuMetaballFields},
    {"GpuDecal", 8u, 0u, 1u, kLbGpuDecalFields},
    {"GpuLight", 8u, 0u, 2u, kLbGpuLightFields},
    {"GpuModel", 28u, 0u, 4u, kLbGpuModelFields},
    {"GpuMaterial", 8u, 0u, 2u, kLbGpuMaterialFields},
    {"GpuTexture", 20u, 0u, 5u, kLbGpuTextureFields},
    {"GpuInput", 72u, 4u, 6u, kLbGpuInputFields},
    {"GpuInputParameter", 20u, 0u, 5u, kLbGpuInputParameterFields},
    {"GpuTarget", 24u, 0u, 6u, kLbGpuTargetFields},
    {"GpuBounds", 64u, 4u, 4u, kLbGpuBoundsFields},
    {"GpuParticleField", 64u, 4u, 7u, kLbGpuParticleFieldFields},
    {"GpuPointSetPublish", 32u, 0u, 7u, kLbGpuPointSetPublishFields},
    {"GpuPublishedValue", 4u, 0u, 1u, kLbGpuPublishedValueFields},
    {"GpuEventSpawn", 8u, 0u, 2u, kLbGpuEventSpawnFields},
    {"GpuFluid2D", 60u, 0u, 9u, kLbGpuFluid2DFields},
    {"GpuFluid2DSettings", 140u, 0u, 34u, kLbGpuFluid2DSettingsFields},
    {"GpuFluidLook", 16u, 4u, 2u, kLbGpuFluidLookFields},
    {"GpuFluid3D", 60u, 0u, 8u, kLbGpuFluid3DFields},
    {"GpuFieldSource", 24u, 4u, 3u, kLbGpuFieldSourceFields},
    {"GpuFluid3DSettings", 184u, 0u, 44u, kLbGpuFluid3DSettingsFields},
    {"GpuFluidLight", 88u, 0u, 22u, kLbGpuFluidLightFields},
    {"GpuForce", 88u, 0u, 13u, kLbGpuForceFields},
    {"GpuFluidGrid", 24u, 0u, 3u, kLbGpuFluidGridFields},
    {"GpuSurfaceEvents", 16u, 0u, 4u, kLbGpuSurfaceEventsFields},
    {"GpuTag", 4u, 0u, 1u, kLbGpuTagFields},
    {"GpuGeneratedDrawBinding", 48u, 0u, 6u, kLbGpuGeneratedDrawBindingFields},
    {"GpuAncestorProducer", 36u, 0u, 3u, kLbGpuAncestorProducerFields},
    {"GpuParentScope", 16u, 0u, 1u, kLbGpuParentScopeFields},
};
inline constexpr BlockInfo kLbGpuBlock{{'L', 'F', 'G', 'E'}, 1u, 51u, kLbGpuBlockRecords};

} // namespace liberafx::blocks
