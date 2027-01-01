// LiberaFxFluidPool: the process-wide fluid grid pool, prewarm by package and the script API (#123).
#include "LiberaFxGodotFluidPool.h"
#include "LiberaFxGodotRaster.h"
#include "LiberaFxGodotFluid2DBridge.h"
#include "LiberaFxGodotFluid3DBridge.h"
#include "LiberaFxGodotSceneLight.h"
#include "LiberaFxGodotGpuInternal.h"
#include "LiberaFxGodotAssetOverride.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <deque>
#include <mutex>

namespace liberafx::godot_adapter::fluid_pool {
namespace {
using namespace godot;
using liberafx::gpu::FluidGridKey;
using liberafx::gpu::FluidGridKind;

std::mutex& poolMutex()
{
    static std::mutex mutex;
    return mutex;
}

liberafx::gpu::FluidGridPool<Grid>& pool()
{
    static liberafx::gpu::FluidGridPool<Grid> instance;
    return instance;
}

// Render thread: the global device frees the RIDs of a destroyed set.
void destroy(Grid&& grid)
{
    auto* device = raster::device();
    if (!device) return;
    for (const auto& rid : grid.textures) if (rid.is_valid()) device->free_rid(rid);
    for (const auto& rid : grid.buffers) if (rid.is_valid()) device->free_rid(rid);
}

std::mutex& taskMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::deque<std::function<void()>>& tasks()
{
    static std::deque<std::function<void()>> queue;
    return queue;
}

void drainTasks()
{
    for (;;)
    {
        auto task = std::function<void()>{};
        {
            std::lock_guard<std::mutex> lock(taskMutex());
            if (tasks().empty()) return;
            task = std::move(tasks().front());
            tasks().pop_front();
        }
        task();
    }
}

// Main thread: runs `task` on the render thread and waits (the bridges' pattern).
void runOnRenderThread(std::function<void()> task)
{
    auto* server = RenderingServer::get_singleton();
    if (!server)
    {
        task();
        return;
    }
    {
        std::lock_guard<std::mutex> lock(taskMutex());
        tasks().push_back(std::move(task));
    }
    server->call_on_render_thread(callable_mp_static(&drainTasks));
    server->force_sync();
}

// The fluid grids of one scope's GPU block. Prewarm only: a scope that Core refuses has none here; its reader says why when it plays.
void readKeys(const gpu_detail::Bytes& gpu, const gpu_detail::Bytes& renderConfiguration, std::vector<FluidGridKey>& keys)
{
    auto payload = liberafx::gpu_payload::ScopePayload{};
    if (liberafx::gpu_payload::readGpuPayload({gpu.data(), gpu.size(), renderConfiguration.data(), renderConfiguration.size()}, payload) !=
        Result::Ok)
    {
        return;
    }
    for (const auto& fluid : payload.fluids2D) keys.push_back(liberafx::gpu::fluidGridKey(fluid.settings));
    for (const auto& volume : payload.fluids3D) keys.push_back(liberafx::gpu::fluidGridKey(volume.settings));
}
} // namespace

auto acquire(const FluidGridKey& key, Grid& grid, const Allocate& allocate) -> liberafx::gpu::FluidGridAcquire
{
    std::lock_guard<std::mutex> lock(poolMutex());
    return pool().acquire(key, grid, allocate, &destroy);
}

void release(const FluidGridKey& key, Grid grid)
{
    std::lock_guard<std::mutex> lock(poolMutex());
    pool().release(key, std::move(grid), &destroy);
}

void forget(const FluidGridKey& key)
{
    std::lock_guard<std::mutex> lock(poolMutex());
    pool().forget(key);
}

auto prewarm(const FluidGridKey& key, std::uint32_t count, const Allocate& allocate) -> std::uint32_t
{
    std::lock_guard<std::mutex> lock(poolMutex());
    return pool().prewarm(key, count, allocate);
}

auto capacity() -> std::uint64_t
{
    std::lock_guard<std::mutex> lock(poolMutex());
    return pool().capacity();
}

void setCapacity(std::uint64_t bytes)
{
    runOnRenderThread([bytes]() {
        std::lock_guard<std::mutex> lock(poolMutex());
        pool().setCapacity(bytes, &destroy);
    });
}

void trim()
{
    runOnRenderThread([]() {
        std::lock_guard<std::mutex> lock(poolMutex());
        pool().trim(&destroy);
    });
}

auto statistics() -> liberafx::gpu::FluidGridPoolStatistics
{
    std::lock_guard<std::mutex> lock(poolMutex());
    return pool().statistics();
}

void shutdown()
{
    if (RenderingServer::get_singleton()) trim();
    detail::releaseSharedFluid2DBridge();
    fluid3d::releaseSharedBridge();
    fluid3d::releaseSceneLights();
}

void registerClasses()
{
    ClassDB::register_class<LiberaFxFluidPool>();
}

int LiberaFxFluidPool::prewarm(const PackedByteArray& packageBytes, int copies)
{
    if (!Thread::is_main_thread() || copies < 1 || copies > 64) return -1;
    const auto played = playedPackage(packageBytes); // #141: the package the next effect will play
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{};
    if (liberafx::host::processEffectPlans().get(played.bytes, played.count, plan) != Result::Ok)
        return -1;
    const auto& package = plan->package();
    auto keys = std::vector<FluidGridKey>{};
    readKeys(package.rootGpuBlock, package.rootRenderConfiguration, keys);
    for (const auto& entry : package.templates) readKeys(entry.gpuBlock, entry.renderConfiguration, keys);
    // One set per node and copy: equal keys add up.
    auto demand = std::vector<std::pair<FluidGridKey, std::uint32_t>>{};
    for (const auto& key : keys)
    {
        auto found = std::find_if(demand.begin(), demand.end(), [&](const auto& item) { return item.first == key; });
        if (found == demand.end()) demand.emplace_back(key, static_cast<std::uint32_t>(copies));
        else found->second += static_cast<std::uint32_t>(copies);
    }
    auto ready = 0;
    auto detail = String{};
    for (const auto& [key, count] : demand)
    {
        if (key.kind == FluidGridKind::Fluid2D)
        {
            auto bridge = Ref<detail::FluidRenderBridge>{};
            if (detail::sharedFluid2DBridge(bridge, detail) != Result::Ok)
            {
                UtilityFunctions::push_warning("LIBERA FX fluid prewarm: ", detail);
                return -1;
            }
            ready += static_cast<int>(bridge->prewarmGrids(key, count));
        }
        else
        {
            auto bridge = std::shared_ptr<fluid3d::Bridge>{};
            if (fluid3d::sharedBridge(bridge, detail) != Result::Ok)
            {
                UtilityFunctions::push_warning("LIBERA FX fluid prewarm: ", detail);
                return -1;
            }
            ready += static_cast<int>(bridge->prewarmGrids(key, count));
        }
    }
    return ready;
}

void LiberaFxFluidPool::trim_pool()
{
    if (Thread::is_main_thread()) trim();
}

Dictionary LiberaFxFluidPool::statistics_dictionary()
{
    const auto value = statistics();
    auto out = Dictionary{};
    out["allocations"] = static_cast<int64_t>(value.allocations);
    out["reuses"] = static_cast<int64_t>(value.reuses);
    out["drops"] = static_cast<int64_t>(value.drops);
    out["evictions"] = static_cast<int64_t>(value.evictions);
    out["live"] = static_cast<int64_t>(value.live);
    out["idle"] = static_cast<int64_t>(value.idle);
    out["live_bytes"] = static_cast<int64_t>(value.liveBytes);
    out["idle_bytes"] = static_cast<int64_t>(value.idleBytes);
    return out;
}

void LiberaFxFluidPool::set_capacity_mib(int64_t mebibytes)
{
    if (Thread::is_main_thread() && mebibytes >= 0) setCapacity(static_cast<std::uint64_t>(mebibytes) * 1024 * 1024);
}

void LiberaFxFluidPool::_bind_methods()
{
    ClassDB::bind_static_method("LiberaFxFluidPool", D_METHOD("prewarm", "package_bytes", "copies"), &LiberaFxFluidPool::prewarm, 1);
    ClassDB::bind_static_method("LiberaFxFluidPool", D_METHOD("trim"), &LiberaFxFluidPool::trim_pool);
    ClassDB::bind_static_method("LiberaFxFluidPool", D_METHOD("statistics"), &LiberaFxFluidPool::statistics_dictionary);
    ClassDB::bind_static_method("LiberaFxFluidPool", D_METHOD("set_capacity_mib", "mebibytes"), &LiberaFxFluidPool::set_capacity_mib);
}

} // namespace liberafx::godot_adapter::fluid_pool
