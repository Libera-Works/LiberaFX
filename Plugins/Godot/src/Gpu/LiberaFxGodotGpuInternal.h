#pragma once

#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotGpuTopology.h"
#include "LiberaFxGodotGpuMetaball.h"
#include "LiberaFxGodotGpuDecals.h"
#include "LiberaFxGodotGpuConstraints.h"
#include "LiberaFxGodotGpuSort.h"
#include "LiberaFxGodotGpuLive.h"
#include "LiberaFxGodotGpuDrawBox.h"
#include "LiberaFxGodotGpuMaterialParameters.h"
#include "LiberaFxGodotMaterialParameters.h"
#include "LiberaFxGodotGpuFieldReadback.h"
#include "LiberaFxGodotGpuParticleField.h"
#include "LiberaFxGodotGpuPointSets.h"
#include "LiberaFxGodotRenderTarget.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "LiberaFxGodotSprites.h"
#include "LiberaFxGodotFluid2D.h"
#include "LiberaFxGodotFluid3D.h"
#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Gpu/LbGpuEmitterDelta.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Gpu/LbGpuGenerationEpoch.h"

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

struct GpuEventSpawnPipeline; // #212, LiberaFxGodotGpuEventSpawn.h

using Textures = std::unordered_map<std::string, godot::Ref<godot::Texture2D>>;
using Bytes = std::vector<std::uint8_t>;
using NodeId = std::array<std::uint8_t, 16>;
using MatrixRows = std::array<NodeId, 4>;

inline constexpr auto kLbParticleStride = liberafx::gpu::kLbGpuParticleStrideBytes;
inline constexpr auto kLbPacketHeaderBytes = liberafx::gpu::kLbGpuPacketHeaderBytes;
inline constexpr auto kLbInstructionBytes = liberafx::gpu::kLbGpuInstructionBytes;
inline constexpr auto kLbMaxRegisterWords = liberafx::gpu::kLbGpuMaxRegisterWords;
inline constexpr auto kLbMaxParticles = liberafx::gpu::kLbGpuMaxParticlesPerPlayer;
inline constexpr auto kLbMaxFlowResources = liberafx::gpu::kLbGpuMaxFlowResources;
inline constexpr auto kLbMaxFlowBytes = liberafx::gpu::kLbGpuMaxFlowBytes;
inline constexpr auto kLbFlowHeaderBytes = liberafx::gpu::kLbGpuFlowHeaderBytes;
inline constexpr auto kLbMissing = std::numeric_limits<std::uint32_t>::max();

struct Kernel {
    godot::String id;
    godot::PackedByteArray packet;
};

// Copyable authored settings and borrowed asset references; never owns device RIDs.
struct EmitterConfig {
    std::uint32_t customFloatStride = 0;
    // #250: the package has a fixed step, so the draws read drawnParticles (LiberaFxGodotGpuBlend.cpp).
    bool renderBlend = false;
    std::string proceduralMaterial;
    bool hasSpriteAnimation = false;
    ParticleSpriteAnimation spriteAnimation;
    std::array<Kernel, 2> kernels;
    std::uint32_t capacity = 0;
    std::uint32_t seed = 0;
    float sizeScale = 1.0f;
    // Under a Render Texture target: a sprite's node is hidden and its instances draw into the slot (#131); a model,
    // metaball or Engine Material sprite (target.layer) keeps its node on the slot's layer (#132).
    render_targets::Target target;
    // Its place in the Draw Stack under the Framebuffer (sort-order.md; LiberaFxGodotGpuDrawOrder.cpp).
    draw_order::Key sort;
    // Its package box (bounds.md): Fixed for every GPU renderer; absent in older packages (gpuDrawBounds).
    bounds::Box bounds;
    // A sprite quad's (or metaball surface's) material as Core describes it, its frame blending and
    // its resolved material: the default or Engine Material (null for a procedural one).
    sprites::MaterialSource spriteSource;
    bool frameBlend = false;
    // #168 Sprite / Model: the per-particle draw order (0 none, 1 view depth, 2 distance, 3 oldest, 4 youngest first).
    std::uint32_t sortMode = 0;
    // #226 the method (0 exact, 1 cells, 2 buckets over the Fixed bounds box) and its resolution.
    std::uint32_t sortMethod = 0, sortResolution = 0;
    sprites::MaterialChoice spriteMaterial;
    std::array<godot::Ref<godot::Texture2D>, kLbMaxFlowResources> flowTextures;
    // The sprite's Render Graph (renderer bindings): a stage-2 LGPK packet, its output row
    // stride in floats and the offsets of position, right, up, size and color.
    godot::PackedByteArray renderPacket;
    std::uint32_t renderStride = 0;
    // #285 why the renderer depends on the camera (draw::ViewDependence bits from the package).
    std::uint32_t viewDependent = 0;
    std::array<std::uint32_t, 5> renderSlots{};
    draw::MaterialParameters materialParameters; // #300 Sprite, Model
    // A GPU Model Renderer ("builtin:model") instead of the sprite: no texture of its own; its Render
    // Graph declares position, xAxis, yAxis, zAxis, scale and color (modelSlots). modelSource is its model as
    // Core describes it; modelMesh is that model with its material overrides, resolved at creation.
    bool model = false;
    std::array<std::uint32_t, 6> modelSlots{};
    // A GPU Metaball Renderer ("builtin:metaball"): position, radius, weight and color.
    bool metaball = false;
    float metaballIsoLevel = 0.5f;
    float metaballVoxelSize = 0.1f;
    std::int32_t metaballMaxGridResolution = 48;
    // #175 a GPU Decal Renderer ("builtin:decal"): position, xAxis, yAxis, zAxis, size and color (modelSlots), read
    // back and placed as Decal nodes (LiberaFxGodotGpuDecals.cpp); Max angle in degrees.
    bool decal = false;
    double decalMaxAngle = 180;
    // GPU constraint solver (#108, metadata.constraints); disabled = no solver passes.
    GpuConstraintConfig constraints;
    draw::Model modelSource;
    // #181: a Procedural Model on the Model pin (its scope's mesh, bound by bindProceduralMaterials), drawn with
    // proceduralMaterial or white, or with modelMaterial (#380, an Engine Material: the node's override).
    std::string proceduralModel;
    godot::Ref<godot::Material> modelMaterial;
    godot::Ref<godot::Mesh> modelMesh;
    std::vector<GpuModelInput> modelInputs;
    MatrixRows matrixRows{};
    MatrixRows emitterRows{};
    bool hasEmitterMatrix = false;
    bool hasMatrix = false;
    double spawnRate = -1.0;
    bool dynamicSpawnRate = false;
    NodeId spawnRateNode{};
    std::uint32_t spawnRateComponent = 0;
    bool hasBurstTrigger = false;
    NodeId burstCountNode{};
    NodeId burstValueNode{};
    // #128 Owner Discontinuity (render configuration gpuDiscontinuity): the six FloatX4 values read every frame into
    // the FieldMappings rows 16-21 (Happened/Kind/Distance, Offset, Delta Matrix rows 0-3).
    bool hasDiscontinuity = false;
    std::array<NodeId, 6> discontinuityRows{};
    // Ribbon renderers of these particles built on the GPU (#82 W8-4); at most 8.
    std::vector<GpuTopologyDraw> topologyDraws;
    NodeId nodeId{}; // The GPU program's node.
    std::string rendererId; // Its one renderer (the flow id in the package).
    // #274: why this program's instances cannot share one dispatch per step (Core gpu_batch; 0 = they can).
    std::uint8_t batchFallback = 2; // Disabled until the payload says
    // World Field source through GPU readback (#82 W8-5); no tags: not a source.
    GpuFieldSourceConfig fieldSource;
    // Particle Fields this system feeds (#120, GPU gather + readback); empty: none.
    std::vector<GpuParticleFieldConfig> particleFields;
    // Point Sets these particles or their publish-only topologies publish (#140); at most 8.
    std::vector<GpuPointSetPublishConfig> pointSetPublishes;
    // #212: K children per event of the Event Points set at scope index eventSpawnSet, on the GPU (perEvent 0: none).
    std::uint32_t eventSpawnSet = 0, eventSpawnPerEvent = 0;
    // Field2D slots (#82, Sample Field / Field Inside): each samples its producer's FieldOutput on the
    // producer plane. The texture is resolved per scope; the mapping rows are refreshed every frame.
    std::array<bool, kLbMaxFlowResources> fieldSlots{};
    // Scene Depth slots (W7c): the captured linear depth, mapping rows refreshed every frame.
    std::array<bool, kLbMaxFlowResources> sceneDepthSlots{};
    // Fluid 3D volume slots (docs/design/fluid-3d.md §6.1): Field slots reading a Fluid 3D's Published grid.
    std::array<bool, kLbMaxFlowResources> fieldVolumes{};
    std::array<NodeId, kLbMaxFlowResources> fieldProducers{};
    std::array<std::uint32_t, kLbMaxFlowResources> fieldEncodings{}, fieldComponents{};
    std::array<godot::Ref<godot::Texture2DRD>, kLbMaxFlowResources> fieldTextures;
    // Local Field: the scope (template, instance) that owns each producer, found at spawn
    // in this scope or by walking the parent instances. Root = empty template, instance 0.
    std::array<NodeId, kLbMaxFlowResources> fieldScopes{};
    std::array<std::uint64_t, kLbMaxFlowResources> fieldInstances{};
};

struct KernelResources {
    godot::RID storage;
    godot::RID uniforms;
    std::uint32_t packetBytes = 0;
};

// Scope-local ownership only. This is NOT a generation slot or GPU fence.
// The renderer installs cleanup before allocation and drains it before its
// device/queue/shared FlowMap resources are destroyed.
// #285 (camera-views.md, "Per-view evaluation"): a GPU sprite or model draw for one more group of cameras: its node (shown
// to that group's camera layers), MultiMesh and instance resources. A draw that reads the camera has a group per further
// camera, whose Render Graph, sort and instance passes run with that camera's view; while a material reads LOD Fade and
// cameras see different values, each further value is a group whose instances are written once more (LiberaFxGodotGpuViews.cpp).
struct GpuViewVariant {
    std::uint64_t visualId = 0;
    godot::Ref<godot::ShaderMaterial> material;
    godot::Ref<godot::MultiMesh> multiMesh;
    godot::RID modelParameters, modelUniforms, spriteCustom, spriteChannels, spriteChannelUniforms;
    godot::Ref<godot::Texture2DRD> spriteChannelTexture;
    // A GPU metaball group: its own surface (set up by present, then given a node by the next main-thread update).
    GpuMetaballResources metaballSurface;
    bool metaball = false;
    std::shared_ptr<material_parameters::Values> parameters; // #300, as EmitterResources'
    GpuParameterPass parameterPass;
};

struct GpuPoolChunk; // LiberaFxGodotGpuPool.h
// #278 (docs/design/gpu-children.md §8): a pooled system's place, its chunk of a shared pool and the slot in it (render
// thread). Its particles and customStorage are then the chunk's buffers (not owned), its particles at particleBase.
struct GpuPoolPlace {
    GpuPoolChunk* chunk = nullptr;
    std::uint32_t slot = 0;
};

struct EmitterResources {
    EmitterResources() : epoch(std::make_shared<gpu::GenerationEpoch>()),
        scopeEpoch(std::make_shared<gpu::GenerationEpoch>())
    {
    }
    EmitterResources(const EmitterResources&) = delete;
    auto operator=(const EmitterResources&) -> EmitterResources& = delete;
    EmitterResources(EmitterResources&& other) noexcept
    {
        swap(other);
    }
    auto operator=(EmitterResources&& other) noexcept -> EmitterResources&
    {
        if (this != &other)
        {
            releaseOwned();
            swap(other);
        }
        return *this;
    }
    ~EmitterResources()
    {
        releaseOwned();
    }
    // Close admission now, without freeing bytes still held by CPU leases.
    // The final physical owner performs releaseOwned and backend completion.
    void retirePhysical()
    {
        if (epoch)
        {
            epoch->close();
        }
    }
    void releaseOwned()
    {
        retirePhysical();
        auto action = std::exchange(cleanup, {});
        if (action)
        {
            action(*this);
        }
    }
    void swap(EmitterResources& other) noexcept
    {
        using std::swap;
        swap(cleanup, other.cleanup);
        swap(kernelResources, other.kernelResources);
        swap(customStorage, other.customStorage);
        swap(flowMaps, other.flowMaps);
        swap(volumeFields, other.volumeFields);
        swap(frozenFlowMaps, other.frozenFlowMaps);
        swap(registers, other.registers);
        swap(registerCount, other.registerCount);
        swap(renderStorage, other.renderStorage);
        swap(renderRegisters, other.renderRegisters);
        swap(renderOutputs, other.renderOutputs);
        swap(renderParameters, other.renderParameters);
        swap(renderUniforms, other.renderUniforms);
        swap(renderOutput, other.renderOutput);
        swap(renderOutputTexture, other.renderOutputTexture);
        swap(modelParameters, other.modelParameters);
        swap(modelUniforms, other.modelUniforms);
        swap(spriteTimeline, other.spriteTimeline);
        swap(spriteCustom, other.spriteCustom);
        swap(spriteChannels, other.spriteChannels);
        swap(spriteChannelUniforms, other.spriteChannelUniforms);
        swap(spriteChannelTexture, other.spriteChannelTexture);
        swap(parameters, other.parameters);
        swap(parameterPass, other.parameterPass);
        swap(materialShared, other.materialShared);
        swap(particleSort, other.particleSort);
        swap(live, other.live);
        swap(drawBoxes, other.drawBoxes);
        swap(fieldMappingStorage, other.fieldMappingStorage);
        swap(worldFields, other.worldFields);
        swap(worldFieldBytes, other.worldFieldBytes);
        swap(worldFieldWords, other.worldFieldWords);
        swap(worldFieldUpload, other.worldFieldUpload);
        swap(worldFieldFrame, other.worldFieldFrame);
        swap(worldFieldCapacity, other.worldFieldCapacity);
        swap(sceneDepthGeneration, other.sceneDepthGeneration);
        swap(sceneDepthStale, other.sceneDepthStale);
        swap(boundTrace, other.boundTrace);
        swap(fieldMappingData, other.fieldMappingData);
        swap(particles, other.particles);
        swap(poolPlace, other.poolPlace);
        swap(particleBase, other.particleBase);
        swap(drawnCustom, other.drawnCustom);
        swap(previousParticles, other.previousParticles);
        swap(drawnParticles, other.drawnParticles);
        swap(previousValid, other.previousValid);
        swap(output, other.output);
        swap(publishUniforms, other.publishUniforms);
        swap(outputTexture, other.outputTexture);
        swap(material, other.material);
        swap(multiMesh, other.multiMesh);
        swap(visualId, other.visualId);
        swap(viewVariants, other.viewVariants);
        swap(retiredViewVariants, other.retiredViewVariants);
        swap(executionTrace, other.executionTrace);
        swap(executionPasses, other.executionPasses);
        swap(epoch, other.epoch);
        swap(scopeEpoch, other.scopeEpoch);
        swap(privateValidation, other.privateValidation);
        swap(sourceTicket, other.sourceTicket);
        swap(writeSealed, other.writeSealed);
        swap(identityIds, other.identityIds);
        swap(expectedBirths, other.expectedBirths);
        swap(particleReceipt, other.particleReceipt);
        swap(receiptUniforms, other.receiptUniforms);
        swap(emptyIdentity, other.emptyIdentity);
        swap(emptyReceipt, other.emptyReceipt);
        swap(recordedScope, other.recordedScope);
        swap(recordedNonce, other.recordedNonce);
        swap(recordedParentNonce, other.recordedParentNonce);
        swap(recordedSourceSelector, other.recordedSourceSelector);
        swap(frameSelector, other.frameSelector);
        swap(recordedStart, other.recordedStart);
        swap(recordedCount, other.recordedCount);
        swap(privateSelectionFixture, other.privateSelectionFixture);
        swap(selectedPresentation, other.selectedPresentation);
        swap(verificationHost, other.verificationHost);
        swap(topologies, other.topologies);
        swap(metaballSurface, other.metaballSurface);
        swap(decals, other.decals);
        swap(constraintSolver, other.constraintSolver);
        swap(fieldReadback, other.fieldReadback);
        swap(particleGathers, other.particleGathers);
        swap(pointSetSnapshots, other.pointSetSnapshots);
        swap(events, other.events);
        swap(eventCopies, other.eventCopies);
        swap(spawnState, other.spawnState);
        swap(prepareSpawnUniforms, other.prepareSpawnUniforms);
    }
    std::function<void(EmitterResources&)> cleanup;
    std::array<KernelResources, 2> kernelResources;
    godot::RID customStorage;
    // Flow map textures by resource slot (invalid = unused). Normal mode borrows Impl::flowTextures;
    // private candidates bind their own frozenFlowMaps copies, which alone carry release authority.
    std::array<godot::RID, kLbMaxFlowResources> flowMaps{};
    godot::RID volumeFields; // Borrowed: the one Fluid 3D producer's Published grid (binding 4).
    std::array<godot::RID, kLbMaxFlowResources> frozenFlowMaps{}; // Private candidate-owned snapshots.
    godot::RID registers; // Simulation registers (#225): capacity x registerCount words, word-major.
    std::uint32_t registerCount = 0;
    // Render Graph (renderer bindings): packet, registers, output rows, parameters (UBO) and the
    // RGBA32F presentation of the output rows (diagnostics).
    godot::RID renderStorage, renderRegisters, renderOutputs, renderParameters, renderUniforms, renderOutput;
    godot::Ref<godot::Texture2DRD> renderOutputTexture;
    // GPU Model and Sprite Renderers: the instance kernel's parameters (UBO) and bindings; it writes
    // the MultiMesh's own GPU buffer (Transform3D + custom data = color, 16 floats per instance).
    godot::RID modelParameters, modelUniforms;
    // GPU Sprite Renderer (sprite-materials.md): the sprite timeline records, channels 4-19 of every
    // instance (4 float4 each) and their RGBA32F copy the material reads (sprites::kLbInstancesPerRow).
    godot::RID spriteTimeline, spriteCustom, spriteChannels, spriteChannelUniforms;
    godot::Ref<godot::Texture2DRD> spriteChannelTexture;
    // #300: what each instance gives the material, null when it does not include parameters.gdshaderinc (made at
    // attachment, its range fixed then), and the pass that writes it (render thread).
    std::shared_ptr<material_parameters::Values> parameters;
    GpuParameterPass parameterPass;
    bool materialShared = false; // the sprite's material is every effect's: nothing is set on it
    // #168 the draw order (LiberaFxGodotGpuSort.cpp): the sorted table, the slot each sprite instance draws and its copy.
    GpuParticleSortResources particleSort;
    std::vector<GpuDrawBoxPass> drawBoxes; // #413 measured for an editor's preview: the particles' draw, then each topology's
    GpuLiveResources live; // #295 only the live instances are drawn (LiberaFxGodotGpuLive.cpp)
    godot::RID fieldMappingStorage;
    godot::PackedByteArray fieldMappingData;
    // #175 GPU Event Points (binding 6): eventCopies x capacity copies when a publish has events (2, or 10 with broken
    // links, #193), else one zeroed copy.
    godot::RID events;
    std::uint32_t eventCopies = 0;
    // #212 (binding 13): SpawnState, 16 words; a zeroed stand-in without an event spawn. PrepareSpawn's uniform set.
    godot::RID spawnState, prepareSpawnUniforms;
    // World Fields the program reads (W6-1/W8): the host's packed bindings of this scope, staged on
    // the main thread and uploaded before simulation into a buffer that grows (rebinding the kernels).
    godot::RID worldFields;
    godot::PackedByteArray worldFieldBytes;
    // worldFieldWords: the whole block; worldFieldUpload: the words of it that worldFieldBytes holds (#455).
    std::uint32_t worldFieldWords = 0, worldFieldUpload = 0, worldFieldCapacity = 0;
    std::uint64_t worldFieldFrame = 0; // fluidGridFrame of the words
    // Scene Depth (W7c): the depth texture generation the kernels bind; stale = rebind before dispatch.
    std::uint64_t sceneDepthGeneration = 0;
    bool sceneDepthStale = false;
    bool boundTrace = false; // The kernels bind executionTrace (verification capture).
    godot::RID particles;
    // #250 fixed-step render interpolation (EmitterConfig::renderBlend): the particles copied just before the last step
    // of an advance (valid once copied) and the particles every draw-side kernel reads: their mix with the last step by
    // the clock's alpha, or a copy of the last step. Not allocated without a fixed step: the draws read particles.
    godot::RID previousParticles, drawnParticles;
    bool previousValid = false;
    auto drawParticles() const -> const godot::RID& { return drawnParticles.is_valid() ? drawnParticles : particles; }
    // #278: a pooled system (poolPlace.chunk set) reads its particles from particleBase; drawnParticles is its own (base
    // 0), with drawnCustom, the slot's custom data copied beside it.
    GpuPoolPlace poolPlace;
    std::uint32_t particleBase = 0;
    godot::RID drawnCustom;
    auto pooled() const -> bool { return poolPlace.chunk != nullptr; }
    auto drawBase() const -> std::uint32_t { return drawnParticles.is_valid() ? 0u : particleBase; }
    // What the instance kernels draw at each rank: the sorted table (#168) or the live slots first (#295), when ordered().
    auto drawOrder() const -> const godot::RID& { return particleSort.size == 0 && live.order.is_valid() ? live.order : particleSort.order; }
    auto ordered() const -> bool { return particleSort.size != 0 || live.enabled; }
    auto drawCustom() const -> const godot::RID& { return drawnCustom.is_valid() ? drawnCustom : customStorage; }
    godot::RID output;
    godot::RID publishUniforms;
    godot::Ref<godot::Texture2DRD> outputTexture;
    godot::Ref<godot::ShaderMaterial> material;
    godot::Ref<godot::MultiMesh> multiMesh;
    std::uint64_t visualId = 0;
    std::vector<GpuViewVariant> viewVariants;        // groups 1.. of cameras (group 0 is the draw above)
    std::vector<GpuViewVariant> retiredViewVariants; // their device resources are freed by the next present
    bool cameraSplit = false; // #285 the node shows to group 0's camera only (its layer mask is LIBERA's)
    std::vector<GpuTopologyResources> topologies; // One per EmitterConfig::topologyDraws once set up.
    // A GPU Metaball Renderer's surface (EmitterConfig::metaball); released by releaseMetaball.
    GpuMetaballResources metaballSurface;
    // A GPU Decal Renderer's readback ring and Decal nodes (EmitterConfig::decal); released by releaseGpuDecals.
    std::shared_ptr<GpuDecalState> decals;
    // The constraint solver's scratch and uniform sets (EmitterConfig::constraints); released by releaseConstraints.
    GpuConstraintResources constraintSolver;
    std::shared_ptr<GpuFieldReadbackState> fieldReadback; // When EmitterConfig::fieldSource has tags.
    std::vector<std::shared_ptr<GpuParticleGatherState>> particleGathers; // One per EmitterConfig::particleFields.
    std::vector<std::shared_ptr<GpuPointSetSnapshot>> pointSetSnapshots; // One per EmitterConfig::pointSetPublishes (#140).
    godot::RID executionTrace;
    std::uint32_t executionPasses = 0;
    // Physical owner and logical scope have independent revocation domains.
    // Resources never own logical cancellation authority. The controller's
    // stop/removal path closes scopeEpoch explicitly before releasing resources.
    std::shared_ptr<gpu::GenerationEpoch> epoch;
    std::shared_ptr<gpu::GenerationEpoch> scopeEpoch;
    bool privateValidation = false;
    gpu::GenerationTicket sourceTicket;
    bool writeSealed = false;
    godot::RID identityIds, expectedBirths, particleReceipt, receiptUniforms, emptyIdentity, emptyReceipt;
    std::uint64_t recordedScope = 0, recordedNonce = 0, recordedParentNonce = 0;
    std::uint32_t recordedSourceSelector = 2;
    godot::RID frameSelector; // Candidate-local uint[1], never a global active cell.
    std::uint32_t recordedStart = 0, recordedCount = 0;
    bool privateSelectionFixture = false;
    bool selectedPresentation = false; // Private header row; ordinary image ABI unchanged.
    // Opaque immutable CPU-only Host pin; never copied with emitter settings.
    // Assigned before private GPU recording, retained through resource cleanup.
    std::shared_ptr<const void> verificationHost;
};

// Copyable scheduling snapshot: no RID, visual object or cleanup authority.
// Inactive recording advances only its private copy of this state.
struct EmitterFrame {
    // #135: false = the emitter was not in view for 2 frames: present skips its Render Graph and instance writes.
    bool buildRender = true;
    // #231 (quality-lod.md §8.1): set to Stop and off at the host's tier: not simulated; cleared once when it stops.
    bool qualityStopped = false;
    bool stopCleared = false;
    std::uint32_t presentationColumns = 64;
    std::uint32_t presentationStride = 5;
    NodeId containerId{};
    GeneratorInstanceId instanceId = 0;
    double startTime = 0.0;
    std::array<float, 16> emitterTransform{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    double remainder = 0.0;
    double sampledSpawnRate = 0;
    // #147: the fixed step this advance dispatches (its inputs are that step's, SpawnableHost::fixedStepValue); -1 =
    // the effect has no fixed step or no step ran: inputs are the current values.
    int inputStep = -1;
    // Effect seconds of the current step before the host emission end.
    double emissionSeconds = 0;
    bool emissionOpen = true;
    double lastBurstCounter = 0.0;
    std::uint32_t pendingBurst = 0;
    std::uint32_t cursor = 0;
    std::uint32_t frame = 0;
    // #213: particles born so far (mod 2^32); the shader makes each newborn's id and Seed from it (SpawnTotal).
    std::uint32_t spawnTotal = 0;
    // GPU constraints (#108): particles spawned since this emitter's state began, this step's included.
    std::uint32_t constraintSpawnTotal = 0;
    // #212: the scope installed this frame's Event Points; the next step's PrepareSpawn takes them.
    bool eventSpawnTake = false;
    // #109: the gpu-particle QualityTier constant, tier + 1 (0 = not provided, the shader reads High).
    std::uint32_t qualityTier = 0; // also the gpu-render-graph QualityTier constant
    std::array<float, 2> finish{}; // #290 FinishTime (seconds + 1 while finishing, else 0) and FinishProgress
    // #128: this frame's Owner Discontinuity rows (FieldMappings rows 16-21): (Happened, Kind, Distance, 0), (Offset, 0), Delta Matrix rows 0-3.
    std::array<float, 24> effectValueRows{0,0,0,0, 0,0,0,0, 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    // #182: the Emitter Delta Matrix rows and (Delta Position, 0) of this step (FieldMappings rows 22-26).
    liberafx::gpu::LbGpuEmitterDelta emitterDelta;
    // #437: how this step's births are spread along the emitter's way (FieldMappings rows 27-34); zero: they are not.
    std::array<float, liberafx::gpu::kLbGpuBirthRowCount * 4> birthRows{};
    // Render Graph inputs of the latest frame: view rows (camera in effect world space), then draw
    // rows (simulation to effect world space), row-major; and the effect time.
    std::array<float, 32> renderRows{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1, 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    // #124: the Render View's projection in effect space (gpu-render-graph ViewProjection).
    std::array<float, 4> renderProjection{0.0f, 1.5707964f, 1.0f, 0.1f};
    bool materialReadsLodFade = false; // #285: its material reads LOD Fade (checked each frame)
    // Each camera group's LOD Fade (fade, progress, direction, 0) for its instance's material (one entry while they agree).
    std::vector<std::array<float, 4>> lodFadeGroups;
    // #285: a view-dependent draw seen by more than one camera has one group per camera (the same groups as
    // lodFadeGroups): each group's camera (ObjectID), and its view rows (16) and projection (4) from updateRenderView.
    // Empty: one group, the draw's Render View camera (renderRows / renderProjection).
    std::vector<std::uint64_t> viewCameras;
    std::vector<std::array<float, 20>> viewGroupRows;
    float renderTime = 0;
    // Effect space to the GPU root's space (the coordinate basis), affine rows: a GPU model's
    // instances are EffectToHost * M * EffectToHost^-1 in the MultiMesh node's own space.
    std::array<float, 12> effectToHost{1,0,0,0, 0,1,0,0, 0,0,1,0};
    // #144 stage 5: the host's instance origin O in host coordinates (double). Effect-space values are relative to it;
    // anchoredRows adds it to effectToHost's translation in double, relative to the sort anchor.
    std::array<double, 3> originHost{};
    // The sort anchor of this frame (sort-order.md): the draw nodes sit there and their geometry is relative to it.
    godot::Vector3 sortAnchor;
    // #146/#185: this frame's tier and units per metre for the LOD view layers (placeSortedDraws).
    int lodTier = 2;
    // #413 while an editor's preview measures: the particles' draw and each topology draw, seen from their Bounds.
    GpuDrawBoxPlace drawBoxPlace;
    std::vector<GpuDrawBoxPlace> stripBoxPlaces;
    double lodUnitsPerMetre = 1.0;
    // With graph-driven Material pin inputs: this scope's copy of the model mesh and its driven
    // materials (one per modelInputs entry), updated every frame.
    godot::Ref<godot::Mesh> modelInputMesh;
    std::vector<godot::Ref<godot::ShaderMaterial>> modelInputMaterials;
};

struct Emitter : EmitterConfig, EmitterResources, EmitterFrame {
    explicit Emitter(EmitterConfig config) : EmitterConfig(std::move(config))
    {
    }
    Emitter(const Emitter&) = delete;
    auto operator=(const Emitter&) -> Emitter& = delete;
    Emitter(Emitter&&) = default;
    auto operator=(Emitter&&) -> Emitter& = default;
    // Synchronous consumer acquisition under the existing renderer lifecycle.
    // This reference is not an asynchronous lease or a GPU retirement fence.
    auto particleResources() -> EmitterResources&
    {
        return *this;
    }
    auto particleResources() const -> const EmitterResources&
    {
        return *this;
    }
};

// #300, main thread: the values of a draw whose material reads them and their place for its node's instance.
auto attachParameters(const EmitterConfig& emitter, bool reads, const godot::RID& instance) -> std::shared_ptr<material_parameters::Values>;
// Render thread, after the instance kernel: this frame's values of the emitter's current presentation.
auto recordEmitterParameters(godot::RenderingDevice& device, Emitter& emitter) -> bool;

// Draw order (sort-order.md, LiberaFxGodotGpuDrawOrder.cpp): once per frame before presentation, each emitter's
// sort anchor (the owner's position), its nodes moved there with their sort offsets, and Global Order on materials.
// Each draw node's custom AABB is its package box (bounds.md) in the scope owner's space, converted with coordinates.
// #146/#185: tier (lod_views::tierOf) picks the LOD bands of limited draws; their nodes get the LOD view layers.
// #262: an emitter of a Spawnable instance sorts, measures LOD and centres its box at its Instance Matrix position.
void placeSortedDraws(std::vector<Emitter>& emitters, godot::Node3D* root, const SpawnableHost& host, int tier);
// effectToHost x Translate(O) relative to the sort anchor (O - anchor taken in double, #144 stage 5): the rows the
// instance, metaball and topology writers place geometry with.
auto anchoredRows(const Emitter& emitter) -> std::array<float, 12>;
// The GPU writes the instance buffer, so the AABB Godot derives from the (all-zero) CPU buffer is empty
// and Godot skips the draw even with culling ignored: MultiMesh bounds that cover any scene, until the package
// box replaces them (placeSortedDraws; culling then uses that box). The box is kLbGpuDrawExtentMetres on each side
// of the node, in host units: unitsPerMetre is the effect basis' (#162).
inline constexpr double kLbGpuDrawExtentMetres = 1.0e5;
auto gpuDrawBounds(double unitsPerMetre) -> godot::AABB;
// The basis' units per metre carried by emitter.effectToHost (the length of its first column); 1 before it is set.
auto unitsPerMetreOf(const Emitter& emitter) -> double;
// A renderer under a Render Texture target never draws into the scene: a sprite's node is hidden and its instances
// draw into the slot (submitRenderTargets, #131); any other renderer's node moves to the slot's layer (#132).
void hideSkippedDraw(const EmitterConfig& emitter, std::uint64_t visualId);

// Per-frame Effect Graph inputs of one emitter (LiberaFxGodotGpuFrameInputs.cpp, main thread): burst triggers,
// the Emitter Matrix and the Owner Discontinuity rows (#128).
// #224: only the burst trigger counters (also read first by readFrameInputs).
void readBurstInputs(Emitter& emitter, SpawnableHost& host);
// One Effect Graph value of the emitter's scope: of its inputStep when it has one (#147), else the current value.
auto readEmitterValue(const Emitter& emitter, SpawnableHost& host, const NodeId& node, std::array<double, 4>& values,
    std::uint8_t& width) -> Result;
// #147: asks the host to record, after each fixed step, every value the emitter's inputs read.
auto watchFixedStepInputs(const Emitter& emitter, SpawnableHost& host) -> Result;
auto readFrameInputs(Emitter& emitter, SpawnableHost& host, godot::String& error) -> Result;
// The gpu-particle FieldMappings buffer (binding 7): four float4 rows per texture slot (4 slots), then at
// kLbDiscontinuityRow the six #128 Owner Discontinuity rows (LiberaGpuDiscontinuityRow() in GpuParticle.lsl).
inline constexpr auto kLbDiscontinuityRow = liberafx::gpu::kLbGpuDiscontinuityRow;
inline constexpr auto kLbFieldMappingBytes = liberafx::gpu::kLbGpuFieldMappingRowCount * 16u;
// The Render Graph view rows and projection of the current camera, in effect world space (LiberaFxGodotGpuFrameInputs.cpp).
auto updateRenderView(Emitter& emitter, SpawnableHost& host, const godot::Node3D* root, double elapsed, godot::String& error)
    -> Result;
// #128: copy the emitter's current discontinuity rows (zeros, identity Delta Matrix when unused) into its staged
// FieldMappings bytes; false when they are not allocated.
auto writeEffectValues(Emitter& emitter) -> bool;
// #128: the frame a ribbon Render Graph sees, as the emitter's sprite Render Graph (LiberaFxGodotGpuRenderGraphs.cpp).
auto topologyRenderFrame(const Emitter& emitter) -> GpuTopologyRenderFrame;

// Copy the model mesh and the materials its driven inputs set, for this scope (LiberaFxGodotGpuModelInputs.cpp).
auto prepareGpuModelInputMaterials(Emitter& emitter) -> Result;
// #380: modelMaterial with the draw's Global Order: this scope's copy changes in place, a shared one is copied.
auto prioritizedModelMaterial(const Emitter& emitter) -> godot::Ref<godot::Material>;
// Read this scope's driven Material pin input values and set them on its materials.
auto updateGpuModelInputs(Emitter& emitter, SpawnableHost& host) -> Result;

static_assert(std::is_copy_constructible_v<EmitterConfig>);
static_assert(std::is_copy_constructible_v<EmitterFrame>);
static_assert(!std::is_copy_constructible_v<EmitterResources>);
static_assert(!std::is_copy_assignable_v<EmitterResources>);
static_assert(!std::is_copy_constructible_v<Emitter>);
static_assert(!std::is_copy_assignable_v<Emitter>);
static_assert(std::is_move_constructible_v<Emitter>);
static_assert(std::is_move_assignable_v<Emitter>);
static_assert(std::is_nothrow_move_constructible_v<EmitterResources>);

struct EmitterTemplate {
    NodeId containerId{};
    std::vector<EmitterConfig> emitters;
    // Borrowed immutable FlowMap bindings, indexed exactly like emitters.
    // These are assigned explicitly to a fresh child, never copied with config.
    std::vector<std::array<godot::RID, kLbMaxFlowResources>> flowBindings;
    std::vector<Fluid2DProgram> fluids;
    std::vector<Fluid3DProgram> volumes;
    std::vector<GeneratedGpuDrawTexture> drawBindings;
    // Local Field: the scopes above this one, nearest first (empty id = the root); set when it reads ancestor fluids.
    std::vector<NodeId> parentScopes;
};

auto fail(godot::String& error, const godot::String& detail,
    Result result = Result::InvalidBinary) -> Result;
auto word(const std::uint8_t* bytes) -> std::uint32_t;
auto floatWord(const std::uint8_t* bytes) -> float;
void putWord(std::uint8_t* bytes, std::uint32_t value);
void putFloat(std::uint8_t* bytes, float value);
auto isFloat(std::uint32_t type) -> bool;
auto lanes(std::uint32_t type) -> std::uint32_t;
// One package scope's GPU work (LiberaFxGodotGpuPayload.cpp): Core reads the GPU containers, program manifest and render
// configuration (liberafx/engine/Gpu/LbGpuPayload.h); the adapter resolves textures and render target slots.
struct GpuScopeConfig {
    std::vector<EmitterConfig> emitters;
    std::vector<Fluid2DProgram> fluids;
    std::vector<Fluid3DProgram> volumes;
    std::vector<GeneratedGpuDrawTexture> drawBindings;
    std::vector<NodeId> parentScopes; // set when the scope reads ancestor fluids (Local Field)
    std::vector<gpu_payload::NodePackUse> nodePacks; // #326
};
auto readGpuScope(const Bytes& containers, const Bytes& manifest, const Bytes& renderConfig, const Textures& textures,
    GpuScopeConfig& out, godot::String& error) -> Result;

} // namespace liberafx::godot_adapter::gpu_detail
