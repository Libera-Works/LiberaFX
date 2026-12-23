// LiberaFxFluidPool: the process-wide fluid grid pool, prewarm by package and the script API (#123).
#include "LiberaFxGodotFluidPool.h"
#include "LiberaFxGodotFluid2DBridge.h"
#include "LiberaFxGodotFluid3DBridge.h"
#include "LiberaFxGodotSceneLight.h"
#include "LiberaFxGodotGpuInternal.h"
#include "LiberaFxGodotAssetOverride.h"
#include "liberafx/engine/Package/LbJson.h"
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
    auto* server = RenderingServer::get_singleton();
    auto* device = server ? server->get_rendering_device() : nullptr;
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

// The fluid grid keys of one GPU manifest (fluidPrograms and fluid3DPrograms settings). Prewarm only: entries it
// cannot size are skipped; the scope's reader (Core, liberafx/engine/Gpu/LbGpuPayload.h) rejects them when it loads.
void readKeys(const gpu_detail::Bytes& manifest, std::vector<FluidGridKey>& keys)
{
    auto root = liberafx::json::Value{};
    if (manifest.empty() || !liberafx::json::parse(std::string_view(reinterpret_cast<const char*>(manifest.data()), manifest.size()), root))
    {
        return;
    }
    const auto size = [](const liberafx::json::Value& settings, const char* name, std::uint32_t& out) {
        const auto& value = settings[name];
        if (!value.isNumber() || value.number() < 0 || value.number() > 65536 || value.number() != static_cast<std::uint32_t>(value.number()))
        {
            return false;
        }
        out = static_cast<std::uint32_t>(value.number());
        return true;
    };
    const auto read = [&](const char* field, FluidGridKind kind) {
        for (const auto& entry : root[field].items())
        {
            const auto& settings = entry["settings"];
            auto key = FluidGridKey{kind, 0, 0, 1};
            if (!size(settings, "width", key.width) || !size(settings, "height", key.height) ||
                (kind == FluidGridKind::Fluid3D && !size(settings, "depth", key.depth)))
            {
                continue;
            }
            const auto limit = kind == FluidGridKind::Fluid2D ? 1024u : 256u;
            if (key.width < 8 || key.height < 8 || key.width > limit || key.height > limit ||
                (kind == FluidGridKind::Fluid3D && (key.depth < 8 || key.depth > limit ||
                    liberafx::gpu::fluidGridCells(key) > liberafx::gpu::kLbFluid3DMaximumCells)))
            {
                continue;
            }
            keys.push_back(key);
        }
    };
    read("fluidPrograms", FluidGridKind::Fluid2D);
    read("fluid3DPrograms", FluidGridKind::Fluid3D);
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
    auto package = SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(played.bytes, played.count, package) != Result::Ok)
        return -1;
    auto keys = std::vector<FluidGridKey>{};
    readKeys(package.rootGpuProgramsJson, keys);
    for (const auto& entry : package.templates) readKeys(entry.gpuProgramsJson, keys);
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
