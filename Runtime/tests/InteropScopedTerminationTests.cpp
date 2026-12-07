#include "liberafx/LbInterop.h"
#include "liberafx/LbExecutionDebugInterop.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
using Id = std::array<std::uint8_t, 16>;
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
void check(LiberaResult result)
{
    if (result != LIBERA_OK) throw std::runtime_error("Scoped C ABI result " + std::to_string(result));
}
auto read(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good(), "Missing compiler-produced interop fixture.");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
struct Host final {
    LiberaSpawnableHostHandle value = 0;
    ~Host() { if (value) (void)libera_spawnable_host_release(value); }
};
void create(Host& host, const std::vector<std::uint8_t>& bytes)
{
    check(libera_spawnable_host_create(bytes.data(), bytes.size(), 32, 4 * 1024 * 1024,
        128, 10000, &host.value));
    check(libera_spawnable_host_advance(host.value, 0, 0));
}
auto next(Host& host, std::uint32_t kind) -> LiberaSpawnableHostEvent
{
    auto event = LiberaSpawnableHostEvent{};
    auto has = std::uint32_t{};
    check(libera_spawnable_host_next_event(host.value, &event, &has));
    require(has == 1 && event.kind == kind, "Incorrect forwarded host event kind.");
    return event;
}
void empty(Host& host)
{
    auto event = LiberaSpawnableHostEvent{};
    auto has = std::uint32_t{};
    check(libera_spawnable_host_next_event(host.value, &event, &has));
    require(!has, "Unexpected duplicate or synthetic natural lifecycle event.");
}

void verifyTopologySnapshot(Host& host, const std::uint8_t* container,
    std::uint64_t instance, const Id& system)
{
    auto generation = std::uint64_t{};
    check(libera_spawnable_debug_generation(host.value, &generation));
    auto nodes = std::array<LiberaCpuTopologyNode, 3>{};
    alignas(8) auto scratch = std::array<std::byte, 3 * sizeof(LiberaCpuTopologyNode) + 8>{};
    auto written = std::uint32_t{99};
    nodes[0].particle = 999;
    scratch.fill(std::byte{0xa5});
    const auto untouchedScratch = scratch;
    const auto untouchedNodes = nodes;
    require(libera_spawnable_host_cpu_topology_snapshot(host.value, 0, container, instance, system.data(),
        nodes.data(), nodes.size(), scratch.data(), sizeof(scratch), &written) == LIBERA_INVALID_HANDLE &&
        written == 0 && scratch == untouchedScratch &&
        std::memcmp(nodes.data(), untouchedNodes.data(), sizeof(nodes)) == 0,
        "Stale generation changed topology output or constructed scratch nodes.");
    require(libera_spawnable_host_cpu_topology_snapshot(host.value, generation, container, instance, system.data(),
        nodes.data(), nodes.size(), scratch.data(), 3 * sizeof(LiberaCpuTopologyNode) - 1, &written) == LIBERA_INSUFFICIENT_WORK &&
        written == 0 && nodes[0].particle == 999, "Short scratch changed topology output.");
    require(libera_spawnable_host_cpu_topology_snapshot(host.value, generation, container, instance, system.data(),
        nodes.data(), 2, scratch.data(), sizeof(scratch), &written) == LIBERA_INSUFFICIENT_WORK &&
        written == 0 && scratch == untouchedScratch &&
        std::memcmp(nodes.data(), untouchedNodes.data(), sizeof(nodes)) == 0,
        "Short output changed topology output or constructed scratch nodes.");
    require(libera_spawnable_host_cpu_topology_snapshot(host.value, generation, container, instance, system.data(),
        nodes.data(), nodes.size(), nodes.data(), sizeof(nodes), &written) == LIBERA_INVALID_ARGUMENT &&
        written == 0 && nodes[0].particle == 999, "Overlapping topology buffers were accepted.");
    require(libera_spawnable_host_cpu_topology_snapshot(host.value, generation, container, instance, system.data(),
        nodes.data(), nodes.size(), scratch.data() + 1,
        sizeof(scratch), &written) == LIBERA_INVALID_ARGUMENT && written == 0,
        "Misaligned topology scratch was accepted.");
    require(libera_spawnable_host_cpu_topology_snapshot(host.value, generation, container, instance, system.data(),
        nullptr, 0, nullptr, 0, &written) == LIBERA_INSUFFICIENT_WORK && written == 0,
        "A live system fit into a zero-capacity snapshot.");
    std::memcpy(scratch.data(), system.data(), system.size());
    check(libera_spawnable_host_cpu_topology_snapshot(host.value, generation, container, instance,
        reinterpret_cast<const std::uint8_t*>(scratch.data()),
        nodes.data(), nodes.size(), scratch.data(), sizeof(scratch), &written));
    require(written == 3 && nodes[0].scope == generation && nodes[0].generation == 1 &&
        nodes[0].instance == instance && std::memcmp(nodes[0].owner, container, 16) == 0 &&
        std::memcmp(nodes[0].system, system.data(), 16) == 0 &&
        nodes[0].particle == 1 && nodes[1].particle == 2 && nodes[2].particle == 3 &&
        nodes[0].order == 1 && nodes[0].group == 0,
        "Topology snapshot lost identity or order.");
    auto particle = LiberaCpuParticleSnapshot{};
    check(libera_spawnable_host_scoped_cpu_particle_at(host.value, container, instance, system.data(), 0, &particle));
    require(particle.id == nodes[0].particle && particle.position[0] == nodes[0].position[0] &&
        particle.position[1] == nodes[0].position[1] && particle.position[2] == nodes[0].position[2],
        "Topology snapshot changed simulation-space position.");

    auto oversizedNodes = std::array<LiberaCpuTopologyNode, 16>{};
    oversizedNodes[3].particle = 777;
    alignas(8) auto oversizedScratch = std::array<std::byte, 16 * sizeof(LiberaCpuTopologyNode)>{};
    oversizedScratch.fill(std::byte{0xa5});
    check(libera_spawnable_host_cpu_topology_snapshot(host.value, generation, container, instance, system.data(),
        oversizedNodes.data(), oversizedNodes.size(), oversizedScratch.data(), sizeof(oversizedScratch), &written));
    require(written == 3 && oversizedNodes[0].particle == 1 && oversizedNodes[2].particle == 3 &&
        oversizedNodes[3].particle == 777 &&
        std::all_of(oversizedScratch.begin() + 3 * sizeof(LiberaCpuTopologyNode), oversizedScratch.end(),
            [](auto value) { return value == std::byte{0xa5}; }),
        "Oversized topology capacity initialized beyond the live count.");
}

struct JournalBuffers final {
    std::array<LiberaCpuTopologyLifecycleEvent, 8> events{};
    std::array<LiberaCpuTopologyNode, 8> nodes{};
    alignas(8) std::array<std::byte, 8 * sizeof(LiberaCpuTopologyLifecycleEvent)> eventScratch{};
    alignas(8) std::array<std::byte, 8 * sizeof(LiberaCpuTopologyNode)> nodeScratch{};
    std::uint32_t eventCount = 0, nodeCount = 0;
    std::uint64_t epoch = 0, token = 0;

    auto capture(LiberaSpawnableHostHandle host, std::uint64_t generation, const std::uint8_t* container,
                 std::uint64_t instance, const Id& system, std::uint32_t eventCapacity = 8,
                 std::uint32_t nodeCapacity = 8) -> LiberaResult
    {
        return libera_spawnable_host_cpu_topology_capture(host, generation, container, instance, system.data(),
            events.data(), eventCapacity, eventScratch.data(), eventScratch.size(), &eventCount,
            nodes.data(), nodeCapacity, nodeScratch.data(), nodeScratch.size(), &nodeCount, &epoch, &token);
    }
};

void verifyJournalAbi(const std::vector<std::uint8_t>& rootBytes, const std::vector<std::uint8_t>& childBytes)
{
    static_assert(sizeof(LiberaCpuTopologyJournalOptions) == 16);
    static_assert(sizeof(LiberaCpuTopologyLifecycleEvent) == 40);
    static_assert(offsetof(LiberaCpuTopologyLifecycleEvent, particle) == 8);
    static_assert(offsetof(LiberaCpuTopologyLifecycleEvent, position) == 16);
    const auto root = Id{};
    const auto child = Id{0x40, 0, 0, 0, 0, 0, 0x40, 0, 0x80, 0, 0, 0, 0, 0, 0, 0x05};
    const auto childSystem = Id{0x40, 0, 0, 0, 0, 0, 0x40, 0, 0x80, 0, 0, 0, 0, 0, 0, 0x08};
    auto journal = LiberaCpuTopologyJournalOptions{1, 64, 16, 0};
    auto invalidOptions = journal;
    invalidOptions.version = 2;
    auto invalid = LiberaSpawnableHostHandle{99};
    require(libera_spawnable_host_create_with_cpu_topology(rootBytes.data(), rootBytes.size(), 32, 4 * 1024 * 1024,
                128, 10000, &invalidOptions, &invalid) == LIBERA_INVALID_ARGUMENT && invalid == 0,
            "Unsupported journal option version was accepted.");
    auto host = Host{};
    check(libera_spawnable_host_create_with_cpu_topology(rootBytes.data(), rootBytes.size(), 32, 4 * 1024 * 1024,
        128, 10000, &journal, &host.value));
    check(libera_spawnable_host_advance(host.value, 0, 0));
    auto particleEvent = LiberaCpuParticleEvent{};
    auto has = std::uint32_t{};
    check(libera_spawnable_host_cpu_particle_pop_event(host.value, &particleEvent, &has));
    require(has == 1, "Root journal fixture has no system identity.");
    auto system = Id{};
    std::copy_n(particleEvent.systemId, system.size(), system.data());
    auto generation = std::uint64_t{};
    check(libera_spawnable_debug_generation(host.value, &generation));
    auto batch = JournalBuffers{};
    batch.events[0].particle = 999;
    batch.nodes[0].particle = 777;
    require(batch.capture(host.value, 0, root.data(), 0, system) == LIBERA_INVALID_HANDLE &&
                batch.eventCount == 0 && batch.nodeCount == 0 && batch.epoch == 0 && batch.token == 0 &&
                batch.events[0].particle == 999 && batch.nodes[0].particle == 777,
            "Stale journal capture modified output.");
    require(batch.capture(host.value, generation, root.data(), 0, system, 2, 8) == LIBERA_INSUFFICIENT_WORK &&
                batch.eventCount == 0 && batch.nodeCount == 0 && batch.token == 0 &&
                batch.events[0].particle == 999 && batch.nodes[0].particle == 777,
            "Short journal output changed or drained the batch.");
    require(batch.capture(host.value, generation, root.data(), 0, system, 8, 2) == LIBERA_INSUFFICIENT_WORK &&
                batch.eventCount == 0 && batch.nodeCount == 0 && batch.token == 0 &&
                batch.events[0].particle == 999 && batch.nodes[0].particle == 777,
            "Short journal node output changed or drained the batch.");
    for (auto missing = 0u; missing < 4; ++missing)
    {
        batch.eventCount = 99;
        batch.nodeCount = 99;
        batch.epoch = 99;
        batch.token = 99;
        require(libera_spawnable_host_cpu_topology_capture(host.value, generation, root.data(), 0, system.data(),
                    batch.events.data(), 8, batch.eventScratch.data(), batch.eventScratch.size(),
                    missing == 0 ? nullptr : &batch.eventCount,
                    batch.nodes.data(), 8, batch.nodeScratch.data(), batch.nodeScratch.size(),
                    missing == 1 ? nullptr : &batch.nodeCount,
                    missing == 2 ? nullptr : &batch.epoch, missing == 3 ? nullptr : &batch.token)
                    == LIBERA_INVALID_ARGUMENT &&
                (missing == 0 || batch.eventCount == 0) && (missing == 1 || batch.nodeCount == 0) &&
                (missing == 2 || batch.epoch == 0) && (missing == 3 || batch.token == 0) &&
                batch.events[0].particle == 999 && batch.nodes[0].particle == 777,
                "Missing scalar output changed or drained journal.");
    }
    require(libera_spawnable_host_cpu_topology_capture(host.value, generation, root.data(), 0, system.data(),
                batch.events.data(), 8, batch.events.data(), batch.eventScratch.size(), &batch.eventCount,
                batch.nodes.data(), 8, batch.nodeScratch.data(), batch.nodeScratch.size(), &batch.nodeCount,
                &batch.epoch, &batch.token) == LIBERA_INVALID_ARGUMENT && batch.token == 0,
            "Overlapping journal scratch was accepted.");
    require(libera_spawnable_host_cpu_topology_capture(host.value, generation, root.data(), 0, system.data(),
                batch.events.data(), 8, batch.eventScratch.data(), batch.eventScratch.size() - 1, &batch.eventCount,
                batch.nodes.data(), 8, batch.nodeScratch.data(), batch.nodeScratch.size(), &batch.nodeCount,
                &batch.epoch, &batch.token) == LIBERA_INSUFFICIENT_WORK && batch.token == 0,
            "Short journal scratch was accepted.");
    require(libera_spawnable_host_cpu_topology_capture(host.value, generation, root.data(), 0, system.data(),
                batch.events.data(), 8, batch.eventScratch.data() + 1, batch.eventScratch.size(), &batch.eventCount,
                batch.nodes.data(), 8, batch.nodeScratch.data(), batch.nodeScratch.size(), &batch.nodeCount,
                &batch.epoch, &batch.token) == LIBERA_INVALID_ARGUMENT && batch.token == 0,
            "Misaligned journal scratch was accepted.");
    auto misalignedOutput = reinterpret_cast<LiberaCpuTopologyLifecycleEvent*>(
        reinterpret_cast<std::byte*>(batch.events.data()) + 1);
    require(libera_spawnable_host_cpu_topology_capture(host.value, generation, root.data(), 0, system.data(),
                misalignedOutput, 8, batch.eventScratch.data(), batch.eventScratch.size(), &batch.eventCount,
                batch.nodes.data(), 8, batch.nodeScratch.data(), batch.nodeScratch.size(), &batch.nodeCount,
                &batch.epoch, &batch.token) == LIBERA_INVALID_ARGUMENT && batch.token == 0,
            "Misaligned journal output was accepted.");
    require(libera_spawnable_host_cpu_topology_capture(host.value, generation, root.data(), 0, system.data(),
                batch.events.data(), 8, batch.eventScratch.data(), batch.eventScratch.size(), &batch.eventCount,
                reinterpret_cast<LiberaCpuTopologyNode*>(batch.events.data()), 8,
                batch.nodeScratch.data(), batch.nodeScratch.size(), &batch.nodeCount,
                &batch.epoch, &batch.token) == LIBERA_INVALID_ARGUMENT && batch.token == 0,
            "Overlapping journal outputs were accepted.");
    require(libera_spawnable_host_cpu_topology_capture(host.value, generation, root.data(), 0, system.data(),
                nullptr, 0, nullptr, 0, &batch.eventCount, nullptr, 0, nullptr, 0, &batch.nodeCount,
                &batch.epoch, &batch.token) == LIBERA_INSUFFICIENT_WORK &&
                batch.events[0].particle == 999 && batch.nodes[0].particle == 777,
            "Zero capacity accepted or drained nonempty journal.");
    std::memcpy(batch.eventScratch.data(), system.data(), system.size());
    check(libera_spawnable_host_cpu_topology_capture(host.value, generation, root.data(), 0,
        reinterpret_cast<const std::uint8_t*>(batch.eventScratch.data()),
        batch.events.data(), 8, batch.eventScratch.data(), batch.eventScratch.size(), &batch.eventCount,
        batch.nodes.data(), 8, batch.nodeScratch.data(), batch.nodeScratch.size(), &batch.nodeCount,
        &batch.epoch, &batch.token));
    require(batch.eventCount == 3 && batch.nodeCount == 3 && batch.token && batch.epoch &&
                batch.events[0].kind == 0 && batch.events[0].particle == 1 && batch.events[0].reserved == 0 &&
                batch.nodes[0].scope == generation && batch.nodes[0].particle == 1 &&
                std::memcmp(batch.nodes[0].system, system.data(), 16) == 0,
            "Root journal lost events or identity.");
    require(libera_spawnable_host_advance(host.value, 1, 1) == LIBERA_BUSY &&
                libera_spawnable_host_cpu_topology_validate(host.value, generation, root.data(), 0, system.data(),
                    batch.epoch) == LIBERA_BUSY,
            "Uncommitted journal did not block advance or submission.");
    auto otherSystem = system;
    otherSystem[15] ^= 0x80;
    require(libera_spawnable_host_cpu_topology_commit(host.value, generation, root.data(), 0, system.data(),
                batch.token + 1) == LIBERA_INVALID_HANDLE &&
            libera_spawnable_host_cpu_topology_commit(host.value, generation, root.data(), 0, otherSystem.data(),
                batch.token) == LIBERA_INVALID_HANDLE &&
            libera_spawnable_host_advance(host.value, 1, 1) == LIBERA_BUSY,
            "Wrong token or system released a pending transaction.");
    auto foreignCommit = LiberaResult{LIBERA_OK};
    auto worker = std::thread([&] {
        foreignCommit = libera_spawnable_host_cpu_topology_commit(host.value, generation, root.data(),
            0, system.data(), batch.token);
    });
    worker.join();
    require(foreignCommit == LIBERA_BUSY &&
                libera_spawnable_host_advance(host.value, 1, 1) == LIBERA_BUSY,
            "Foreign owner committed the journal transaction.");
    check(libera_spawnable_host_cpu_topology_commit(host.value, generation, root.data(), 0, system.data(), batch.token));
    check(libera_spawnable_host_cpu_topology_validate(host.value, generation, root.data(), 0, system.data(), batch.epoch));
    check(libera_spawnable_host_cpu_topology_validate(host.value, generation, root.data(), 0, system.data(), batch.epoch));
    const auto oldEpoch = batch.epoch;
    check(libera_spawnable_host_advance(host.value, 0.5, 0.5));
    require(libera_spawnable_host_cpu_topology_validate(host.value, generation, root.data(), 0, system.data(),
                oldEpoch) == LIBERA_NOT_READY, "A stale journal epoch remained valid.");
    check(batch.capture(host.value, generation, root.data(), 0, system));
    check(libera_spawnable_host_cpu_topology_abort(host.value, generation, root.data(), 0, system.data(), batch.token));
    require(libera_spawnable_host_cpu_topology_validate(host.value, generation, root.data(), 0, system.data(),
                batch.epoch) == LIBERA_NOT_READY, "Aborted journal remained valid.");

    auto overflowJournal = journal;
    overflowJournal.eventCapacityPerSystem = 2;
    auto overflowHost = Host{};
    check(libera_spawnable_host_create_with_cpu_topology(rootBytes.data(), rootBytes.size(), 32, 4 * 1024 * 1024,
        128, 10000, &overflowJournal, &overflowHost.value));
    auto overflowGeneration = std::uint64_t{};
    check(libera_spawnable_debug_generation(overflowHost.value, &overflowGeneration));
    require(libera_spawnable_host_advance(overflowHost.value, 0, 0) == LIBERA_INSUFFICIENT_WORK &&
            libera_spawnable_host_cpu_topology_validate(overflowHost.value, overflowGeneration, root.data(), 0,
                system.data(), 1) == LIBERA_INSUFFICIENT_WORK &&
            libera_spawnable_host_cpu_topology_validate(overflowHost.value, overflowGeneration, root.data(), 0,
                system.data(), 1) == LIBERA_INSUFFICIENT_WORK,
            "Journal overflow was not visible to all consumers.");

    auto childHost = Host{};
    check(libera_spawnable_host_create_with_cpu_topology(childBytes.data(), childBytes.size(), 32, 4 * 1024 * 1024,
        128, 10000, &journal, &childHost.value));
    check(libera_spawnable_host_advance(childHost.value, 0, 0));
    auto childInstance = std::uint64_t{};
    for (;;)
    {
        auto item = LiberaSpawnableHostEvent{};
        check(libera_spawnable_host_next_event(childHost.value, &item, &has));
        if (!has) { break; }
        if (item.kind == LIBERA_SPAWNABLE_EVENT_SPAWN && std::memcmp(item.containerId, child.data(), 16) == 0)
        {
            childInstance = item.instanceId;
        }
    }
    require(childInstance != 0, "Child journal scope unavailable.");
    check(libera_spawnable_debug_generation(childHost.value, &generation));
    check(batch.capture(childHost.value, generation, child.data(), childInstance, childSystem));
    require(batch.eventCount == 3 && batch.nodeCount == 3 &&
                batch.nodes[0].instance == childInstance &&
                std::memcmp(batch.nodes[0].owner, child.data(), 16) == 0 &&
                std::memcmp(batch.nodes[0].system, childSystem.data(), 16) == 0,
            "Child journal identity changed.");
    check(libera_spawnable_host_cpu_topology_commit(childHost.value, generation, child.data(),
        childInstance, childSystem.data(), batch.token));
    check(libera_spawnable_host_force_terminate(childHost.value, LIBERA_SPAWNABLE_SCOPE_INSTANCE,
        child.data(), childInstance));
    require(libera_spawnable_host_cpu_topology_validate(childHost.value, generation, child.data(),
                childInstance, childSystem.data(), batch.epoch) == LIBERA_INVALID_HANDLE,
            "Retired child journal remained valid.");

    auto stoppedHost = Host{};
    check(libera_spawnable_host_create_with_cpu_topology(rootBytes.data(), rootBytes.size(), 32, 4 * 1024 * 1024,
        128, 10000, &journal, &stoppedHost.value));
    check(libera_spawnable_host_advance(stoppedHost.value, 0, 0));
    auto stoppedGeneration = std::uint64_t{};
    check(libera_spawnable_debug_generation(stoppedHost.value, &stoppedGeneration));
    check(batch.capture(stoppedHost.value, stoppedGeneration, root.data(), 0, system));
    check(libera_spawnable_host_stop(stoppedHost.value));
    require(libera_spawnable_host_cpu_topology_commit(stoppedHost.value, stoppedGeneration, root.data(), 0,
                system.data(), batch.token) == LIBERA_INVALID_HANDLE &&
            libera_spawnable_host_cpu_topology_validate(stoppedHost.value, stoppedGeneration, root.data(), 0,
                system.data(), batch.epoch) == LIBERA_INVALID_HANDLE,
            "Stop during capture did not retire the token and scope.");

    auto forcedHost = Host{};
    check(libera_spawnable_host_create_with_cpu_topology(childBytes.data(), childBytes.size(), 32, 4 * 1024 * 1024,
        128, 10000, &journal, &forcedHost.value));
    check(libera_spawnable_host_advance(forcedHost.value, 0, 0));
    auto forcedInstance = std::uint64_t{};
    for (;;)
    {
        auto item = LiberaSpawnableHostEvent{};
        check(libera_spawnable_host_next_event(forcedHost.value, &item, &has));
        if (!has) { break; }
        if (item.kind == LIBERA_SPAWNABLE_EVENT_SPAWN && std::memcmp(item.containerId, child.data(), 16) == 0)
        {
            forcedInstance = item.instanceId;
        }
    }
    require(forcedInstance != 0, "Force-capture child scope unavailable.");
    auto forcedGeneration = std::uint64_t{};
    check(libera_spawnable_debug_generation(forcedHost.value, &forcedGeneration));
    check(batch.capture(forcedHost.value, forcedGeneration, child.data(), forcedInstance, childSystem));
    check(libera_spawnable_host_force_terminate(forcedHost.value, LIBERA_SPAWNABLE_SCOPE_INSTANCE,
        child.data(), forcedInstance));
    require(libera_spawnable_host_cpu_topology_commit(forcedHost.value, forcedGeneration, child.data(),
                forcedInstance, childSystem.data(), batch.token) == LIBERA_NOT_READY &&
            libera_spawnable_host_cpu_topology_validate(forcedHost.value, forcedGeneration, child.data(),
                forcedInstance, childSystem.data(), batch.epoch) == LIBERA_NOT_READY,
            "Force during capture did not invalidate the host journal.");

    auto poolOptions = LiberaSpawnableHostPoolOptions{1, 1, 128, 10000};
    auto pool = LiberaSpawnableHostPoolHandle{};
    invalidOptions.version = 2;
    pool = 99;
    require(libera_spawnable_host_pool_create_with_cpu_topology(rootBytes.data(), rootBytes.size(), &poolOptions,
                &invalidOptions, &pool) == LIBERA_INVALID_ARGUMENT && pool == 0,
            "Pool accepted an unsupported journal version.");
    invalidOptions = journal;
    invalidOptions.reserved = 1;
    pool = 99;
    require(libera_spawnable_host_pool_create_with_cpu_topology(rootBytes.data(), rootBytes.size(), &poolOptions,
                &invalidOptions, &pool) == LIBERA_INVALID_ARGUMENT && pool == 0,
            "Pool accepted nonzero journal reserved bits.");
    check(libera_spawnable_host_pool_create_with_cpu_topology(rootBytes.data(), rootBytes.size(), &poolOptions,
        &journal, &pool));
    auto pooled = LiberaSpawnableHostHandle{};
    check(libera_spawnable_host_pool_acquire(pool, &pooled));
    check(libera_spawnable_debug_generation(pooled, &generation));
    check(libera_spawnable_host_advance(pooled, 0, 0));
    check(batch.capture(pooled, generation, root.data(), 0, system));
    const auto oldGeneration = generation;
    check(libera_spawnable_host_release(pooled)); // outstanding capture is terminally invalidated
    check(libera_spawnable_host_pool_acquire(pool, &pooled));
    check(libera_spawnable_debug_generation(pooled, &generation));
    require(generation != oldGeneration &&
                libera_spawnable_host_cpu_topology_validate(pooled, oldGeneration, root.data(), 0,
                    system.data(), batch.epoch) == LIBERA_INVALID_HANDLE,
            "Pool reset revived a journal generation.");
    check(libera_spawnable_host_advance(pooled, 0, 0));
    check(batch.capture(pooled, generation, root.data(), 0, system));
    require(batch.eventCount == 3, "Pool reuse failed to enable the journal before the first tick.");
    check(libera_spawnable_host_cpu_topology_abort(pooled, generation, root.data(), 0, system.data(), batch.token));
    check(libera_spawnable_host_release(pooled));
    check(libera_spawnable_host_pool_release(pool));
}
void run(const std::vector<std::uint8_t>& bytes, const Id& start, const Id& position)
{
    auto host = Host{};
    create(host, bytes);
    auto first = next(host, LIBERA_SPAWNABLE_EVENT_SPAWN);
    require(first.instanceId != 0, "Spawn did not preserve the full instance identity.");
    empty(host);

    // Both new entry points enforce the creating owner thread, without freeing
    // work or coalescing a notification on a foreign caller.
    auto wrongForce = LiberaResult{LIBERA_OK}, wrongEnd = LiberaResult{LIBERA_OK};
    auto wrongAdvance = LiberaResult{LIBERA_OK};
    auto worker = std::thread([&] {
        wrongAdvance = libera_spawnable_host_advance(host.value, 1, 1);
        wrongForce = libera_spawnable_host_force_terminate(
            host.value, LIBERA_SPAWNABLE_SCOPE_EFFECT, nullptr, 0);
        wrongEnd = libera_spawnable_host_notify_end_request(
            host.value, LIBERA_SPAWNABLE_SCOPE_EFFECT, nullptr, 0, start.data());
    });
    worker.join();
    require(wrongForce == LIBERA_BUSY && wrongEnd == LIBERA_BUSY && wrongAdvance == LIBERA_BUSY,
        "Foreign thread must receive Busy even without an attached debugger.");
    empty(host);
    require(libera_spawnable_host_force_terminate(host.value, 99, nullptr, 0) == LIBERA_INVALID_ARGUMENT,
        "Unknown scope was not rejected.");
    require(libera_spawnable_host_force_terminate(host.value, LIBERA_SPAWNABLE_SCOPE_INSTANCE,
        nullptr, first.instanceId) == LIBERA_INVALID_ARGUMENT, "Missing container UUID was not rejected.");
    require(libera_spawnable_host_notify_end_request(host.value, LIBERA_SPAWNABLE_SCOPE_EFFECT,
        nullptr, 0, nullptr) == LIBERA_INVALID_ARGUMENT, "Missing signal entry was not rejected.");

    // The user's request entry here is OnStart, which spawns. It does NOT mean
    // natural end; the two arrivals must produce two distinct siblings.
    check(libera_spawnable_host_notify_end_request(host.value, LIBERA_SPAWNABLE_SCOPE_EFFECT,
        nullptr, 0, start.data()));
    auto second = next(host, LIBERA_SPAWNABLE_EVENT_SPAWN);
    check(libera_spawnable_host_notify_end_request(host.value, LIBERA_SPAWNABLE_SCOPE_EFFECT,
        nullptr, 0, start.data()));
    auto third = next(host, LIBERA_SPAWNABLE_EVENT_SPAWN);
    require(first.instanceId != second.instanceId && second.instanceId != third.instanceId &&
        std::memcmp(first.containerId, second.containerId, 16) == 0 &&
        std::memcmp(first.containerId, third.containerId, 16) == 0, "EndRequest arrivals lost identity.");
    auto count = std::uint64_t{};
    check(libera_spawnable_host_active_count(host.value, &count));
    require(count == 3, "EndRequest incorrectly stopped or merged an instance.");

    check(libera_spawnable_host_force_terminate(host.value, LIBERA_SPAWNABLE_SCOPE_INSTANCE,
        first.containerId, first.instanceId));
    auto forced = next(host, LIBERA_SPAWNABLE_EVENT_FORCE_TERMINATED);
    require(forced.instanceId == first.instanceId && forced.time == 0 &&
        std::memcmp(forced.containerId, first.containerId, 16) == 0,
        "Force event changed target identity or timestamp.");
    empty(host);
    check(libera_spawnable_host_force_terminate(host.value, LIBERA_SPAWNABLE_SCOPE_INSTANCE,
        first.containerId, first.instanceId));
    empty(host);
    auto value = LiberaValue{};
    require(libera_spawnable_host_child_value(host.value, first.containerId, first.instanceId,
        position.data(), &value) == LIBERA_INVALID_HANDLE, "Forced child retained a readable snapshot.");
    check(libera_spawnable_host_child_value(host.value, second.containerId, second.instanceId,
        position.data(), &value));
    check(libera_spawnable_host_child_value(host.value, third.containerId, third.instanceId,
        position.data(), &value));
    check(libera_spawnable_host_active_count(host.value, &count));
    require(count == 2, "Target force affected a sibling.");

    // A natural-end request in progress must not prevent whole-effect force.
    check(libera_spawnable_host_request_natural_end(host.value));
    check(libera_spawnable_host_force_terminate(host.value, LIBERA_SPAWNABLE_SCOPE_EFFECT, nullptr, 0));
    forced = next(host, LIBERA_SPAWNABLE_EVENT_FORCE_TERMINATED);
    auto zero = Id{};
    require(!forced.instanceId && std::memcmp(forced.containerId, zero.data(), 16) == 0,
        "Whole-effect render invalidation did not preserve its zero identity.");
    empty(host); // no Destroy/End or sibling Stop synthesis
    check(libera_spawnable_host_force_terminate(host.value, LIBERA_SPAWNABLE_SCOPE_EFFECT, nullptr, 0));
    empty(host);
    check(libera_spawnable_host_active_count(host.value, &count));
    require(count == 0, "Whole-effect force retained active instances.");
    require(libera_spawnable_host_advance(host.value, 2, 2) == LIBERA_NOT_READY,
        "Forced host resumed evaluation.");
    require(libera_spawnable_host_notify_end_request(host.value, LIBERA_SPAWNABLE_SCOPE_EFFECT,
        nullptr, 0, start.data()) == LIBERA_NOT_READY, "Forced host accepted another EndRequest.");
    check(libera_spawnable_host_release(host.value));
    auto stale = host.value;
    host.value = 0;
    require(libera_spawnable_host_force_terminate(stale, LIBERA_SPAWNABLE_SCOPE_EFFECT, nullptr, 0) ==
        LIBERA_INVALID_HANDLE, "Released handle remained valid.");
}

void verifyRootCpuAbi(const std::vector<std::uint8_t>& bytes)
{
    auto host = Host{};
    create(host, bytes);
    auto event = LiberaCpuParticleEvent{};
    auto has = std::uint32_t{};
    check(libera_spawnable_host_cpu_particle_pop_event(host.value, &event, &has));
    require(has == 1 && event.kind == 1 && event.width == 1 &&
        event.particleId == 1 && event.values[0] == 1, "Legacy root event payload changed.");
    auto system = Id{};
    std::memcpy(system.data(), event.systemId, system.size());
    const auto root = Id{};
    auto count = std::uint32_t{};
    check(libera_spawnable_host_cpu_particle_count(host.value, system.data(), &count));
    require(count == 3, "Legacy root count changed.");
    check(libera_spawnable_host_scoped_cpu_particle_count(host.value, root.data(), 0, system.data(), &count));
    require(count == 3, "Explicit root scope did not resolve the legacy root world.");
    verifyTopologySnapshot(host, root.data(), 0, system);
    auto snapshot = LiberaCpuParticleSnapshot{};
    check(libera_spawnable_host_cpu_particle_at(host.value, system.data(), 0, &snapshot));
    require(snapshot.id == 1, "Legacy root snapshot changed.");
    const auto oldSnapshot = snapshot;
    check(libera_spawnable_host_scoped_cpu_particle_at(host.value, root.data(), 0, system.data(), 0, &snapshot));
    require(std::memcmp(&oldSnapshot, &snapshot, sizeof(snapshot)) == 0,
        "Explicit root scope returned a different snapshot.");
    check(libera_spawnable_host_scoped_cpu_particle_pop_event(host.value, root.data(), 0, &event, &has));
    require(has == 1 && event.particleId == 2, "Root APIs did not share the same event queue.");
    check(libera_spawnable_host_cpu_particle_pop_event(host.value, &event, &has));
    require(has == 1 && event.particleId == 3, "Legacy root queue order changed.");
    check(libera_spawnable_host_cpu_particle_pop_event(host.value, &event, &has));
    require(has == 0, "Legacy root queue did not drain.");

    // A created but unadvanced root has a valid empty CPU system.
    auto emptyHost = Host{};
    check(libera_spawnable_host_create(bytes.data(), bytes.size(), 32, 4 * 1024 * 1024,
        128, 10000, &emptyHost.value));
    auto emptyGeneration = std::uint64_t{};
    check(libera_spawnable_debug_generation(emptyHost.value, &emptyGeneration));
    auto emptyCount = std::uint32_t{99};
    check(libera_spawnable_host_scoped_cpu_particle_count(emptyHost.value, root.data(), 0, system.data(), &emptyCount));
    require(emptyCount == 0, "Unadvanced root fixture was not empty.");
    auto emptyNodes = std::array<LiberaCpuTopologyNode, 8>{};
    emptyNodes[0].particle = 999;
    alignas(8) auto emptyScratch = std::array<std::byte, 8 * sizeof(LiberaCpuTopologyNode)>{};
    emptyScratch.fill(std::byte{0xa5});
    const auto beforeEmpty = emptyScratch;
    auto written = std::uint32_t{99};
    check(libera_spawnable_host_cpu_topology_snapshot(emptyHost.value, emptyGeneration, root.data(), 0,
        system.data(), nullptr, 0, nullptr, 0, &written));
    require(written == 0, "Empty zero-capacity topology failed.");
    written = 99;
    check(libera_spawnable_host_cpu_topology_snapshot(emptyHost.value, emptyGeneration, root.data(), 0,
        system.data(), emptyNodes.data(), emptyNodes.size(), emptyScratch.data(), sizeof(emptyScratch), &written));
    require(written == 0 && emptyNodes[0].particle == 999 && emptyScratch == beforeEmpty,
        "Empty topology constructed scratch nodes or changed output.");
}

void verifyScopedCpuGuards(Host& host, const LiberaSpawnableHostEvent& scope, const Id& system)
{
    auto generation = std::uint64_t{};
    check(libera_spawnable_debug_generation(host.value, &generation));
    const auto expectBusy = [&] {
        auto count = std::uint32_t{99};
        auto snapshot = LiberaCpuParticleSnapshot{};
        snapshot.id = 99;
        auto event = LiberaCpuParticleEvent{};
        event.particleId = 99;
        auto has = std::uint32_t{99};
        auto topology = std::array<LiberaCpuTopologyNode, 3>{};
        topology[0].particle = 99;
        alignas(8) auto scratch = std::array<std::byte, 3 * sizeof(LiberaCpuTopologyNode)>{};
        scratch.fill(std::byte{0xa5});
        const auto beforeScratch = scratch;
        auto written = std::uint32_t{99};
        return libera_spawnable_host_scoped_cpu_particle_count(host.value, scope.containerId,
                   scope.instanceId, system.data(), &count) == LIBERA_BUSY && count == 0 &&
               libera_spawnable_host_scoped_cpu_particle_at(host.value, scope.containerId,
                   scope.instanceId, system.data(), 0, &snapshot) == LIBERA_BUSY && snapshot.id == 0 &&
               libera_spawnable_host_scoped_cpu_particle_pop_event(host.value, scope.containerId,
                   scope.instanceId, &event, &has) == LIBERA_BUSY && has == 0 && event.particleId == 0 &&
               libera_spawnable_host_cpu_topology_snapshot(host.value, generation, scope.containerId,
                   scope.instanceId, system.data(), topology.data(), topology.size(), scratch.data(),
                   sizeof(scratch), &written) == LIBERA_BUSY && written == 0 && topology[0].particle == 99 &&
               scratch == beforeScratch;
    };
    auto rejected = false;
    auto other = std::thread([&] { rejected = expectBusy(); });
    other.join();
    require(rejected, "Scoped CPU calls did not reject a foreign owner thread.");
#if defined(_WIN32)
    // A real debug job remains pending until polled, even if its worker has
    // already completed. No debugger server or paused worker is required.
    check(libera_spawnable_debug_attach(host.value, generation, nullptr, 0,
        "f93a36aa89c24cfab43ade125cbfd2e7"));
    check(libera_spawnable_debug_submit(host.value, 0, 0, 0, nullptr, 0, nullptr, nullptr));
    require(expectBusy(), "Scoped CPU calls did not reject a pending debug job.");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    for (;;)
    {
        auto work = LiberaResult{LIBERA_NOT_READY};
        const auto status = libera_spawnable_debug_poll(host.value, &work);
        if (status == LIBERA_OK)
        {
            check(work);
            break;
        }
        require(status == LIBERA_BUSY && std::chrono::steady_clock::now() < deadline,
            "Debug job did not complete before timeout.");
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    check(libera_spawnable_debug_detach(host.value));
#endif
}

void verifyScopedCpuAbi(const std::vector<std::uint8_t>& bytes)
{
    const auto child = Id{0x40, 0, 0, 0, 0, 0, 0x40, 0, 0x80, 0, 0, 0, 0, 0, 0, 0x05};
    const auto system = Id{0x40, 0, 0, 0, 0, 0, 0x40, 0, 0x80, 0, 0, 0, 0, 0, 0, 0x08};
    const auto source = Id{0x40, 0, 0, 0, 0, 0, 0x40, 0, 0x80, 0, 0, 0, 0, 0, 0, 0x10};
    auto host = Host{};
    create(host, bytes);
    auto scope = LiberaSpawnableHostEvent{};
    auto scopeCount = 0u;
    for (;;)
    {
        auto item = LiberaSpawnableHostEvent{};
        auto has = std::uint32_t{};
        check(libera_spawnable_host_next_event(host.value, &item, &has));
        if (!has)
        {
            break;
        }
        if (item.kind == LIBERA_SPAWNABLE_EVENT_SPAWN)
        {
            ++scopeCount;
            if (std::memcmp(item.containerId, child.data(), child.size()) == 0)
            {
                scope = item;
            }
        }
    }
    require(scopeCount == 2 && scope.instanceId != 0, "Missing nested CPU instance.");
    auto event = LiberaCpuParticleEvent{};
    auto has = std::uint32_t{};
    check(libera_spawnable_host_cpu_particle_pop_event(host.value, &event, &has));
    require(has == 0, "Legacy root pop consumed a child CPU event.");
    const auto root = Id{};
    auto count = std::uint32_t{};
    check(libera_spawnable_host_scoped_cpu_particle_count(host.value, scope.containerId,
        scope.instanceId, system.data(), &count));
    require(count == 3, "Incorrect live scoped particle count.");
    verifyTopologySnapshot(host, scope.containerId, scope.instanceId, system);
    auto snapshot = LiberaCpuParticleSnapshot{};
    check(libera_spawnable_host_scoped_cpu_particle_at(host.value, scope.containerId,
        scope.instanceId, system.data(), 0, &snapshot));
    require(snapshot.id == 1 && snapshot.color[3] == 1 && snapshot.size[0] == 1,
        "Incorrect live scoped particle snapshot.");
    require(libera_spawnable_host_cpu_particle_count(host.value, system.data(), &count) == LIBERA_INVALID_HANDLE,
        "Legacy root count resolved a child system.");
    for (const auto zeroContainer : {false, true})
    {
        const auto* container = zeroContainer ? root.data() : scope.containerId;
        const auto instance = zeroContainer ? scope.instanceId : std::uint64_t{};
        count = 99;
        snapshot.id = 99;
        has = 99;
        event.particleId = 99;
        require(libera_spawnable_host_scoped_cpu_particle_count(host.value, container, instance,
                    system.data(), &count) == LIBERA_INVALID_ARGUMENT && count == 0 &&
                libera_spawnable_host_scoped_cpu_particle_at(host.value, container, instance,
                    system.data(), 0, &snapshot) == LIBERA_INVALID_ARGUMENT && snapshot.id == 0 &&
                libera_spawnable_host_scoped_cpu_particle_pop_event(host.value, container, instance,
                    &event, &has) == LIBERA_INVALID_ARGUMENT && has == 0 && event.particleId == 0,
            "Mismatched container and instance IDs were not rejected.");
    }
    require(libera_spawnable_host_scoped_cpu_particle_count(host.value, nullptr, 0,
                system.data(), &count) == LIBERA_INVALID_ARGUMENT &&
            libera_spawnable_host_scoped_cpu_particle_at(host.value, scope.containerId, scope.instanceId,
                system.data(), 0, nullptr) == LIBERA_INVALID_ARGUMENT &&
            libera_spawnable_host_scoped_cpu_particle_pop_event(host.value, scope.containerId,
                scope.instanceId, &event, nullptr) == LIBERA_INVALID_ARGUMENT,
        "Null scoped CPU arguments were not rejected.");
    verifyScopedCpuGuards(host, scope, system);

    const auto expectEvent = [&](std::uint64_t id, double time) {
        check(libera_spawnable_host_scoped_cpu_particle_pop_event(host.value, scope.containerId,
            scope.instanceId, &event, &has));
        require(has == 1 && event.particleId == id && event.kind == 2 && event.width == 0 &&
            event.time == time && std::memcmp(event.systemId, system.data(), system.size()) == 0 &&
            std::memcmp(event.nodeId, source.data(), source.size()) == 0,
            "Scoped queue lost, duplicated, or reordered a particle event.");
    };
    expectEvent(1, 0); // Leave the other events unread until after retirement.
    check(libera_spawnable_host_advance(host.value, 1, 1));
    check(libera_spawnable_host_advance(host.value, 2, 1));
    check(libera_spawnable_host_advance(host.value, 3, 1));
    check(libera_spawnable_host_advance(host.value, 4, 1));
    auto active = std::uint64_t{99};
    check(libera_spawnable_host_active_count(host.value, &active));
    require(active == 0, "Scoped CPU fixture did not retire.");
    require(libera_spawnable_host_scoped_cpu_particle_count(host.value, scope.containerId,
                scope.instanceId, system.data(), &count) == LIBERA_INVALID_HANDLE && count == 0 &&
            libera_spawnable_host_scoped_cpu_particle_at(host.value, scope.containerId,
                scope.instanceId, system.data(), 0, &snapshot) == LIBERA_INVALID_HANDLE && snapshot.id == 0,
        "Retired scope retained readable particle storage.");
    auto generation = std::uint64_t{};
    check(libera_spawnable_debug_generation(host.value, &generation));
    auto topologyWritten = std::uint32_t{99};
    auto retiredNodes = std::array<LiberaCpuTopologyNode, 3>{};
    retiredNodes[0].particle = 999;
    alignas(8) auto retiredScratch = std::array<std::byte, 3 * sizeof(LiberaCpuTopologyNode)>{};
    retiredScratch.fill(std::byte{0xa5});
    const auto beforeRetired = retiredScratch;
    require(libera_spawnable_host_cpu_topology_snapshot(host.value, generation, scope.containerId,
        scope.instanceId, system.data(), retiredNodes.data(), retiredNodes.size(), retiredScratch.data(),
        sizeof(retiredScratch), &topologyWritten) == LIBERA_INVALID_HANDLE && topologyWritten == 0 &&
        retiredNodes[0].particle == 999 && retiredScratch == beforeRetired,
        "Retired scope returned a topology snapshot or touched scratch.");
    check(libera_spawnable_host_cpu_particle_pop_event(host.value, &event, &has));
    require(has == 0, "Terminal root pop consumed a retired child event.");
    check(libera_spawnable_host_scoped_cpu_particle_pop_event(host.value, scope.containerId,
        scope.instanceId + 1, &event, &has));
    require(has == 0, "A different instance resolved a retired child queue.");
    for (auto id = 2u; id <= 3; ++id)
    {
        expectEvent(id, 0);
    }
    for (auto time = 1; time <= 3; ++time)
    {
        for (auto id = 1u; id <= 3; ++id)
        {
            expectEvent(id, time);
        }
    }
    check(libera_spawnable_host_scoped_cpu_particle_pop_event(host.value, scope.containerId,
        scope.instanceId, &event, &has));
    require(has == 0 && event.particleId == 0, "Retired scoped CPU queue did not drain.");
}
}

int main(int argc, char** argv)
{
    auto directory = argc >= 2 ? argv[1] : std::getenv("LIBERAFX_FORCE_FIXTURE_DIR");
    if (argc == 1 && (!directory || !*directory))
    {
        return 77;
    }
    try {
        require(argc == 1 || argc == 2 || argc == 4,
            "Usage: liberafx_interop_scoped_termination_tests [Fireworks fixture folder [root CPU fixture scoped CPU fixture]]");
        auto folder = std::filesystem::path(directory);
        auto ids = read(folder / "Fireworks.native-fixture");
        require(ids.size() == 8 + 11 * 16 && std::memcmp(ids.data(), "LFXF", 4) == 0 &&
            ids[4] == 1, "Invalid Fireworks identity fixture.");
        auto start = Id{}, position = Id{};
        std::memcpy(start.data(), ids.data() + 8, 16);
        std::memcpy(position.data(), ids.data() + 8 + 5 * 16, 16);
        run(read(folder / "Fireworks.persistent.lfxp"), start, position);
        std::cout << "Scoped force/EndRequest C ABI checks passed.\n";
        const auto* rootCpu = argc == 4 ? argv[2] : std::getenv("LIBERAFX_ROOT_CPU_FIXTURE");
        const auto* scopedCpu = argc == 4 ? argv[3] : std::getenv("LIBERAFX_SCOPED_CPU_FIXTURE");
        if (rootCpu || scopedCpu)
        {
            require(rootCpu && *rootCpu && scopedCpu && *scopedCpu,
                "Both CPU fixtures must be supplied to run the ABI checks.");
            verifyRootCpuAbi(read(rootCpu));
            verifyScopedCpuAbi(read(scopedCpu));
            verifyJournalAbi(read(rootCpu), read(scopedCpu));
            std::cout << "Scoped and legacy root CPU particle C ABI checks passed.\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
