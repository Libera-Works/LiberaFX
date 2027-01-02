#pragma once

#include "LiberaFxGodotDrawVisibility.h"
#include "LiberaFxGodotRibbon.h"
#include "LiberaFxGodotBounds.h"
#include "LiberaFxGodotDrawOrder.h"
#include "LiberaFxGodotProcedural.h"
#include "LiberaFxGodotGpu.h"
#include "LiberaFxGodotRenderServer.h"
#include "LiberaFxGodotRenderTarget.h"
#include "LiberaFxGodotRenderTargetSlots.h"
#include "LiberaFxGodotRenderTargetLayers.h"
#include "LiberaFxGodotSprites.h"
#include "LiberaFxGodotCpuSpriteBatches.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Renderer/LbLights.h"
#include "liberafx/engine/Renderer/LbMetaballMemory.h"
#include "Light/LiberaFxGodotEngineLights.h"
#include "Light/LiberaFxGodotFakeLights.h"
#include "Project/LiberaFxGodotProjectDraws.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "LiberaFxGodotMaterialParameters.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include "liberafx/engine/Host/LbSceneBindings.h"
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/string.hpp>
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace liberafx::godot_adapter {
namespace gpu_detail {
class CpuSpriteGpu; // #151 fix 2b (Gpu/LiberaFxGodotGpuCpuSprites.h)
}

class PackageGpuRenderer;
class PackageRenderRenderer;

// #368, #562: the scope's clocks for a CPU Render Graph that reads one; nothing is asked for any other graph.
inline auto setRenderGraphClock(RenderGraphEvaluator& evaluator, const SpawnableHost& host, const SpawnableScope& scope) -> Result
{
    if (!evaluator.program().readsTime()) return Result::Ok;
    auto clock = ScopeClock{};
    const auto result = host.scopeClock(scope, clock);
    return result == Result::Ok ? evaluator.setClock(clock) : result;
}

class LiberaRenderScopeNode final : public godot::Node3D {
    GDCLASS(LiberaRenderScopeNode, godot::Node3D)
public:
    void setRenderer(PackageRenderRenderer* renderer);
    void _notification(int what);
protected:
    static void _bind_methods() {}
private:
    PackageRenderRenderer* renderer_ = nullptr;
};

using MeshBindings = std::unordered_map<std::string, godot::Ref<godot::Mesh>>;
using TextureBindings = std::unordered_map<std::string, godot::Ref<godot::Texture2D>>;
using MaterialBindings = std::unordered_map<std::string, godot::Ref<godot::Material>>;

// CPU package renderer. Engine assets are supplied explicitly by the Godot caller.
class PackageRenderRenderer final {
public:
    struct Draws;
    // kept: what an earlier play of the effect has read (PreparedDraws); null in it: it is read here, and given back.
    static auto create(const host::EffectPlan& plan, const MeshBindings& meshBindings,
                       const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
                       std::unique_ptr<PackageRenderRenderer>& out, godot::String& error, PackageGpuRenderer* gpu = nullptr,
                       std::shared_ptr<const Draws>* kept = nullptr) -> Result;
    ~PackageRenderRenderer();

    // `host` has the graphics memory of the effect; `error`: what does not fit, with `effectName`.
    void setKept(std::shared_ptr<KeptResources> kept) { procedural_->setKept(std::move(kept)); }
    auto attach(godot::Node& owner, const CoordinateBasis& coordinates, SpawnableHost& host, const std::string& effectName, godot::String& error) -> Result;
    // For each Spawnable instance that began or ended, then updateValues once a frame, never while the host advances on a worker.
    auto handleEvent(const SpawnableHostEvent& event, PackageGpuRenderer* gpu,
        godot::String& gpuError) -> Result;
    auto updateValues(SpawnableHost& host, double effectTime) -> Result;
    auto renderStats() const -> godot::Dictionary;
    // #300: why renderers of this effect keep a material per effect (Core's draw::Draw::unmerged of every scope).
    auto unmerged() const -> const godot::PackedStringArray& { return draws_->unmerged; }
    // #302: the project renderers this effect names and nobody has registered by now, each once.
    auto missingRenderers() const -> godot::PackedStringArray;
    auto missingRenderers(const std::uint8_t containerId[16]) const -> std::uint32_t; // the draws left out in one instance of this group
    // Once when a play starts: counts the root's draws that were left out and warns once per renderer name and run.
    void reportMissingRenderers(SpawnableHost& host, const godot::String& effect) const;
    // #647: the slots of the CPU particles' models that nobody gave a material; Core has the sentence for the log.
    void reportPlainSlots(SpawnableHost& host) const;
    // #257: the three numbers the player reports every frame (renderStats' ribbon_vertices,
    // cpu_particle_active_records, draw_skips), without building the dictionary.
    void engineCounts(std::uint64_t& ribbonVertices, std::uint64_t& cpuActiveRecords, std::uint64_t& drawSkips) const;
    // #88: the particle-topology Ribbon renderers (LiberaFxEffect::get_topology_ribbons).
    auto topologyRibbons() const -> godot::Dictionary;
    // #135: skip render data of draws outside the camera's frustum (false = always build, debugging); per-draw state.
    void setSkipUnseenDraws(bool skip) noexcept { skipUnseen_ = skip; }
    auto drawVisibility() const -> godot::Array { return visibility_.list(); }
    void synchronizePresentation(bool exiting = false);
    // Call before an explicit non-contiguous seek; backwards time also resets automatically.
    void resetRibbonHistories();

private:
    struct Input final {
        std::array<std::uint8_t, 16> sourceNodeId{};
        std::array<double, 4> defaults{};
        std::uint8_t width = 0;
        std::uint8_t sourceComponent = 0;
        bool connected = false;
    };
    struct Draw final {
        struct Parameter final {
            std::int32_t slot = 0;
            godot::StringName name;
            Input input{};
            godot::Ref<godot::Texture2D> texture;
        };
        std::array<std::uint8_t, 16> nodeId{};
        std::string assetIdentity;
        bool ribbon = false;
        draw_order::Key sort; // A Ribbon renderer's place in the Draw Stack (sort-order.md).
        bounds::Box bounds; // A Ribbon renderer's package bounds (bounds.md).
        render_targets::Target target; // A Ribbon renderer under a Render Texture target draws through its layer (#132).
        std::string proceduralMaterial;
        ribbon_adapter::Definition ribbonDefinition;
        std::uint32_t ribbonViewDependent = 0; // #285 draw::ViewDependence bits; 0: one strip for every camera
        std::unordered_map<std::int32_t, godot::Ref<godot::Material>> materials;
        std::vector<Parameter> parameters;
        std::vector<GeneratedGpuDrawTexture> generatedTextures;
    };
    struct RenderInstance final {
        std::unique_ptr<RibbonRenderer> ribbon;
        std::unique_ptr<render_targets::LayerHandle> layer; // a ribbon under a Render Texture target (#132)
        godot::Ref<godot::QuadMesh> quad;
        std::unordered_map<std::int32_t, godot::Ref<godot::ShaderMaterial>> shaderMaterials;
        OwnedRenderingRid instance;
        std::uint64_t picture = 0; // #515: ScopePause::picture that the strip was built from, or 0
    };
    struct CpuParticleDraw final {
        std::vector<std::uint32_t> materialCustomSlots;
        bool hasSpriteAnimation = false;
        ParticleSpriteAnimation spriteAnimation;
        std::vector<std::array<std::uint8_t, 16>> drawRows;
        std::array<std::uint8_t, 16> nodeId{};       // the renderer's card
        std::array<std::uint8_t, 16> systemNodeId{}; // whose particles it draws; other renderers may share it
        draw_order::Key sort; // Its place in the Draw Stack (sort-order.md).
        bool mayShareBatch = false; // #265: Core's answer (draw::mayShareBatch)
        bounds::Box bounds; // Its package bounds (bounds.md).
        // A renderer under a Render Texture target draws into its slot, never into the scene: sprites with the
        // RenderTargetSprite pass (#131), models, metaballs and Engine Material sprites through the layer (#132).
        render_targets::Target target;
        double drawScale = 1;
        // #168 Sprite / Model: the order its particles are drawn in (liberafx/engine/Particles/LbParticleSort.h).
        ParticleSortMode sortMode = ParticleSortMode::None;
        // #226 Exact, Cells or Buckets and its resolution.
        ParticleSortMethod sortMethod = ParticleSortMethod::Exact;
        std::uint32_t sortResolution = 0;
        // A sprite quad's material (sprite-materials.md) and whether its flipbook crossfades frames.
        sprites::MaterialChoice material;
        bool frameBlend = false;
        bool castShadows = false; // draw::Draw::castShadows
        // The Procedural Material of a sprite (material.procedural) or of a procedural model.
        std::string proceduralMaterial;
        // A model renderer drawing a Procedural Model (the procedural scope's mesh) instead of modelDraw's asset. modelDraw
        // then has the Engine Material of its one surface, if it has one (#380).
        std::string proceduralModel;
        // The sprite's compiled Render Graph and its float offsets of position, right, up, size and color;
        // a model renderer's: position, xAxis, yAxis, zAxis, scale and color.
        std::shared_ptr<const RenderGraphProgram> renderGraph;
        std::array<std::uint32_t, 6> renderSlots{};
        liberafx::draw::MaterialParameters materialParameters; // #300 Sprite, Model
        // #151 fix 2b: a sprite's Render Graph as a GPU program (Core's gpuRenderGraph); null keeps the CPU path.
        std::shared_ptr<const liberafx::draw::CpuSpriteGpuProgram> gpuProgram;
        std::uint32_t viewDependent = 0; // #285 why the draw depends on the camera (draw::ViewDependence bits)
        // A model renderer draws modelDraw's model with its materials at each particle.
        bool model = false;
        Draw modelDraw;
        auto engineMaterialOnProcedural() const -> bool { return !proceduralModel.empty() && !modelDraw.materials.empty(); }
        auto proceduralOnEngineModel() const -> bool { return model && proceduralModel.empty() && !proceduralMaterial.empty(); } // #380
        // A metaball renderer surfaces particles as a fused Marching Cubes ArrayMesh, drawn with
        // material (Default = lit vertex colour, an Engine Material or a Procedural Material) and the
        // Fluid 2D outputs bound to its Engine Material (generatedTextures, by this renderer's node id).
        bool metaball = false;
        float metaballIsoLevel = 0.5f;
        float metaballVoxelSize = 0.1f;
        std::int32_t metaballMaxGridResolution = 48;
        std::vector<GeneratedGpuDrawTexture> generatedTextures;
        // #171 a decal renderer: one RenderingServer decal per particle, placed by its Render Graph (position,
        // xAxis, yAxis, zAxis, size, color); material is its Engine Material (a BaseMaterial3D's textures).
        bool decal = false;
        double decalMaxAngle = 180;
        std::shared_ptr<const liberafx::draw::Draw> light; // #150 a Light Renderer: what draw::LightCard reads
        std::shared_ptr<const liberafx::draw::Draw> project; // #302 a renderer of the project; material is its Engine Material
    };
    struct CpuParticleRenderInstance final {
        bool castShadows = false;
        void setShadows(const OwnedRenderingRid& drawn) const
        {
            godot::RenderingServer::get_singleton()->instance_geometry_set_cast_shadows_setting(drawn.get(), castShadows
                ? godot::RenderingServer::SHADOW_CASTING_SETTING_ON : godot::RenderingServer::SHADOW_CASTING_SETTING_OFF);
        }
        // The quad's (or procedural model's) material; procedural materials bind their program to it.
        godot::Ref<godot::Material> drawMaterial;
        godot::Ref<godot::ShaderMaterial> spriteMaterial;
        // Channels 4-19 of every sprite instance (sprites::uploadChannels).
        std::vector<float> channels;
        godot::PackedByteArray channelBytes;
        godot::Ref<godot::ImageTexture> channelTexture;
        bool proceduralBlendResolved = false;
        godot::Ref<godot::ImageTexture> particleMaterialTexture;
        godot::PackedByteArray particleMaterialBytes;
        float localTime = 0; // a Procedural Material's time, in every particle's values (#300)
        godot::Ref<godot::ImageTexture> particleExtraTexture;
        godot::PackedByteArray particleExtraBytes;
        std::vector<float> particleExtraBatch;
        std::size_t instanceStride = 16;
        godot::Ref<godot::QuadMesh> quad;
        godot::PackedFloat32Array buffer;
        std::uint32_t capacity = 0;
        std::uint32_t activeCount = 0;
        godot::Basis boundsBasis;
        godot::Transform3D drawWorld;
        bool hasDrawWorld = false;
        std::uint64_t picture = 0;       // #515: ScopePause::picture that its instances were written for, or 0,
        godot::Transform3D pictureAt;    // and where they stood then: the positions are relative to it
        godot::Vector3 pictureShift;
        // Nothing of it has to be written again.
        [[nodiscard]] bool rests(std::uint64_t still) const noexcept { return still != 0 && still == picture; }
        // The instance transform of the last update: the draw basis at the sort anchor; the positions written
        // then are shifted by sortShift into it (draw_order::place).
        godot::Transform3D placed;
        godot::Vector3 sortShift;
        bool hasPlaced = false;
        bool boundsValid = false;
        bool instancesOnGpu = false; // #285: the last update wrote the instances on the GPU (no CPU instance array)
        // #135: the box last given to the engine for culling (instance space), read back without the server.
        godot::AABB cullBox;
        bounds::Box bounds; // The draw's package bounds (bounds.md), resolved into the instance space.
        // One evaluator per instance (evaluators are not reentrant) and its reused buffers.
        std::shared_ptr<RenderGraphEvaluator> renderEvaluator;
        std::vector<RenderParticle> renderParticles;
        std::vector<double> renderCustom;
        std::vector<double> renderOutputs;
        // #168 the per-particle sort: keys, the draw order and the scratch copy the permutation goes through.
        std::vector<float> sortKeys;
        std::vector<std::uint32_t> sortOrder;
        std::vector<std::uint32_t> sortWork; // #226 Cells / Buckets scratch
        std::vector<std::uint8_t> sortScratch;
        // A model renderer's mesh (materials applied) and the radius of its bounds around its origin.
        godot::Ref<godot::Mesh> modelMesh;
        // The model's per-renderer material instances by slot, for Material pin inputs driven by the graph.
        std::unordered_map<std::int32_t, godot::Ref<godot::ShaderMaterial>> modelMaterials;
        double modelRadius = 0;
        bool modelCanGrow = false; // a Procedural Model: its values can change its size while it plays
        OwnedRenderingRid multiMesh;
        OwnedRenderingRid instance;
        // Model particles placed with a mirrored (negative-determinant) axis set. Godot reverses
        // culling per instance, not per MultiMesh member, so these draw from a second MultiMesh
        // whose instance is mirrored by kMirror and whose members are kMirror * their placement.
        godot::PackedFloat32Array mirrorBuffer;
        std::uint32_t mirrorCapacity = 0;
        std::uint32_t mirrorCount = 0;
        OwnedRenderingRid mirrorMultiMesh;
        OwnedRenderingRid mirrorInstance;
        godot::Ref<godot::ArrayMesh> metaballMesh;
        liberafx::metaball::SurfaceMemory metaballMemory; // #492: what metaballMesh was built from
        std::int64_t metaballBuilds = 0;
        bool metaballMirrored = false; // metaballMesh is kMirror times the surface in the draw space
        // A sprite under a Render Texture target: its entry in the slot registry (#131).
        std::unique_ptr<render_targets::Handle> renderTarget;
        // A model, metaball or Engine Material sprite under a Render Texture target: its layer (#132).
        std::unique_ptr<render_targets::LayerHandle> layer;
        // #171 a decal renderer's decals and their instances (instances last: freed first), the first activeCount
        // shown; the textures and tint its Engine Material gives every decal.
        std::vector<OwnedRenderingRid> decals;
        std::vector<OwnedRenderingRid> decalInstances;
        std::vector<godot::Vector3> decalSizes; // what each decal has (decal_box::place)
        godot::Ref<godot::Texture2D> decalAlbedo, decalNormal, decalEmission;
        godot::Color decalTint{1, 1, 1, 1};
        std::uint64_t decalKey = 0; // #249 the decal set's LOD key (lod_views::nextDrawKey)
        std::uint64_t decalsCounted = 0; // #546 decal_limit::isTurn
        // #150 a Light Renderer's lights.
        std::unique_ptr<liberafx::draw::LightCard> lights;
        std::shared_ptr<fake_lights::Set> fakeLights; // a card of Fake Lights: its share of the picture pass
        EngineLights engineLights;
        std::uint64_t lightKey = 0; // the LOD key of these and of a project's renderer
        project_renderers::CardOwner project; // #302
        // #151 fix 2b: a sprite drawn through the GPU sprite chain (instances written on the GPU), null on the CPU path.
        std::shared_ptr<gpu_detail::CpuSpriteGpu> gpuSprites;
        // #265: this draw's member of its shared world's batch while it batches (released with the renderable).
        std::shared_ptr<cpu_sprite_batches::Member> batchMember;
        // #300: what each instance gives its material; null when the material does not include parameters.gdshaderinc.
        std::unique_ptr<material_parameters::Values> parameters;
        bool materialShared = false; // the sprite's material is every effect's: nothing is set on it
        bool materialWaits = false;  // #617: the quad gets the sprite's material when it draws itself (drawsItself)
        double vertexReach = 0; // #375: the CPU path's longest World Offset, host units
        std::vector<std::uint32_t> mirroredParticles; // a CPU model's, whose values come after the plain ones
        // #285: the MultiMesh's RenderingDevice buffer the slot pass reads, fetched again when the MultiMesh grows.
        godot::RID gpuTargetBuffer;
        std::uint32_t gpuTargetCapacity = 0;
        // #249 (quality-lod.md §8.2.8): while cameras see different LOD Fades, the render data of groups 1.. (group 0
        // is this one), each shown to its group's cameras only; fadeKey: a group's copy keeps its draw's LOD key.
        std::vector<std::unique_ptr<CpuParticleRenderInstance>> viewVariants;
        std::uint64_t fadeKey = 0;
        bool skipped = false; // this frame built nothing (off or unseen)
        std::uint32_t cameraMask = 0; // #303 split per camera: the layer bit of the camera it is built for, else 0
        bool cameraSplit = false; // #285 split per camera: this instance shows to group 0's camera only

        // Godot holds 19 descriptors for the material of a Procedural Material's sprite from the moment when something draws with it, so
        // a draw that a batch draws from its first frame on never gives its quad the material.
        void drawsItself()
        {
            if (!materialWaits) return;
            quad->set_material(drawMaterial);
            materialWaits = false;
        }
    };
    // #249: the key LOD and LOD Fade use for a CPU draw (its instance, or a group copy's draw).
    static auto materialReadsLodFade(const CpuParticleDraw& draw, const CpuParticleRenderInstance& renderable) -> bool; // #285
    static auto lodKey(const CpuParticleRenderInstance& renderable) -> std::uint64_t
    {
        return renderable.fadeKey != 0 ? renderable.fadeKey : static_cast<std::uint64_t>(renderable.instance.get().get_id());
    }
    // The mirror of a model batch's second MultiMesh: x -> -x (its own inverse).
    static inline const godot::Transform3D kMirror{godot::Basis(-1, 0, 0, 0, 1, 0, 0, 0, 1), godot::Vector3{}};
    struct TemplateDraws final {
        std::array<std::uint8_t, 16> containerId{};
        std::vector<Draw> draws;
        std::vector<CpuParticleDraw> cpuParticles;
    };
public:
    // What is read of the CPU draws of an effect before it plays. Nothing changes it afterwards, so the plays of an effect share one.
    struct Draws final {
        godot::PackedStringArray unmerged; // #300: of all scopes
        std::vector<Draw> root;
        std::vector<CpuParticleDraw> rootCpuParticles;
        std::vector<TemplateDraws> templates;
        godot::String rootRenderView = "Game";
    };
private:
    struct VisualScope final {
        VisualScope() = default;
        VisualScope(const VisualScope&) = delete;
        auto operator=(const VisualScope&) -> VisualScope& = delete;
        VisualScope(VisualScope&&) noexcept = default;
        auto operator=(VisualScope&&) noexcept -> VisualScope& = default;

        std::array<std::uint8_t, 16> containerId{};
        std::uint64_t instanceId = 0;
        double startTime = 0;
        godot::Node3D* node = nullptr;
        std::vector<RenderInstance> renderables;
        std::vector<CpuParticleRenderInstance> cpuRenderables;
        ribbon_adapter::HistoryScope ribbonHistory;
        double lastRibbonTime = 0;
        bool hasRibbonTime = false;
        bool ribbonHidden = false;
        bool visibleBeforeRibbonFailure = true;
    };

    PackageGpuRenderer* gpu_ = nullptr;
    std::uint64_t stillPicture_ = 0; // #515: ScopePause::picture of the scope that is updated now
    std::unique_ptr<ProceduralPackageRenderer> procedural_;
    PackageRenderRenderer(const MeshBindings& meshBindings,
                          const TextureBindings& textureBindings);

    static auto showsFluid(const Draw& draw) -> bool; // a texture that a fluid of the effect makes
    static auto showsFluid(const CpuParticleDraw& draw) -> bool;
    // #139: a scope's render configuration (0: the effect, 1 + i: templates[i]) as Core describes it (LiberaFxGodotRenderConfig.cpp): its
    // Ribbon renderers, CPU particle renderers and Render View, with Godot's resources resolved.
    static auto readDraws(const host::EffectPlan& plan, std::size_t scope, std::uint32_t featureLevel,
                          const MeshBindings& meshBindings,
                          const TextureBindings& textureBindings,
                          const MaterialBindings& materialBindings,
                          std::vector<Draw>& out,
                          std::vector<CpuParticleDraw>& cpuParticles,
                          const std::vector<GeneratedGpuDrawTexture>* generated,
                          godot::String& renderView, godot::PackedStringArray& unmerged, godot::String& error) -> Result;
    static auto readRibbon(const draw::Draw& described, const godot::String& view,
        const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
        const std::vector<GeneratedGpuDrawTexture>* generated, Draw& draw) -> Result;
    static auto readModel(const draw::Model& model, const draw::Id& nodeId, const MeshBindings& meshBindings,
        const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
        const std::vector<GeneratedGpuDrawTexture>* generated, Draw& draw) -> Result;
    // The materials of a model without its mesh asset (#380): surfaces is the number of its slots, mesh the bound asset
    // whose own materials serve the slots without one, or null for a Procedural Model.
    static auto readModelMaterials(const draw::Model& model, std::int32_t surfaces, const godot::Ref<godot::Mesh>& mesh,
        const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
        const std::vector<GeneratedGpuDrawTexture>* generated, Draw& draw) -> Result;
    static auto hasConstantMaterials(const Draw& draw) -> bool;
    static auto modelKey(const godot::Ref<godot::Mesh>& mesh, const Draw& draw, int priority) -> godot::Array;
    // The draw's materials by slot with their textures: a copy (also in out.shaderMaterials) where the draw sets a parameter.
    static auto prepareMaterials(const Draw& draw, RenderInstance& out,
        std::map<std::int32_t, godot::Ref<godot::Material>>& prepared) -> Result;
    static auto applyMaterials(godot::Ref<godot::Mesh>& mesh, const Draw& draw,
                               RenderInstance& out) -> Result;
    // The constant parameters and the generated textures of this scope, on the copies prepareMaterials made.
    auto setMaterialValues(const Draw& draw, const RenderInstance& materials, const std::array<std::uint8_t, 16>& container,
        std::uint64_t instance) const -> Result;
    auto makeProceduralModelMaterial(const CpuParticleDraw& draw, CpuParticleRenderInstance& out,
        const std::array<std::uint8_t, 16>& container, std::uint64_t instance, const CpuParticleRenderInstance* first) const -> Result;
public:
    // A particle model renderer's model (a GPU Model Renderer's, as Core describes it): its bound mesh,
    // duplicated with its material overrides, authored material parameters and textures. A model without an asset is a
    // Procedural Model's (#380): only material is set.
    static auto prepareModelMesh(const draw::Model& model, const MeshBindings& meshBindings,
        const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
        godot::Ref<godot::Mesh>& mesh, godot::Ref<godot::Material>& material, std::vector<GpuModelInput>& inputs) -> Result;
private:
    static auto readCpuCommon(const draw::Draw& described, CpuParticleDraw& draw) -> Result;
    static auto readCpuModel(const draw::Draw& described, const MeshBindings& meshBindings,
        const TextureBindings& textureBindings, const MaterialBindings& materialBindings,
        const std::vector<GeneratedGpuDrawTexture>* generated, CpuParticleDraw& draw) -> Result;
    static auto readCpuMetaball(const draw::Draw& described, const TextureBindings& textureBindings,
        const MaterialBindings& materialBindings, const std::vector<GeneratedGpuDrawTexture>* generated,
        CpuParticleDraw& draw) -> Result;
    static auto readCpuSprite(const draw::Draw& described, const TextureBindings& textureBindings,
        const MaterialBindings& materialBindings, CpuParticleDraw& draw) -> Result;
    // #302 (Project/LiberaFxGodotProjectDraws.cpp): what the project's code draws.
    static auto readCpuProject(const draw::Draw& described, const TextureBindings& textureBindings,
        const MaterialBindings& materialBindings, CpuParticleDraw& draw) -> Result;
    auto updateCpuProject(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
        CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result;
    static auto missingDraws(const std::vector<CpuParticleDraw>& draws, std::vector<const draw::ProjectRenderer*>* each = nullptr) -> std::uint32_t;
    static auto uuidString(const std::uint8_t* bytes) -> godot::String;
    auto makeRenderable(godot::Node3D& parent, const Draw& draw,
                        RenderInstance& out, const std::array<std::uint8_t, 16>& container = {},
                        std::uint64_t instance = 0) -> Result;
    auto makeCpuRenderable(godot::Node3D& parent, const CpuParticleDraw& draw,
                           CpuParticleRenderInstance& out, const std::array<std::uint8_t, 16>& container = {},
                           std::uint64_t instance = 0, const CpuParticleRenderInstance* first = nullptr) -> Result;
    auto makeCpuModelRenderable(godot::Node3D& parent, const CpuParticleDraw& draw,
                                CpuParticleRenderInstance& out, const std::array<std::uint8_t, 16>& container,
                                std::uint64_t instance, const CpuParticleRenderInstance* first) -> Result;
    auto makeCpuMetaballRenderable(godot::Node3D& parent, const CpuParticleDraw& draw,
                                   CpuParticleRenderInstance& out, const std::array<std::uint8_t, 16>& container,
                                   std::uint64_t instance, const CpuParticleRenderInstance* first) -> Result;
    // One frame of a CPU metaball: Draw Matrix (else the scope), Render View, Render Graph, then the
    // Marching Cubes mesh in that draw space; visibility stays with synchronizeCpuScope.
    auto updateCpuMetaball(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
                           CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result;
    // #171 CPU decals (LiberaFxGodotCpuDecals.cpp): reading, the decal pool, one frame of placement and visibility.
    static auto readCpuDecal(const draw::Draw& described, const TextureBindings& textureBindings,
        const MaterialBindings& materialBindings, const std::vector<GeneratedGpuDrawTexture>* generated,
        CpuParticleDraw& draw) -> Result;
    auto makeCpuDecalRenderable(const CpuParticleDraw& draw, CpuParticleRenderInstance& out) -> Result;
    auto updateCpuDecals(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
        CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result;
    static void showCpuDecals(CpuParticleRenderInstance& renderable, godot::Node3D& scope, bool visible, bool exiting);
    // #150 the Light Renderer (Light/LiberaFxGodotCpuLights.cpp).
    static auto readCpuLight(const draw::Draw& described, CpuParticleDraw& draw) -> Result;
    static auto makeCpuLightRenderable(const CpuParticleDraw& draw, CpuParticleRenderInstance& out) -> Result;
    auto updateCpuLights(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
        CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result;
    static void showCpuLights(CpuParticleRenderInstance& renderable, godot::Node3D& scope, bool visible, bool exiting);
    // renderStats' "cpu_metaballs": one entry per CPU metaball surface of the root and child scopes.
    auto metaballStats() const -> godot::Array;
    // renderStats' "draw_bounds" (bounds.md): per CPU batch, metaball and ribbon of every scope, the custom AABB
    // Godot culls with ("aabb", in the instance's space) and the instance transform ("transform").
    auto drawBoundsStats() const -> godot::Array;
    // The multimesh and its instance for a CPU batch of the given mesh (colors off, custom data on).
    auto makeCpuBatch(godot::Node3D& parent, const godot::Ref<godot::Mesh>& mesh, CpuParticleRenderInstance& out) -> Result;
public:
    // A sprite's Engine Material for a GPU Sprite Renderer, from the player's bindings (sprite-materials.md).
    static auto prepareSpriteMaterial(const sprites::MaterialSource& renderer, const TextureBindings& textureBindings,
        const MaterialBindings& materialBindings, sprites::MaterialChoice& choice) -> Result;
private:
    auto makeScope(godot::Node& parent, const std::vector<Draw>& draws,
                   godot::Node3D*& node, std::vector<RenderInstance>& renderables,
                   const std::array<std::uint8_t, 16>& container, std::uint64_t instance) -> Result;
    auto updateScope(SpawnableHost& host, const std::vector<Draw>& draws,
                     std::vector<RenderInstance>& renderables,
                     const VisualScope* child, double localTime,
                     ribbon_adapter::HistoryScope& ribbonHistory,
                     bool& ribbonHidden, bool& visibleBeforeRibbonFailure) -> Result;
    // One CPU particle draw's frame (not decals or metaballs) into one set of render data (#249: one group's).
    // #249: one group's decal set (renderable) from source's Render Graph outputs; groupMask: its cameras (0 = group 0).
    auto placeCpuDecals(SpawnableHost& host, const CpuParticleDraw& draw,
                        CpuParticleRenderInstance& renderable, godot::Node3D& node, const draw_order::Placement& placement,
                        const godot::Transform3D& evalInverse, std::size_t count, std::size_t stride) -> Result;
    auto updateCpuParticleDraw(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
                               CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result;
    auto updateCpuParticles(SpawnableHost& host, const SpawnableScope& scope,
        const std::vector<CpuParticleDraw>& draws,
        std::vector<CpuParticleRenderInstance>& renderables, godot::Node3D& node) -> Result;
    // cpuArray: the CPU path's member array too (the GPU model route writes the mirrored MultiMesh on the GPU).
    static auto reserveMirror(CpuParticleRenderInstance& renderable, godot::Node3D& node, bool cpuArray = true) -> Result;
    // #151 fix 2b (LiberaFxGodotCpuSpritesGpu.cpp): whether this frame's sprite (#285 stage 2: or model) draws through
    // the GPU chain, and that draw from the particles read for it (view, projection and context as the CPU evaluator
    // gets them). modelRows: a model's host mesh axes in effect space (CpuSpriteGpuFrame::modelRows).
    static auto cpuSpriteOnGpu(const CpuParticleDraw& draw, const CpuParticleRenderInstance& renderable) -> bool;
    auto updateCpuSpriteOnGpu(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable,
        std::size_t sourceCount, const double view[16], const std::array<double, 4>& projection, const double context[16],
        const godot::Transform3D& effectToInstance, godot::Node3D& node, const std::array<float, 12>* modelRows = nullptr) -> Result;
    // #300: a CPU path draw's parameter values from this frame's Render Graph rows, into the shared texture.
    static void writeMaterialParameters(const CoordinateBasis& basis, const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable,
        std::size_t sourceCount, std::size_t parts);
    // #265 (LiberaFxGodotCpuSpriteBatches.h): whether this GPU-chain sprite joins its shared world's batch this frame: a
    // shared world is collecting, and Core says that it may (CpuParticleDraw::mayShareBatch).
    auto batchesCpuSprite(const CpuParticleDraw& draw, const CpuParticleRenderInstance& renderable) const -> bool;
    // Whether a batch draws it this frame: it batches and its key had company at the last flush (a member alone in its
    // key, or new, draws itself and only enrols, Member::alone).
    auto batchDrawsCpuSprite(const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable) const -> bool;
    void describeBatchMember(const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable) const;
    // Fills and submits the draw's member; alone: it draws itself this frame (only enrolled), else the batch draws it.
    auto submitCpuSpriteBatchMember(SpawnableHost& host, const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable,
        std::size_t sourceCount, const godot::Transform3D& effectToInstance, double reachEstimate,
        std::shared_ptr<gpu_detail::CpuSpriteGpuFrame> frame, bool alone) -> Result;
    const std::vector<CpuParticleRenderInstance>* scopeCpuRenderables_ = nullptr; // #499: the scope being updated
    godot::Vector3 spriteCamera_; // the camera that the scope is evaluated for (host)
#ifdef LIBERAFX_GODOT_TEST_HOOKS
public:
    // #151 fix 2b: draws the first root CPU sprite that can use the GPU sprite chain once on the CPU path and once on
    // the GPU path (same particles) and compares the instances and channels (LiberaFxGodotCpuSpritesGpu.cpp).
    // model: a CPU model draw on the GPU route (#285 stage 2) instead of a sprite.
    auto testCpuSpriteParity(SpawnableHost& host, godot::Dictionary& out, bool model = false) -> Result;
    auto testProcedural() const -> const ProceduralPackageRenderer* { return procedural_.get(); }
private:
#endif
    // A Procedural Material sprite's particle values (and custom extras) into its material's textures.
    static void uploadCpuSpriteMaterialValues(const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable,
        std::size_t sourceCount, std::size_t count, std::size_t extraCount, std::size_t extraWidth, std::size_t extraHeight);
    // #131: a CPU or Direct Draw sprite under a Render Texture target submits this frame's quads (the batch's
    // buffer, channels and material) to its slot (LiberaFxGodotCpuRenderTargets.cpp).
    static void submitCpuRenderTarget(const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable, godot::Node3D& node,
        std::size_t sourceCount, std::size_t count, std::size_t extraCount, std::uint32_t extraWidth);
    // #285 stage 1: a CPU sprite on the GPU sprite chain under a Render Texture target: the slot pass reads the
    // instances the chain wrote (its MultiMesh buffer, host rows relative to the anchor) and its channel buffer.
    void submitCpuRenderTargetGpu(const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable, godot::Node3D& node,
        std::size_t sourceCount, std::size_t count, std::size_t extraCount, std::uint32_t extraWidth);
    // The custom AABB of each MultiMesh of the batch (bounds.md): measured, or the package box, at `instance`.
    auto updateCpuBounds(CpuParticleRenderInstance& renderable, const godot::Transform3D& instance) const -> bool;
    static void updateInstance(const OwnedRenderingRid& instance, godot::Node3D& scope,
                              const godot::Transform3D& localTransform, bool visible = true,
                              bool exiting = false);
    auto currentRibbonCamera() const -> godot::Camera3D*;
public:
    // #128: the root scope's Render View (the post process values go to the camera that draws it).
    auto rootRenderView() const -> const godot::String& { return draws_->rootRenderView; }
private:
    void synchronizeScope(godot::Node3D& scope, std::vector<RenderInstance>& renderables,
                          bool enabled, bool exiting = false);
    void synchronizeCpuScope(godot::Node3D& scope,
        std::vector<CpuParticleRenderInstance>& renderables, bool enabled, bool exiting);
    auto updateInput(SpawnableHost& host, const Input& input, const VisualScope* child,
                     std::array<double, 4>& values) const -> Result;
    // A CPU model renderer's Material pin inputs wired to graph values, read for this scope every update.
    static auto updateCpuModelInputs(SpawnableHost& host, const SpawnableScope& scope,
        const CpuParticleDraw& draw, CpuParticleRenderInstance& renderable) -> Result;
    auto findTemplate(const std::uint8_t containerId[16]) const -> const TemplateDraws*;
    auto findChild(const std::uint8_t containerId[16], std::uint64_t instanceId)
        -> std::vector<VisualScope>::iterator;
    void removeChild(std::vector<VisualScope>::iterator child);
    void clear() noexcept;

    MeshBindings meshBindings_;
    TextureBindings textureBindings_;
    std::shared_ptr<const Draws> draws_; // create sets it
    LiberaRenderScopeNode* root_ = nullptr;
    godot::Transform3D coordinateFrame_;
    std::vector<RenderInstance> rootRenderables_;
    std::vector<CpuParticleRenderInstance> rootCpuRenderables_;
    std::vector<VisualScope> children_;
    ribbon_adapter::HistoryScope rootRibbonHistory_;
    double rootLastRibbonTime_ = 0;
    bool rootHasRibbonTime_ = false;
    bool rootRibbonHidden_ = false;
    bool rootVisibleBeforeRibbonFailure_ = true;
    bool ownerVisible_ = true;
    // The sort point of every draw (sort-order.md): the owner's position, refreshed before each update.
    godot::Vector3 sortAnchor_;
    // #262: the anchor of the scope being updated (sortAnchor_ for the root, the instance's Instance Matrix position
    // for a Spawnable instance): placeEffectDraw and scope ribbons place their draws there.
    godot::Vector3 drawAnchor_;
    // #144 stage 5: the host's instance origin O (effect coordinates), refreshed before each update; every effect-space
    // value is relative to it. The root scope's frame is EffectToHost x Translate(O).
    std::array<double, 3> effectOrigin_{};
    // An effect-space draw transform (relative to O) as the host-world transform (bounds, visibility) and its placement
    // at the sort anchor, both computed in double through effectOrigin_.
    auto placeEffectDraw(const CoordinateBasis& coordinates, const godot::Transform3D& effectDraw,
        godot::Transform3D& world, draw_order::Placement& placement) const -> Result;
    // The scope owner's frame for package bounds (bounds.md), refreshed with the sort anchor.
    CoordinateBasis coordinates_ = CoordinateBasis::godot();
    bounds::Owner owner_;
    // #135 visibility skip (LiberaFxGodotDrawVisibility.h).
    visibility::Tracker visibility_;
    bool skipUnseen_ = true;
    // lodOff: #236, no camera draws it at its quality tier and LOD band this frame.
    auto buildCpuDraw(const SpawnableScope& scope, const CpuParticleDraw& draw,
        const CpuParticleRenderInstance& renderable, bool lodOff = false) -> bool;
    // #236 (quality-lod.md §8.1.5): no camera's band draws the CPU draw this frame (its anchor: where it was placed).
    auto cpuDrawOff(const SpawnableHost& host, const CpuParticleDraw& draw, const CpuParticleRenderInstance& renderable) const -> bool;
    std::uint64_t cpuBufferUploads_ = 0;
    std::uint64_t cpuActiveRecords_ = 0;
    std::uint64_t cpuRecordsTransferred_ = 0;
    std::uint64_t cpuBytesTransferred_ = 0;
    std::uint64_t cpuSpriteGpuDraws_ = 0; // #151 fix 2b: sprite draws built on the GPU
    std::uint64_t cpuModelGpuDraws_ = 0;  // #285 stage 2: model draws built on the GPU (the MultiMesh route)
};

}
