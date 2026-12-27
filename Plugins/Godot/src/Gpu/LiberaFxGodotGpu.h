#pragma once

#include <functional>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "LiberaFxGodotSprites.h"
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/string.hpp>
#ifdef LIBERAFX_GODOT_TEST_HOOKS
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#endif
#include <array>
#include <vector>
#include <memory>
#include <string>

namespace godot { class RenderingDevice; }
#include <unordered_map>

namespace liberafx::godot_adapter {
class ProceduralPackageRenderer;
namespace gpu_detail { struct GpuDrawBoxLog; }

struct GeneratedGpuDrawTexture final {
    std::array<std::uint8_t, 16> nodeId{}, producerNodeId{};
    std::int32_t slot = 0, association = 2, index = -1;
    godot::String name;
    // The producer's fluid output, as Core's payload reader gives it (not a name).
    gpu_payload::GeneratedOutput output = gpu_payload::GeneratedOutput::Color;
    bool mainTexture = false;
};

// A GPU model's Material pin input wired to a graph value: the material slot and parameter it drives
// and the source value's node and lanes, read for each scope every frame.
struct GpuModelInput final {
    std::int32_t slot = 0;
    godot::StringName name;
    godot::Variant::Type type = godot::Variant::VECTOR4;
    std::array<std::uint8_t, 16> source{};
    std::uint8_t component = 0;
    std::uint8_t width = 0;
};

// Main-thread .lfxp GPU controller. Trusted compute and publication run on the
// render thread's global RenderingDevice; delivered shader text is never executed.
class PackageGpuRenderer final {
public:
    // resolveModel turns a GPU Model Renderer's model (as Core describes it) into its mesh with material overrides.
    // inputs receives the model's graph-driven Material pin inputs. A Procedural Model (#380) has no mesh here: material
    // receives the Engine Material of its one surface, if it has one.
    using ModelResolver = std::function<Result(const draw::Model& model, godot::Ref<godot::Mesh>& mesh,
        godot::Ref<godot::Material>& material, std::vector<GpuModelInput>& inputs)>;
    // resolveSpriteMaterial reads a GPU Sprite Renderer's material against the player's bindings
    // (without it only built-in and procedural sprite materials resolve).
    using SpriteMaterialResolver = std::function<Result(const sprites::MaterialSource& renderer, sprites::MaterialChoice& choice)>;
    static auto create(const host::EffectPlan& plan,
        const std::unordered_map<std::string, godot::Ref<godot::Texture2D>>& textureBindings,
        std::unique_ptr<PackageGpuRenderer>& out, godot::String& error, const ModelResolver& resolveModel = {},
        const SpriteMaterialResolver& resolveSpriteMaterial = {}, const std::string& effectName = {}) -> Result;
    // #304: makes the compute programs (shared by every player) that create() of this package will need, without its
    // buffers, so its first play does not compile. Main thread; nothing happens without a RenderingDevice or GPU particles.
    static void prewarmPrograms(const host::EffectPlan& plan,
        const std::unordered_map<std::string, godot::Ref<godot::Texture2D>>& textureBindings);
    ~PackageGpuRenderer();
    PackageGpuRenderer(const PackageGpuRenderer&) = delete;
    auto operator=(const PackageGpuRenderer&) -> PackageGpuRenderer& = delete;

    // The Compatibility renderer, or a run without a picture (#390): GPU particles and fluids cannot run, and the effect plays
    // without them. Compatibility warns that they are not shown; a run without a picture, that what they give back stays empty.
    static auto withoutRenderingDevice() -> bool;
    // create() left the GPU particles and fluids out: this renderer is empty, and so are the CPU draws that show a fluid.
    auto leftOut() const noexcept -> bool;

    // create() succeeds without a renderer when the package has no GPU payload.
    auto attach(godot::Node& owner, godot::String& error) -> Result;
    auto handleEvent(const SpawnableHostEvent& event, godot::String& error) -> Result;
    // #147: fixedStep >= 0 is the step of a fixed-step effect's last advance this call simulates (the player calls
    // advance once per step, with SpawnableHost::fixedStepTime and that step's delta); its inputs are the values Core
    // recorded after that step. -1: one simulation for the frame, with the current values.
    auto advance(SpawnableHost& host, double elapsed, double delta, godot::String& error,
        double spawnPerSecond = 100.0, int fixedStep = -1) -> Result;
    // #147: the frame's GPU simulation after host.advance: once per fixed step of that advance (each at the step's
    // time with the step's inputs; nothing simulates on a frame without a step), else once with effectDelta. The game
    // player and the execution debugger both call it, so they step alike.
    auto advanceFrame(SpawnableHost& host, double effectTime, double effectDelta, godot::String& error,
        double spawnPerSecond = 100.0) -> Result;
    auto emitterCount() const noexcept -> std::size_t;
    // #300: materials that show none of the parameters their draws pass.
    auto unreadParameters() const -> const godot::PackedStringArray&;
    // #386: GPU Model draws that run every slot's vertices because their mesh has LODs.
    auto lodModelsDrawingCapacity() const -> std::int64_t;
    // #326: the project's node packs whose shader functions the effect runs.
    auto nodePacks() const -> const std::vector<gpu_payload::NodePackUse>&;
    // #109: the live quality tier (0 Low .. 4 Cinematic, -1 = not provided, read as High) that
    // Scalability and Quality Tier read in GPU programs from the next advance on.
    void setQualityTier(int tier) noexcept;
    // #290: what Finish State reads in GPU Render Graphs (Spawn and Update read it from their effect value rows).
    void setFinish(const EffectFinishState& finish) noexcept;
    // #213, #416: every program's seed (EmitterSeed) comes from this host (SpawnableHost::systemSeed): the root's now, a spawned
    // instance's with its event. The host outlives the renderer's events. Without one: 0, and the event's seed.
    void useSeeds(const SpawnableHost& host) noexcept;
    // #135 (LiberaFxGodotGpuVisibility.cpp): skip the Render Graph and instance writes of emitters whose bounds are
    // outside the camera frustum (false = always build); per-draw state and totals for debuggers and tests.
    void setSkipUnseenDraws(bool skip) noexcept;
    auto drawVisibility() const -> godot::Array;
    void drawVisibilityTotals(std::int64_t& built, std::int64_t& skipped, std::int64_t& skipping) const;
    // #128 (LiberaFxGodotGpuStatistics.cpp): GPU particle slots and buffer bytes of the live emitters and fluids
    // (added to capacity and bytes) and every fluid the pool cap dropped (added to fluidDrops).
    // spawnDrops: the children of GPU Event Points that had no room (#399), read back 2-3 frames late.
    void costs(std::uint64_t& capacity, std::uint64_t& bytes, std::uint64_t& fluidDrops, std::uint64_t& spawnDrops) const noexcept;
    // #413 (LiberaFxGodotGpuDrawBox.h): for an editor's preview only: measures from the next advance on where the sprites,
    // models and ribbons are drawn, into log; null: no longer.
    void measureDrawBoxes(const std::shared_ptr<gpu_detail::GpuDrawBoxLog>& log);
    auto bindProceduralMaterials(ProceduralPackageRenderer& procedural) -> Result;
    // #131, main thread after advance: every GPU sprite renderer under a Render Texture target submits its instance
    // buffers and material to its slot (LiberaFxGodotGpuRenderTargets.cpp); hidden or stopped ones draw nothing.
    void submitRenderTargets();
    auto drawBindings(const std::array<std::uint8_t, 16>& container) const
        -> const std::vector<GeneratedGpuDrawTexture>&;
    auto outputTexture(const std::array<std::uint8_t, 16>& producer,
        const std::array<std::uint8_t, 16>& container, std::uint64_t instance,
        gpu_payload::GeneratedOutput output) const -> godot::Ref<godot::Texture2D>;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    auto testReadParticleState(std::size_t emitterIndex, godot::Dictionary& fields, godot::String& error) -> Result;
    // GPU topology readback (#82 W8-4): counters, the first points and the published image's counters.
    auto testReadTopology(std::size_t emitterIndex, std::size_t topologyIndex, godot::Dictionary& fields,
        godot::String& error) -> Result;
    // GPU metaball readback: draw_vertices (DrawArgs[0]), published (the image's count texel),
    // max_vertices, bounds (16 words) and the first published vertices (positions, PackedFloat32Array).
    auto testReadMetaball(std::size_t emitterIndex, godot::Dictionary& fields, godot::String& error) -> Result;
    // GPU Point Set sources (#140): per publish of the emitter, a fresh snapshot of its source and the Core reference
    // (gpu_point_set::publishParticles / publishTopology) of the very buffers it read, plus the readback counters.
    auto testReadPointSets(std::size_t emitterIndex, godot::Dictionary& fields, godot::String& error) -> Result;
    // #175 GPU decals of the emitter: active, queued, received and the active Decal nodes' global positions and sizes
    // (the box edges' lengths: X, Y = projection depth, Z).
    auto testReadDecals(std::size_t emitterIndex, godot::Dictionary& fields, godot::String& error) -> Result;
    // Private opaque offscreen scene. Returns CPU copies/statistics only, NEVER
    // native RIDs, nodes, materials or texture wrappers. Not authored playback.
    auto testSelectedSpatial(std::uint32_t operation, godot::Dictionary& fields, godot::String& error) -> Result;
    auto testReadFluidFields(godot::Dictionary& fields, godot::String& error) -> Result;
    auto testReadFluid3D(godot::Dictionary& fields, godot::String& error) -> Result;
    // Fluid Field sources (field-kinds.md §7.1): kind, tag, grids received, newest fastest cell.
    void testFluidFields(godot::Array& out) const;
    void testFluidTimes(godot::Array& out) const;
    // GPU particles that Fields read (#549): grids received by a Particle Field, points received by World Fields.
    void testParticleFields(godot::Array& out) const;
    auto testDisableFluidSourceAndZeroForces(godot::String& error) -> Result;
    auto testSetFluidPressureIterations(std::uint32_t iterations, godot::String& error) -> Result;
    auto testSetFluidDrawMatrix(const godot::PackedFloat64Array& values,
        godot::String& error) -> Result;
#endif

private:
    struct Impl;
    // advance after the simulation's compute list (render thread): topologies, links, readbacks, then the presentation.
    // #278 prototype B runs it after the world's pools (LiberaFxGodotGpuWorldBatch.h).
    auto finishAdvanceOnRenderThread(double elapsed,
        const std::function<Result(godot::RenderingDevice&, godot::String&)>& present, godot::String& error) -> Result;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    struct SpatialVerification;
    struct SpatialControl;
    std::shared_ptr<SpatialControl> spatialControl_;
#endif
    explicit PackageGpuRenderer(std::shared_ptr<Impl> impl) noexcept;
    std::shared_ptr<Impl> impl_;
};

}
