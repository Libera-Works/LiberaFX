// Fluid3DBridge: Fluid 3D domains' GPU resources and passes on Godot's RenderingDevice (render
// thread), from the shader SDK module fluid-3d (LiberaFluid3DShaderSource.h) and the shared plan of
// liberafx/engine/Fields/LbFluid3D.h (docs/design/fluid-3d.md). Methods are in LiberaFxGodotFluid3DBridge.cpp.
#pragma once
#include "LiberaFxGodotFluidFieldReadback.h"
#include "LiberaFxGodotGpuFieldReadback.h"
#include "LiberaFxGodotFluid3DEvents.h"
#include "LiberaFxGodotFluid3DLight.h"
#include "LiberaFxGodotFluidPool.h"
#include "LiberaFxGodotRenderTaskQueue.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Fields/LbFluid3D.h"
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>

namespace liberafx::godot_adapter::fluid3d {

inline constexpr auto kLbKernelCount = 17u; // Fluid3DPass order: ..., Output, Collect, FieldGrid, FieldGridGpu, the four of water.
inline constexpr auto kLbCollectKernel = 10u;
inline constexpr auto kLbFieldGridKernel = 11u;
// Module constants (LbFluid3D.h Fluid3DConstants), then SlotCount, Cell, Threshold, WorldFieldWordCount (std140).
inline constexpr auto kLbUniformBytes = sizeof(liberafx::gpu::Fluid3DConstants) + 16u;

struct Resources final {
    std::array<godot::RID, liberafx::gpu::kLbFluid3DFieldCount> fields{};
    godot::RID nodes;
    godot::RID uniforms;
    // Pushing Fields (world-layers.md §4.6, #191): the packed World Fields, worldFieldCapacity words. None (the
    // stand-in) until the first frame that has words; reserveWorldFields makes it that size and grows it
    // geometrically, rebuilding every set. worldFieldWords: the newest frame's word count (main thread).
    godot::RID worldFields;
    std::uint32_t worldFieldCapacity = 0;
    std::uint32_t worldFieldWords = 0;
    std::uint64_t frame = 0; // the frame of the newest dispatch (gpu_detail::fluidGridFrame, main thread)
    // One uniform set per (read0, read1, write0, write1) of the plan and the start passes.
    std::map<std::tuple<int, int, int, int>, godot::RID> sets;
    std::shared_ptr<double> time = std::make_shared<double>(0);
    // W6-3: the Collect table and its downloads while the volume is a World Field source.
    std::shared_ptr<gpu_detail::GpuFieldReadbackState> readback;
    // Fluid Field (field-kinds.md §7.1): the coarse grid's downloads while a Field collects the tags.
    std::shared_ptr<gpu_detail::FluidFieldReadbackState> fluidField;
    std::uint64_t cells = 0;
    bool started = false;
    // #123: the pooled grid set holding `fields` (returned to the pool on release).
    liberafx::gpu::FluidGridKey gridKey{};
    bool pooled = false;
    // fluid-3d.md §5.1: the two half4 3D textures the ray march samples (Fields: velocity, density; Heat:
    // temperature, smoke, water), refilled from Published by the Copy kernel after every dispatch.
    godot::RID volumeFields, volumeHeat, copySet;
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
    auto allocate(const liberafx::gpu::Fluid3DSettings& settings, const liberafx::gpu::Fluid3DPlan& plan,
        const gpu_detail::GpuFieldSourceConfig& collect, const std::vector<SurfaceEventsConfig>& events, Resources& output,
        godot::String& detail) -> Result;
    // frame.substeps == 0 runs only the start passes (first call): water fill and Published.
    // domainToEffect: column-major domain metres to effect space.
    void dispatch(const Resources& resources, const liberafx::gpu::Fluid3DSettings& settings,
        const liberafx::gpu::Fluid3DPlan& plan, const liberafx::gpu::Fluid3DFrame& frame,
        godot::PackedByteArray worldFields, std::array<float, 16> domainToEffect);
    // #391: the fluid is switched off: zeroed grids, and time from 0, for when its start passes run again.
    void restart(const Resources& resources);
    // Fills the light grid of a lit fluid from its volume textures (after dispatch, when they or the light changed).
    void dispatchLight(const Resources& resources, const liberafx::gpu::Fluid3DLightPlan& plan);
    // Writes the records of one Point Set of the water, after the frame's dispatch.
    void dispatchEvents(std::shared_ptr<SurfaceEvents> item, const liberafx::gpu::Fluid3DSettings& settings,
        const liberafx::gpu::Fluid3DEventConstants& constants);
    void release(Resources resources);
    // #191: makes the World Field buffer hold `words` (main thread; waits only when it grows). Growing
    // replaces the buffer and every uniform set; work already queued keeps the old ones until it ran.
    auto reserveWorldFields(Resources& resources, std::uint32_t words, godot::String& detail) -> Result;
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
    auto allocateOnRenderThread(const liberafx::gpu::Fluid3DSettings& settings, const liberafx::gpu::Fluid3DPlan& plan,
        const gpu_detail::GpuFieldSourceConfig& collect, const std::vector<SurfaceEventsConfig>& events, Resources& resources,
        godot::String& detail) -> Result;
    auto uniformSet(Resources& resources, const liberafx::gpu::Fluid3DDispatch& dispatch) -> godot::RID;
    auto createSet(const Resources& resources, const std::tuple<int, int, int, int>& key) -> godot::RID;
    auto growWorldFieldsOnRenderThread(Resources& resources, std::uint32_t words, godot::String& detail) -> Result;
    void dispatchOnRenderThread(Resources resources, const liberafx::gpu::Fluid3DSettings& settings,
        const liberafx::gpu::Fluid3DPlan& plan, const liberafx::gpu::Fluid3DFrame& frame,
        const godot::PackedByteArray& worldFields, const std::array<float, 16>& domainToEffect);
    void releaseOnRenderThread(Resources& resources);
    void clearOnRenderThread(const Resources& resources);
    auto allocateGrid(const liberafx::gpu::FluidGridKey& key, fluid_pool::Grid& grid) -> bool;
    void recordError(const godot::String& detail);

    godot::Ref<detail::GpuRenderTaskQueue> queue_;
    std::mutex errorMutex_;
    godot::String asyncError_;
    godot::RenderingDevice* device_ = nullptr;
    std::array<godot::RID, kLbKernelCount> shaders_{};
    std::array<godot::RID, kLbKernelCount> pipelines_{};
    // fluid-3d-volume-texture Copy: Published -> the volume textures.
    godot::RID copyShader_, copyPipeline_;
    godot::RID dummy_, dummyCells_, dummyWorld_;
};

// #123: the one initialized bridge (compiled pipelines) all Fluid 3D renderers share; created on first need
// or by LiberaFxFluidPool.prewarm, released at extension uninitialize. Main thread.
auto sharedBridge(std::shared_ptr<Bridge>& out, godot::String& detail) -> Result;
void releaseSharedBridge();
// allocate() reports a grid set refused by the pool cap (fluidMemoryMiB) with this result.
inline constexpr auto kLbDroppedByPool = Result::QueueRejected;

} // namespace liberafx::godot_adapter::fluid3d
