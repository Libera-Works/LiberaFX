// #139: runtime custom nodes and full host options through the C ABI (liberafx/LbInteropCustomNodes.h).
#include "liberafx/LbInteropCustomNodes.h"
#include "liberafx/LbTopologyCompute.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {

int32_t LIBERA_INTEROP_CALL twice(LiberaCustomNodeInvocation* call)
{
    for (auto lane = 0u; lane < call->outputSlots[0].words; ++lane) call->outputs[lane] = call->inputs[lane] * 2;
    return LIBERA_OK;
}

auto node(uint8_t id) -> LiberaCustomNodeDescriptor
{
    auto descriptor = LiberaCustomNodeDescriptor{};
    descriptor.structSize = sizeof(descriptor);
    descriptor.abiVersion = 1;
    descriptor.typeId[0] = 0xc1;
    descriptor.typeId[15] = id;
    descriptor.execution = LIBERA_CUSTOM_EXECUTION_PARAMETER;
    descriptor.inputCount = 1;
    descriptor.inputTypes[0] = LIBERA_VM_FLOAT;
    descriptor.outputCount = 1;
    descriptor.outputTypes[0] = LIBERA_VM_FLOAT;
    descriptor.function = twice;
    descriptor.workerSafe = 1;
    return descriptor;
}

} // namespace

int main(int argc, char** argv)
{
    auto before = uint32_t{};
    require(libera_custom_nodes_count(&before) == LIBERA_OK);
    auto bad = node(1);
    bad.inputTypes[0] = 9; // not a LiberaVmType
    require(libera_custom_nodes_register(&bad, 1) == LIBERA_INVALID_ARGUMENT);
    bad = node(1);
    bad.stateAlignment = 24;
    require(libera_custom_nodes_register(&bad, 1) == LIBERA_INVALID_ARGUMENT);
    const LiberaCustomNodeDescriptor pair[] = {node(1), node(2)};
    require(libera_custom_nodes_register(pair, 2) == LIBERA_OK);
    auto after = uint32_t{};
    require(libera_custom_nodes_count(&after) == LIBERA_OK && after == before + 2);
    // A type id registers once; a failed batch registers nothing.
    const LiberaCustomNodeDescriptor again[] = {node(3), node(1)};
    require(libera_custom_nodes_register(again, 2) == LIBERA_BUSY);
    require(libera_custom_nodes_count(&after) == LIBERA_OK && after == before + 2);

    if (argc < 2) {
        std::puts("interop custom nodes: registration (no package given; skipping host options)");
        return 0;
    }
    auto file = std::ifstream(argv[1], std::ios::binary);
    require(file.good());
    const auto bytes = std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    auto options = LiberaSpawnableHostOptions{};
    options.structSize = sizeof(options);
    options.cpuParticleBatching = 0;
    options.cpuTopologyRequireCoordinator = 1;
    auto host = LiberaSpawnableHostHandle{};
    require(libera_spawnable_host_create_ex(bytes.data(), bytes.size(), &options, &host) == LIBERA_INVALID_ARGUMENT);
    options.cpuTopologyRequireCoordinator = 0;
    options.topologyBackend = 2; // #88: only Parent (0) and ComputeOnly (1)
    require(libera_spawnable_host_create_ex(bytes.data(), bytes.size(), &options, &host) == LIBERA_INVALID_ARGUMENT);
    options.topologyBackend = LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY;
    options.structSize = 8;
    require(libera_spawnable_host_create_ex(bytes.data(), bytes.size(), &options, &host) == LIBERA_INVALID_ARGUMENT);
    options.structSize = sizeof(options);
    require(libera_spawnable_host_create_ex(bytes.data(), bytes.size(), &options, &host) == LIBERA_OK && host);
    for (auto frame = 1; frame <= 30; ++frame)
        require(libera_spawnable_host_advance(host, frame / 60.0, 1 / 60.0) == LIBERA_OK);
    require(libera_spawnable_host_release(host) == LIBERA_OK);
    require(libera_spawnable_host_create_ex(bytes.data(), bytes.size(), nullptr, &host) == LIBERA_OK && host);
    require(libera_spawnable_host_release(host) == LIBERA_OK);
    std::puts("interop custom nodes: registration, host options");
    return 0;
}
