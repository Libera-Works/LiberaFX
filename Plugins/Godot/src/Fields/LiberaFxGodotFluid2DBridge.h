// FluidRenderBridge: one Fluid 2D domain's GPU resources and passes on Godot's RenderingDevice
// (render thread). Methods are in LiberaFxGodotFluid2DBridge.cpp.
#pragma once
#include "LiberaFxGodotFluid2D.h"
#include "LiberaFxGodotCoordinates.h"
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include "LiberaFluid2DShading.h"
#include "liberafx/engine/Fields/LbFluid2D.h"
#include "LiberaFxGodotFluidPool.h"
#include "LiberaFxGodotRenderTaskQueue.h"
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#ifdef LIBERAFX_GODOT_TEST_HOOKS
#include <godot_cpp/variant/packed_float32_array.hpp>
#endif
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <utility>

namespace liberafx::godot_adapter {
namespace detail {

using namespace godot;
using liberafx::gpu::Fluid2DDispatch;
using liberafx::gpu::Fluid2DField;
using liberafx::gpu::Fluid2DFrame;
using liberafx::gpu::Fluid2DPass;
using liberafx::gpu::Fluid2DPlan;
using liberafx::gpu::Fluid2DSettings;
using liberafx::gpu::Fluid2DUniforms;

constexpr auto kLbPassCount = 19u; // Fluid2DPass order, SharpenWater last
// The generated GLSL of the module: resources 0 to 5, the texture of a Flow Map, the constants.
constexpr auto kLbSourceMapBinding = 6, kLbUniformBinding = 7;
constexpr auto kLbFieldCount = 7u;
constexpr auto kLbUniformBytes = sizeof(Fluid2DUniforms);
constexpr auto kLbMaximumActiveFluids = 16u;

auto error(String& target, const String& message, Result result = Result::NotReady) -> Result;

auto passIndex(Fluid2DPass pass) -> std::size_t;

auto fieldIndex(Fluid2DField field) -> int;

auto fieldRid(const std::array<RID, kLbFieldCount>& fields, Fluid2DField field, const RID& dummy) -> RID;

auto storageUniform(std::int32_t binding, const RID& resource) -> Ref<RDUniform>;

auto bufferUniform(std::int32_t binding, const RID& resource) -> Ref<RDUniform>;

auto imageUniform(std::int32_t binding, const RID& resource) -> Ref<RDUniform>;

struct FluidResources final {
    std::array<RID, kLbFieldCount> fields{};
    RID output;
    RID fieldOutput;
    RID colorOutput;
    RID uniforms;
    RID sourceMap; // the texture of a Flow Map (model 4); the renderer owns it (uploadMap)
    std::shared_ptr<std::uint32_t> served = std::make_shared<std::uint32_t>(0); // render thread: its readers whose grid was made
    // Pushing Fields (world-layers.md §4.6, #191): the packed World Fields, worldFieldCapacity words; the
    // empty stand-in (dummy) until a frame has words. reserveWorldFields makes it the first frame's size and
    // grows it geometrically, rebuilding the sets. worldFieldWords: the newest frame's count (main thread).
    RID worldFields;
    std::uint32_t worldFieldCapacity = 0;
    std::uint32_t worldFieldWords = 0;
    std::uint64_t frame = 0; // the frame of the newest dispatch (gpu_detail::fluidGridFrame, main thread)
    std::vector<RID> uniformSets;
    // Fluid Field (field-kinds.md §7.1): the FieldGrid pass's set and the coarse grid's downloads.
    RID fieldGridSet;
    std::shared_ptr<gpu_detail::FluidFieldReadbackState> fluidField;
    std::shared_ptr<double> simulationTime = std::make_shared<double>(0);
    // #123: the pooled grid set holding fields and the three outputs (returned to the pool on release).
    liberafx::gpu::FluidGridKey gridKey{};
    bool pooled = false;
};

class FluidRenderBridge final : public RefCounted {
    GDCLASS(FluidRenderBridge, RefCounted)

public:
    FluidRenderBridge()
    {
        queue_.instantiate();
    }

    static void _bind_methods()
    {
    }

    auto initialize(String& detail) -> Result;

    auto allocate(const Fluid2DSettings& settings, const Fluid2DPlan& plan,
        FluidResources& output, String& error, const RID& sourceMap = {}) -> Result;

    // The texture of Flow Maps, for as many fluids as show it, until releaseMaps (main thread; waits).
    auto uploadMap(const Ref<Texture2D>& texture, RID& output, String& error) -> Result;
    void releaseMaps(std::vector<RID> maps);

#ifdef LIBERAFX_GODOT_TEST_HOOKS
    auto testReadFields(const FluidResources& resources, std::uint64_t fieldBytes,
        std::array<PackedByteArray, kLbFieldCount>& output, String& detail) -> Result;

    auto testRebuildUniformSets(FluidResources& resources, const Fluid2DPlan& plan,
        String& detail) -> Result;

    auto testZeroVelocity(const FluidResources& resources, std::uint64_t fieldBytes,
        String& detail) -> Result;
#endif

    // worldFields: this frame's packed World Field words (empty when the fluid has none);
    // domainToEffect: column-major domain metres (centred) to effect space.
    void dispatch(const FluidResources& resources, const Fluid2DSettings& settings,
        const Fluid2DPlan& plan, const Fluid2DFrame& frame, PackedByteArray worldFields = {},
        std::array<double, 16> domainToEffect = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1})
    {
        enqueue([this, resources, settings, plan, frame, worldFields, domainToEffect]() {
            dispatchOnRenderThread(resources, settings, plan, frame, worldFields, domainToEffect);
        });
    }

    // #391: the fluid is switched off: back to the state it has before its first step, for when it is on again.
    void restart(const FluidResources& resources, const Fluid2DSettings& settings)
    {
        enqueue([this, resources, settings]() { restartOnRenderThread(resources, settings); });
    }

    auto release(FluidResources resources, String& error) -> Result;

    // #191: makes the World Field buffer hold `words` (main thread; waits only when it grows). Growing
    // replaces the buffer and the pass sets; work already queued keeps the old ones until it ran.
    auto reserveWorldFields(FluidResources& resources, const Fluid2DPlan& plan, std::uint32_t words,
        String& error) -> Result;

    // #123: allocates idle pooled grid sets of `key` until `count` exist (main thread; waits).
    auto prewarmGrids(const liberafx::gpu::FluidGridKey& key, std::uint32_t count) -> std::uint32_t;

    void shutdown();

    auto hasError(String& error) -> bool
    {
        std::lock_guard<std::mutex> lock(errorMutex_);
        if (asyncError_.is_empty()) {
            return false;
        }
        error = asyncError_;
        asyncError_ = String{};
        return true;
    }

private:
    using Task = std::function<void()>;

    void enqueue(Task task)
    {
        if (!queue_->enqueue(std::move(task)))
        {
            recordError("Godot RenderingServer is unavailable");
        }
    }

    void recordError(const String& detail)
    {
        std::lock_guard<std::mutex> lock(errorMutex_);
        if (asyncError_.is_empty()) {
            asyncError_ = detail;
        }
    }

    auto initializeOnRenderThread(String& detail) -> Result;

    auto allocateOnRenderThread(const Fluid2DSettings& settings, const Fluid2DPlan& plan,
        FluidResources& resources, String& detail) -> Result;

    void clearOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings);

    // The water of the models that have some, at its level.
    auto fillOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings, String& detail) -> Result;

    void restartOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings);

    void dispatchOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings,
        const Fluid2DPlan& plan, const Fluid2DFrame& frame, const PackedByteArray& worldFields,
        const std::array<double, 16>& domainToEffect);

    void releaseOnRenderThread(FluidResources& resources);

    // The plan's pass sets and the Field grid set, bound to resources' current buffers.
    auto createPassSets(const FluidResources& resources, const Fluid2DPlan& plan, std::vector<RID>& sets,
        RID& fieldGridSet) -> bool;

    auto growWorldFieldsOnRenderThread(FluidResources& resources, const Fluid2DPlan& plan, std::uint32_t words,
        String& detail) -> Result;

    auto allocateGrid(const liberafx::gpu::FluidGridKey& key, fluid_pool::Grid& grid) -> bool;

    void releasePipelineResources();

    Ref<GpuRenderTaskQueue> queue_;
    std::mutex errorMutex_;
    String asyncError_;
    RenderingDevice* device_ = nullptr; // The renderer owns the global device.
    std::array<RID, kLbPassCount> shaders_{};
    std::array<RID, kLbPassCount> pipelines_{};
    RID dummy_;
    RID sampler_;
    RID dummyMap_;
};

// #123: the one initialized bridge (compiled pipelines) all Fluid 2D renderers share; created on first need
// or by LiberaFxFluidPool.prewarm, released at extension uninitialize. Main thread.
auto sharedFluid2DBridge(Ref<FluidRenderBridge>& out, String& detail) -> Result;
void releaseSharedFluid2DBridge();
// allocate() reports a grid set refused by the pool cap (fluidMemoryMiB) with this result.
inline constexpr auto kLbFluid2DDroppedByPool = Result::QueueRejected;

} // namespace detail
} // namespace liberafx::godot_adapter
