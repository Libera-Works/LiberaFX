// FluidRenderBridge: Fluid 2D domains' GPU resources on Godot's RenderingDevice (render thread). Core makes the work of a frame as one
// list (docs/design/fluid-lists.md, LbGpuWorkFluids.h), and LiberaFxGodotGpuWork records it. Methods are in LiberaFxGodotFluid2DBridge.cpp.
#pragma once
#include "LiberaFxGodotFluid2D.h"
#include "LiberaFxGodotCoordinates.h"
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include "LiberaFluid2DShading.h"
#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Gpu/LbFluidBudget.h"
#include "../Gpu/LiberaFxGodotGpuWork.h"
#include "LiberaFxGodotFluidPool.h"
#include "LiberaFxGodotRenderTaskQueue.h"
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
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
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <utility>

namespace liberafx::godot_adapter {
namespace detail {

using namespace godot;
using liberafx::gpu::Fluid2DField;
using liberafx::gpu::Fluid2DSettings;

constexpr auto kLbFieldCount = 7u;

auto error(String& target, const String& message, Result result = Result::NotReady) -> Result;

// What a fluid keeps between frames for its lists. Render thread.
struct FluidSimulation final {
    liberafx::gpu_work::Fluid2DWork work;
    std::atomic<bool> heldBack{false}; // #622: it waited for room on the graphics card; the main thread takes it for Core
    liberafx::gpu_work::Builder builder;
    gpu_detail::GpuKeptBuffers kept;
    std::vector<RID> given;
    gpu_detail::FluidWorldFields worldFields;
};

struct FluidResources final {
    std::array<RID, kLbFieldCount> fields{};
    RID output;
    RID fieldOutput;
    RID colorOutput;
    RID sourceMap; // the texture of a Flow Map (model 4); a texture of the RenderingServer, not ours
    std::shared_ptr<FluidSimulation> simulation = std::make_shared<FluidSimulation>();
    std::uint32_t worldFieldWords = 0; // main thread: of the newest frame
    std::uint64_t frame = 0;           // main thread: fluidGridFrame of the newest step
    std::uint64_t picture = 0;         // main thread: fluidPicture of it
    std::shared_ptr<gpu_detail::FluidField> fluidField; // field-kinds.md §7.1; null: it has no tags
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

    // The fluid as it begins, with its textures.
    auto allocate(const Fluid2DSettings& settings, FluidResources& output, String& error, const RID& sourceMap = {}) -> Result;


#ifdef LIBERAFX_GODOT_TEST_HOOKS
    auto testReadFields(const FluidResources& resources, std::uint64_t fieldBytes,
        std::array<PackedByteArray, kLbFieldCount>& output, String& detail) -> Result;
#endif

    // worldFields: this frame's packed World Field words (empty when the fluid has none);
    // domainToEffect: column-major domain metres (centred) to effect space.
    void step(const FluidResources& resources, const Fluid2DSettings& settings, double delta, PackedByteArray worldFields = {},
        std::array<double, 16> domainToEffect = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1})
    {
        enqueue([this, resources, settings, delta, worldFields, domainToEffect]() mutable {
            if (!device_) return;
            const auto paced = liberafx::gpu_work::paceFluid(resources.simulation->work, settings, delta, resources.picture);
            if (paced.held) resources.simulation->heldBack = true;
            if (paced.held && paced.delta == 0) return; // it waits. A Flow Map is also made while the effect is paused
            if (!stepOnRenderThread(resources, settings, paced.delta, worldFields, domainToEffect))
                recordError("Godot could not record the step of a Fluid2D");
        });
    }

    // #391: the fluid is switched off: back to the state it has before its first step, for when it is on again.
    void restart(const FluidResources& resources, const Fluid2DSettings& settings)
    {
        enqueue([this, resources, settings]() { restartOnRenderThread(resources, settings); });
    }

    auto release(FluidResources resources, String& error) -> Result;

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

    auto allocateOnRenderThread(const Fluid2DSettings& settings, FluidResources& resources, String& detail) -> Result;

    void restartOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings);

    auto stepOnRenderThread(const FluidResources& resources, const Fluid2DSettings& settings, double delta,
        PackedByteArray& worldFields, const std::array<double, 16>& domainToEffect) -> bool;

    void releaseOnRenderThread(FluidResources& resources);

    auto allocateGrid(const liberafx::gpu::FluidGridKey& key, fluid_pool::Grid& grid) -> bool;

    void releasePipelineResources();

    Ref<GpuRenderTaskQueue> queue_;
    std::mutex errorMutex_;
    String asyncError_;
    RenderingDevice* device_ = nullptr; // The renderer owns the global device.
    gpu_detail::GpuWorkPrograms programs_;
    RID sampler_;
};

// #123: the one initialized bridge (compiled pipelines) all Fluid 2D renderers share; created on first need
// or by LiberaFxFluidPool.prewarm, released at extension uninitialize. Main thread.
auto sharedFluid2DBridge(Ref<FluidRenderBridge>& out, String& detail) -> Result;
void releaseSharedFluid2DBridge();
// allocate() reports a grid set refused by the pool cap (fluidMemoryMiB) with this result.
inline constexpr auto kLbFluid2DDroppedByPool = Result::QueueRejected;

} // namespace detail
} // namespace liberafx::godot_adapter
