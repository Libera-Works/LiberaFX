#include "liberafx/LiberaFX.h"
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
    check(libera_spawnable_host_finish(host.value, -1));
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
    auto emptyCount = std::uint32_t{99};
    check(libera_spawnable_host_scoped_cpu_particle_count(emptyHost.value, root.data(), 0, system.data(), &emptyCount));
    require(emptyCount == 0, "Unadvanced root fixture was not empty.");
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
        return libera_spawnable_host_scoped_cpu_particle_count(host.value, scope.containerId,
                   scope.instanceId, system.data(), &count) == LIBERA_BUSY && count == 0 &&
               libera_spawnable_host_scoped_cpu_particle_at(host.value, scope.containerId,
                   scope.instanceId, system.data(), 0, &snapshot) == LIBERA_BUSY && snapshot.id == 0 &&
               libera_spawnable_host_scoped_cpu_particle_pop_event(host.value, scope.containerId,
                   scope.instanceId, &event, &has) == LIBERA_BUSY && has == 0 && event.particleId == 0;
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
    auto snapshot = LiberaCpuParticleSnapshot{};
    check(libera_spawnable_host_scoped_cpu_particle_at(host.value, scope.containerId,
        scope.instanceId, system.data(), 0, &snapshot));
    require(snapshot.id == 1 && snapshot.color[3] == 1 && snapshot.size[0] == 4,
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
            std::cout << "Scoped and legacy root CPU particle C ABI checks passed.\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
