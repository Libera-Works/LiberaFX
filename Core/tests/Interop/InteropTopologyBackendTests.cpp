// #88 Topology backend through the C ABI (docs/design/topology-backend.md): a package's CPU particle topologies drawn
// by Ribbon renderers give the same geometry with a ComputeOnly host (the emulated GPU topology kernels as the engine's
// executor) as with a Parent host; ComputeOnly without an executor builds on the CPU and says so.
#include "liberafx/LiberaFX.h"
#include "../Topology/TopologyComputeEmulator.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {

auto load(const char* path) -> std::vector<uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good());
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

struct Player {
    LiberaSpawnableHostHandle host{};
    std::vector<LiberaRibbonAdapterHandle> adapters;
    std::vector<std::unique_ptr<TopologyComputeEmulator>> emulators;

    Player(const std::vector<uint8_t>& bytes, uint32_t backend, bool executor)
    {
        auto options = LiberaSpawnableHostOptions{};
        options.structSize = sizeof options;
        options.cpuParticleBatching = 1;
        options.memoryBudgetBytesPerTemplate = 64ull * 1024 * 1024;
        options.topologyBackend = backend;
        require(libera_spawnable_host_create_ex(bytes.data(), bytes.size(), &options, &host) == LIBERA_OK);
        auto stored = uint32_t{99};
        require(libera_spawnable_host_topology_backend(host, &stored) == LIBERA_OK && stored == backend);
        auto size = uint64_t{};
        require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, nullptr, 0, &size) ==
            LIBERA_OK && size > 0);
        auto block = std::vector<uint8_t>(size);
        require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, block.data(), size,
            &size) == LIBERA_OK);
        auto description = LiberaRenderDescriptionHandle{};
        char message[256];
        require(libera_render_describe(block.data(), size, 0, 0, &description, message, sizeof(message)) == LIBERA_OK);
        auto info = LiberaRenderDescriptionInfo{};
        info.structSize = sizeof(info);
        require(libera_render_description_info(description, &info) == LIBERA_OK);
        for (auto index = 0u; index < info.drawCount; ++index) {
            auto item = LiberaDrawInfo{};
            item.structSize = sizeof(item);
            require(libera_render_description_draw(description, index, &item) == LIBERA_OK);
            if (item.kind != LIBERA_DRAW_RIBBON) continue;
            auto adapter = LiberaRibbonAdapterHandle{};
            require(libera_ribbon_adapter_create(description, index, &adapter) == LIBERA_OK);
            if (executor) {
                emulators.push_back(std::make_unique<TopologyComputeEmulator>());
                emulators.back()->reverse = true;
                const auto run = emulators.back()->executor();
                require(libera_ribbon_adapter_set_topology_compute(adapter, &run) == LIBERA_OK);
            }
            adapters.push_back(adapter);
        }
        libera_render_description_destroy(description);
        require(!adapters.empty());
    }
    ~Player()
    {
        for (auto* adapter : adapters) libera_ribbon_adapter_destroy(adapter);
        libera_spawnable_host_release(host);
    }
    void step(double time, const LiberaRibbonCamera& camera)
    {
        require(libera_spawnable_host_advance(host, time, 1 / 60.0) == LIBERA_OK);
        for (auto* adapter : adapters) require(libera_ribbon_adapter_update(adapter, host, nullptr, time, &camera) == LIBERA_OK);
    }
};

auto sameGeometry(LiberaRibbonAdapterHandle a, LiberaRibbonAdapterHandle b) -> uint32_t
{
    const LiberaSpriteVertex *va = nullptr, *vb = nullptr;
    const uint32_t *ia = nullptr, *ib = nullptr;
    auto ca = LiberaRibbonCounts{}, cb = LiberaRibbonCounts{};
    require(libera_ribbon_adapter_geometry(a, &va, &ia, &ca) == LIBERA_OK);
    require(libera_ribbon_adapter_geometry(b, &vb, &ib, &cb) == LIBERA_OK);
    require(ca.vertices == cb.vertices && ca.indices == cb.indices);
    for (auto i = 0u; i < ca.indices; ++i) require(ia[i] == ib[i]);
    static_assert(sizeof(LiberaSpriteVertex) % sizeof(float) == 0);
    const auto floats = sizeof(LiberaSpriteVertex) / sizeof(float);
    for (auto v = 0u; v < ca.vertices; ++v) {
        const auto* x = reinterpret_cast<const float*>(va + v);
        const auto* y = reinterpret_cast<const float*>(vb + v);
        for (auto k = 0u; k < floats; ++k)
            require(std::fabs(x[k] - y[k]) <= 1e-4f * std::fmax(1.0f, std::fabs(x[k])));
    }
    return ca.indices;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::puts("interop topology backend: no fixture given");
        return 77;
    }
    const auto bytes = load(argv[1]);
    auto parent = Player(bytes, LIBERA_TOPOLOGY_BACKEND_PARENT, true); // Parent ignores the executor
    auto compute = Player(bytes, LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY, true);
    auto noCompute = Player(bytes, LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY, false);
    auto bad = LiberaSpawnableHostOptions{};
    bad.structSize = sizeof bad;
    bad.topologyBackend = 2;
    auto host = LiberaSpawnableHostHandle{};
    require(libera_spawnable_host_create_ex(bytes.data(), bytes.size(), &bad, &host) == LIBERA_INVALID_ARGUMENT);

    // A prepared host keeps its backend: a ComputeOnly request never gets a host prepared for Parent.
    {
        auto cache = LiberaPreparedCacheHandle{};
        require(libera_prepared_cache_create(&cache) == LIBERA_OK);
        auto plan = LiberaEffectPlanHandle{};
        require(libera_effect_plan_hold(bytes.data(), bytes.size(), &plan) == LIBERA_OK);
        auto parentOptions = LiberaSpawnableHostOptions{};
        parentOptions.structSize = sizeof parentOptions;
        require(libera_prepared_cache_prepare(cache, plan, 1, 1, &parentOptions) == LIBERA_OK);
        auto computeOptions = parentOptions;
        computeOptions.topologyBackend = LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY;
        auto prepared = LiberaSpawnableHostHandle{};
        require(libera_prepared_cache_acquire_compatible(cache, plan, &computeOptions, &prepared) ==
            LIBERA_NOT_READY);
        require(libera_prepared_cache_acquire_compatible(cache, plan, &parentOptions, &prepared) == LIBERA_OK);
        auto backend = 99u;
        require(libera_spawnable_host_topology_backend(prepared, &backend) == LIBERA_OK && backend == LIBERA_TOPOLOGY_BACKEND_PARENT);
        require(libera_spawnable_host_release(prepared) == LIBERA_OK);
        require(libera_prepared_cache_release(cache) == LIBERA_OK);
        libera_effect_plan_release(plan);
    }

    auto camera = LiberaRibbonCamera{};
    camera.structSize = sizeof(camera);
    camera.position[2] = 10;
    camera.back[2] = 1;
    camera.projection[1] = 1.5707963267948966;
    camera.projection[2] = 1;
    camera.projection[3] = 0.1;
    auto most = 0u;
    for (auto frame = 1; frame <= 120; ++frame) {
        const auto time = frame / 60.0;
        parent.step(time, camera);
        compute.step(time, camera);
        noCompute.step(time, camera);
        for (auto index = 0u; index < parent.adapters.size(); ++index) {
            const auto indices = sameGeometry(parent.adapters[index], compute.adapters[index]);
            sameGeometry(parent.adapters[index], noCompute.adapters[index]);
            most = indices > most ? indices : most;
        }
    }
    require(most > 0);
    auto onCompute = 0ull;
    for (auto index = 0u; index < parent.adapters.size(); ++index) {
        auto status = LiberaTopologyStatus{};
        status.structSize = sizeof status;
        require(libera_ribbon_adapter_topology_status(parent.adapters[index], &status) == LIBERA_OK);
        require(status.backend == LIBERA_TOPOLOGY_BACKEND_PARENT && status.computeUpdates == 0);
        require(libera_ribbon_adapter_topology_status(compute.adapters[index], &status) == LIBERA_OK);
        require(status.backend == LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY);
        onCompute += status.computeUpdates;
        std::printf("ribbon %u: %llu compute / %llu cpu updates, fallback %u\n", index,
            static_cast<unsigned long long>(status.computeUpdates), static_cast<unsigned long long>(status.cpuUpdates),
            status.fallback);
        if (status.cpuUpdates) require(status.fallback == LIBERA_TOPOLOGY_FALLBACK_RULE_NOT_ON_COMPUTE);
        require(libera_ribbon_adapter_topology_status(noCompute.adapters[index], &status) == LIBERA_OK);
        require(status.computeUpdates == 0 && (status.cpuUpdates == 0 || status.fallback == LIBERA_TOPOLOGY_FALLBACK_NO_COMPUTE));
    }
    require(onCompute > 0);
    std::printf("interop topology backend: ok (%u indices at most)\n", most);
    return 0;
}
