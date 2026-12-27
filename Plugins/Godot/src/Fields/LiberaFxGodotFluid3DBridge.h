// Fluid3DBridge: Fluid 3D domains' GPU resources on Godot's RenderingDevice (render thread). Core makes the work of a frame as one list
// (docs/design/fluid-lists.md, LbGpuWorkFluids.h), and LiberaFxGodotGpuWork records it. Methods are in LiberaFxGodotFluid3DBridge.cpp.
#pragma once
#include "LiberaFxGodotFluidFieldReadback.h"
#include "LiberaFxGodotGpuFieldReadback.h"
#include "LiberaFxGodotFluid3DEvents.h"
#include "LiberaFxGodotFluid3DLight.h"
#include "LiberaFxGodotFluidPool.h"
#include "LiberaFxGodotRenderTaskQueue.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Fields/LbFluid3D.h"
#include "liberafx/engine/Gpu/LbGpuWorkFluids.h"
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace liberafx::godot_adapter::fluid3d {

// What a fluid keeps between frames for its lists. Render thread.
struct Simulation final {
    liberafx::gpu_work::Fluid3DWork work;
    liberafx::gpu_work::Builder builder;
    gpu_detail::GpuKeptBuffers kept;
    std::vector<godot::RID> given;
    std::vector<liberafx::gpu_work::Fluid3DSpray> sprays;
    gpu_detail::FluidWorldFields worldFields;
};

struct Resources final {
    std::array<godot::RID, liberafx::gpu::kLbFluid3DFieldCount> fields{};
    godot::RID nodes;
    std::shared_ptr<Simulation> simulation = std::make_shared<Simulation>();
    std::uint32_t worldFieldWords = 0; // main thread: of the newest frame
    std::uint64_t frame = 0;           // main thread: fluidGridFrame of the newest step
    // W6-3: the Collect table and its downloads while the volume is a World Field source.
    std::shared_ptr<gpu_detail::GpuFieldReadbackState> readback;
    // Fluid Field (field-kinds.md §7.1): the coarse grid's downloads while a Field collects the tags.
    std::shared_ptr<gpu_detail::FluidFieldReadbackState> fluidField;
    // #123: the pooled grid set holding `fields` (returned to the pool on release).
    liberafx::gpu::FluidGridKey gridKey{};
    bool pooled = false;
    // fluid-3d.md §5.1: the two half4 3D textures the ray march samples (Fields: velocity, density; Heat:
    // temperature, smoke, water), refilled from Published after every step.
    godot::RID volumeFields, volumeHeat;
    // docs/design/fluid-3d-light.md: empty while the fluid is not lit.
    LightGrid light;
    // docs/design/fluid-spray.md: empty while no Point Set reads the water.
    SurfaceEventsList surfaceEvents;
};

class Bridge final : public std::enable_shared_from_this<Bridge> {
public:
    Bridge() { queue_.instantiate(); }

    auto initialize(godot::String& detail) -> Result;
    // collect: the World Field source configuration (no tags: not a source).
    // events: the Point Sets that the water fills.
    auto allocate(const liberafx::gpu::Fluid3DSettings& settings, const gpu_detail::GpuFieldSourceConfig& collect, const std::vector<SurfaceEventsConfig>& events, Resources& output,
        godot::String& detail) -> Result;
    // One frame. delta 0 starts a fluid that has not started, and else only clears the spray of the frame before.
    // domainToEffect: column-major domain metres to effect space.
    void step(const Resources& resources, const liberafx::gpu::Fluid3DSettings& settings, double delta, std::uint32_t seed,
        godot::PackedByteArray worldFields, std::array<float, 16> domainToEffect);
    // #391: the fluid is switched off: its spray and what its readers have goes, and the next step starts it anew.
    void stop(const Resources& resources, const liberafx::gpu::Fluid3DSettings& settings);
    // Fills the light grid of a lit fluid from its volume textures (after dispatch, when they or the light changed).
    void dispatchLight(const Resources& resources, const liberafx::gpu::Fluid3DLightPlan& plan);
    void release(Resources resources);
    // #123: allocates idle pooled grid sets of `key` until `count` exist (main thread; waits).
    auto prewarmGrids(const liberafx::gpu::FluidGridKey& key, std::uint32_t count) -> std::uint32_t;
    void shutdown();
    auto hasError(godot::String& detail) -> bool;
    auto device() const noexcept -> godot::RenderingDevice* { return device_; }
    // Render-thread work in queue order (readbacks for tests and Published copies).
    void enqueue(std::function<void()> task);
    void sync();

private:
    auto initializeOnRenderThread(godot::String& detail) -> Result;
    auto allocateOnRenderThread(const liberafx::gpu::Fluid3DSettings& settings, const gpu_detail::GpuFieldSourceConfig& collect, const std::vector<SurfaceEventsConfig>& events, Resources& resources,
        godot::String& detail) -> Result;
    auto stepOnRenderThread(const Resources& resources, const liberafx::gpu::Fluid3DSettings& settings, double delta, std::uint32_t seed,
        godot::PackedByteArray& worldFields, const std::array<float, 16>& domainToEffect) -> bool;
    auto stopOnRenderThread(const Resources& resources, const liberafx::gpu::Fluid3DSettings& settings) -> bool;
    void releaseOnRenderThread(Resources& resources);
    auto allocateGrid(const liberafx::gpu::FluidGridKey& key, fluid_pool::Grid& grid) -> bool;
    void recordError(const godot::String& detail);

    godot::Ref<detail::GpuRenderTaskQueue> queue_;
    std::mutex errorMutex_;
    godot::String asyncError_;
    godot::RenderingDevice* device_ = nullptr;
    // Of the fluid, of its spray and of the volume textures (Core/Shared/Shaders/Fluid3D...).
    std::array<gpu_detail::GpuWorkPrograms, 3> programs_;
};

// #123: the one initialized bridge (compiled pipelines) all Fluid 3D renderers share; created on first need
// or by LiberaFxFluidPool.prewarm, released at extension uninitialize. Main thread.
auto sharedBridge(std::shared_ptr<Bridge>& out, godot::String& detail) -> Result;
void releaseSharedBridge();
// allocate() reports a grid set refused by the pool cap (fluidMemoryMiB) with this result.
inline constexpr auto kLbDroppedByPool = Result::QueueRejected;

} // namespace liberafx::godot_adapter::fluid3d
