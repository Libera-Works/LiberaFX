#include "liberafx/LiberaFX.h"
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
auto read(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good(), "Missing compiler-produced Game I/O fixture.");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
struct Host final {
    LiberaSpawnableHostHandle value = 0;
    explicit Host(const std::vector<std::uint8_t>& bytes, std::uint32_t eventCapacity = 32)
    {
        require(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4 * 1024 * 1024,
            eventCapacity, 10000, &value) == LIBERA_OK, "Cannot load Game I/O package.");
    }
    ~Host() { if (value) libera_spawnable_host_release(value); }
};
auto spawn(Host& host) -> LiberaGeneratorInstance
{
    require(libera_spawnable_host_fire_game_signal(host.value, "spawn") == LIBERA_OK, "Spawn failed.");
    auto event = LiberaSpawnableHostEvent{};
    auto has = std::uint32_t{};
    while (libera_spawnable_host_next_event(host.value, &event, &has) == LIBERA_OK && has)
        if (event.kind == 1) return event.instanceId;
    throw std::runtime_error("Spawn identity was not published.");
}
void verifyRootMatrix(const std::filesystem::path& folder)
{
    auto host = Host(read(folder / "RootMatrixGameIo.lfxp"));
    auto owner = std::array<double, 16>{};
    auto local = std::array<double, 16>{};
    for (auto index = 0u; index < 16; ++index) {
        owner[index] = index % 5 == 0 ? 1 : 0;
        local[index] = index + 1;
    }
    require(libera_spawnable_host_set_owner_matrix(host.value, owner.data()) == LIBERA_OK &&
        libera_spawnable_host_set_game_property(host.value, "local", local.data(), 16) == LIBERA_OK &&
        libera_spawnable_host_advance(host.value, 0, 0) == LIBERA_OK,
        "Root Matrix bindings must use their lowered runtime rows.");
    auto event = LiberaGameIoEvent{};
    auto has = std::uint32_t{};
    require(libera_spawnable_host_next_game_io_event(host.value, &event, &has) == LIBERA_OK &&
        has && event.width == 16, "Root Matrix output was not published.");
    // #144: the graph makes the local matrix affine (To Matrix 3x4), so the world output's last row is 0 0 0 1.
    for (auto index = 0u; index < 16; ++index)
        require(event.values[index] == (index < 12 ? local[index] : (index == 15 ? 1.0 : 0.0)),
            "Root Matrix output lost a runtime row.");
}
// #196 (docs/design/signal-values.md): each firing carries its own value, in call order.
auto signalEvents(Host& host, const char* name) -> std::vector<LiberaGameIoEvent>
{
    auto result = std::vector<LiberaGameIoEvent>{};
    auto event = LiberaGameIoEvent{};
    auto has = std::uint32_t{};
    while (libera_spawnable_host_next_game_io_event(host.value, &event, &has) == LIBERA_OK && has) {
        auto text = std::array<std::uint8_t, 128>{};
        auto size = std::uint64_t{};
        const auto named = event.instanceId == 0
            ? libera_spawnable_host_copy_game_io_port_name(host.value, event.portIndex, text.data(), text.size(), &size)
            : libera_spawnable_host_copy_instance_game_io_port_name(host.value, event.containerId, event.portIndex,
                  text.data(), text.size(), &size);
        if (named == LIBERA_OK && event.kind == 3 &&
            std::string(reinterpret_cast<const char*>(text.data()), size) == name)
            result.push_back(event);
    }
    return result;
}
auto spawned(Host& host) -> std::vector<LiberaGeneratorInstance>
{
    auto result = std::vector<LiberaGeneratorInstance>{};
    auto event = LiberaSpawnableHostEvent{};
    auto has = std::uint32_t{};
    while (libera_spawnable_host_next_event(host.value, &event, &has) == LIBERA_OK && has)
        if (event.kind == 1) result.push_back(event.instanceId);
    return result;
}
void verifySignalValues(const std::filesystem::path& folder)
{
    const auto bytes = read(folder / "SignalValueGameIo.lfxp");
    const auto container = read(folder / "SignalValueGameIo.container");
    require(container.size() == 16, "Invalid signal value container identity.");
    auto host = Host(bytes);
    require(libera_spawnable_host_advance(host.value, 0, 0) == LIBERA_OK, "Signal value: initial advance failed.");
    const auto first = std::array<double, 3>{1, 2, 3};
    const auto second = std::array<double, 3>{4, 5, 6};
    require(libera_spawnable_host_fire_game_signal_value(host.value, "hit", LIBERA_SIGNAL_VALUE_NUMERIC,
                first.data(), 3) == LIBERA_OK &&
            libera_spawnable_host_fire_game_signal_value(host.value, "hit", LIBERA_SIGNAL_VALUE_NUMERIC,
                second.data(), 3) == LIBERA_OK, "Two valued firings in one frame failed.");
    const auto instances = spawned(host);
    require(instances.size() == 2, "Each valued firing must spawn once.");
    require(libera_spawnable_host_advance(host.value, 1.0 / 60, 1.0 / 60) == LIBERA_OK, "Signal value advance failed.");
    const auto at = [&](LiberaGeneratorInstance instance) {
        auto generation = std::uint64_t{};
        auto values = std::array<double, 16>{};
        auto width = std::uint32_t{};
        require(libera_spawnable_host_instance_target(host.value, container.data(), instance, &generation) == LIBERA_OK &&
                libera_spawnable_host_get_instance_property(host.value, generation, container.data(), instance, "at",
                    values.data(), &width) == LIBERA_OK && width == 3, "Cannot read a spawned instance's value.");
        return std::array<double, 3>{values[0], values[1], values[2]};
    };
    require(at(instances[0]) == first && at(instances[1]) == second,
        "Two firings in one frame must each give their own value to the Spawn Input.");

    const auto a = 1.5;
    const auto b = 2.5;
    require(libera_spawnable_host_fire_game_signal_value(host.value, "ping", LIBERA_SIGNAL_VALUE_NUMERIC, &a, 1) ==
                LIBERA_OK &&
            libera_spawnable_host_fire_game_signal_value(host.value, "ping", LIBERA_SIGNAL_VALUE_NUMERIC, &b, 1) ==
                LIBERA_OK, "Valued ping failed.");
    const auto pongs = signalEvents(host, "pong");
    require(pongs.size() == 2 && pongs[0].width == 1 && pongs[0].values[0] == a && pongs[1].values[0] == b,
        "An Output Signal must carry each firing's value, in order.");

    // Type and count validation: nothing runs.
    const auto pair = std::array<double, 2>{1, 2};
    const auto nan = std::nan("");
    require(libera_spawnable_host_fire_game_signal(host.value, "hit") == LIBERA_INVALID_VALUE_TYPE &&
            libera_spawnable_host_fire_game_signal_value(host.value, "hit", LIBERA_SIGNAL_VALUE_NUMERIC, pair.data(),
                2) == LIBERA_INVALID_VALUE_TYPE &&
            libera_spawnable_host_fire_game_signal_value(host.value, "plain", LIBERA_SIGNAL_VALUE_NUMERIC, &a, 1) ==
                LIBERA_INVALID_VALUE_TYPE &&
            libera_spawnable_host_fire_game_signal_value(host.value, "ping", LIBERA_SIGNAL_VALUE_NUMERIC, &nan, 1) ==
                LIBERA_NON_FINITE &&
            libera_spawnable_host_fire_game_signal(host.value, "plain") == LIBERA_OK &&
            libera_spawnable_host_set_game_property(host.value, "ping", &a, 1) == LIBERA_NODE_NOT_FOUND,
        "A valued signal must take exactly its value and a plain one none; the value is not a property.");
    require(spawned(host).empty() && signalEvents(host, "pong").empty(), "A rejected firing must run nothing.");

    // Instance signals with a value: each instance answers with its own value.
    auto generation = std::uint64_t{};
    require(libera_spawnable_host_instance_target(host.value, container.data(), instances[0], &generation) == LIBERA_OK,
        "Cannot target the instance.");
    const auto seven = 7.0;
    const auto eight = 8.0;
    require(libera_spawnable_host_fire_instance_signal_value(host.value, generation, container.data(), instances[0],
                "kick", LIBERA_SIGNAL_VALUE_NUMERIC, &seven, 1) == LIBERA_OK &&
            libera_spawnable_host_fire_instance_signal_value(host.value, generation, container.data(), instances[1],
                "kick", LIBERA_SIGNAL_VALUE_NUMERIC, &eight, 1) == LIBERA_OK &&
            libera_spawnable_host_fire_instance_signal(host.value, generation, container.data(), instances[0],
                "kick") == LIBERA_INVALID_VALUE_TYPE, "Instance signal with a value failed.");
    const auto kicked = signalEvents(host, "kicked");
    require(kicked.size() == 2 && kicked[0].instanceId == instances[0] && kicked[0].width == 1 &&
            kicked[0].values[0] == seven && kicked[1].instanceId == instances[1] && kicked[1].values[0] == eight,
        "An Instance Output Signal must carry its own firing's value.");

    // An Instance Output Signal value read from a Spawn Input: each instance reports its own.
    require(libera_spawnable_host_fire_instance_signal(host.value, generation, container.data(), instances[1],
                "report") == LIBERA_OK, "Instance report failed.");
    const auto where = signalEvents(host, "where");
    require(where.size() == 1 && where[0].width == 3 && where[0].values[0] == 4 && where[0].values[1] == 5 &&
            where[0].values[2] == 6, "An Instance Output Signal must carry its instance's Spawn Input.");

    // The per-frame cap counts valued firings between advances (Limits).
    auto accepted = 0u;
    while (accepted < 1000 &&
           libera_spawnable_host_fire_game_signal_value(host.value, "count", LIBERA_SIGNAL_VALUE_NUMERIC, &a, 1) ==
               LIBERA_OK)
        ++accepted;
    require(accepted + 4 == 256, "Valued firings must stop at 256 per frame (4 were fired already).");
    require(libera_spawnable_host_advance(host.value, 2.0 / 60, 1.0 / 60) == LIBERA_OK &&
            libera_spawnable_host_fire_game_signal_value(host.value, "count", LIBERA_SIGNAL_VALUE_NUMERIC, &a, 1) ==
                LIBERA_OK, "The cap must reset at the next advance.");

    // Unreal-style host coordinates (Z up, X forward, centimetres) convert once, like a spatial property.
    auto unreal = Host(bytes);
    const auto basis = LiberaCoordinateBasis{2, 3, 1, 100};
    require(libera_spawnable_host_set_coordinate_basis(unreal.value, &basis) == LIBERA_OK &&
            libera_spawnable_host_advance(unreal.value, 0, 0) == LIBERA_OK, "Unreal basis setup failed.");
    const auto cm = std::array<double, 3>{100, 200, 300};
    require(libera_spawnable_host_fire_game_signal_value(unreal.value, "hit", 0, cm.data(), 3) == LIBERA_OK,
        "Unreal position firing failed.");
    const auto converted = spawned(unreal);
    require(converted.size() == 1 && libera_spawnable_host_advance(unreal.value, 1.0 / 60, 1.0 / 60) == LIBERA_OK,
        "Unreal firing did not spawn.");
    auto unrealGeneration = std::uint64_t{};
    auto values = std::array<double, 16>{};
    auto width = std::uint32_t{};
    require(libera_spawnable_host_instance_target(unreal.value, container.data(), converted[0], &unrealGeneration) ==
                LIBERA_OK &&
            libera_spawnable_host_get_instance_property(unreal.value, unrealGeneration, container.data(), converted[0],
                "at", values.data(), &width) == LIBERA_OK &&
            values[0] == 2 && values[1] == 3 && values[2] == 1,
        "An Unreal position in cm must arrive as metres on the effect axes.");
}
// #290: a Signal the effect does not have is the caller's mistake: it says so, and the effect goes on.
void verifyUnknownSignal(const std::filesystem::path& folder)
{
    auto host = Host(read(folder / "InstanceGameIo.lfxp"));
    require(libera_spawnable_host_advance(host.value, 0, 0) == LIBERA_OK, "Unknown signal: initial advance failed.");
    require(libera_spawnable_host_fire_game_signal(host.value, "spwan") == LIBERA_NODE_NOT_FOUND,
        "A misspelled signal name must be reported.");
    require(libera_spawnable_host_advance(host.value, 1.0 / 60, 1.0 / 60) == LIBERA_OK,
        "A misspelled signal name ended the effect.");
    require(spawn(host) != 0, "The effect no longer takes signals after a misspelled name.");
    auto node = std::array<std::uint8_t, 16>{};
    node.fill(0xff);
    require(libera_spawnable_host_dispatch_signal(host.value, node.data()) == LIBERA_NODE_NOT_FOUND,
        "An unknown signal node must be reported.");
    require(libera_spawnable_host_advance(host.value, 2.0 / 60, 1.0 / 60) == LIBERA_OK,
        "An unknown signal node ended the effect.");
    const auto container = read(folder / "InstanceGameIo.container");
    const auto instance = spawn(host);
    require(libera_spawnable_host_notify_end_request(host.value, LIBERA_SPAWNABLE_SCOPE_INSTANCE, container.data(), instance,
                node.data()) == LIBERA_NODE_NOT_FOUND, "An unknown signal node of an instance must be reported.");
    require(libera_spawnable_host_advance(host.value, 3.0 / 60, 1.0 / 60) == LIBERA_OK,
        "An unknown signal node of an instance ended the effect.");
}
// #290, #376: a full event queue never refuses a Signal or a natural end. The next advance asks the game to read its
// events first, does nothing until then, and every firing has spawned once.
void verifyFullQueue(const std::filesystem::path& folder)
{
    const auto bytes = read(folder / "InstanceGameIo.lfxp");
    for (const auto naturalEnd : {false, true}) {
        auto host = Host(bytes, 2);
        require(libera_spawnable_host_advance(host.value, 0, 0) == LIBERA_OK, "Full queue: initial advance failed.");
        constexpr auto fired = std::size_t{8};
        for (auto index = std::size_t{}; index < fired; ++index)
            require(libera_spawnable_host_fire_game_signal(host.value, "spawn") == LIBERA_OK, "A full event queue refused a Signal.");
        if (naturalEnd)
            require(libera_spawnable_host_finish(host.value, -1) == LIBERA_OK, "A full event queue refused a natural end.");
        for (auto attempt = 0; attempt < 3; ++attempt)
            require(libera_spawnable_host_advance(host.value, 1.0 / 60, 1.0 / 60) == LIBERA_QUEUE_REJECTED,
                "An advance must ask the game to read its events first.");
        require(spawned(host).size() == fired, "Every firing must spawn exactly once.");
        require(libera_spawnable_host_advance(host.value, 1.0 / 60, 1.0 / 60) == LIBERA_OK, "The effect must go on once its events are read.");
        require(spawned(host).empty(), "A refused advance must not have spawned anything.");
        require(libera_spawnable_host_fire_game_signal(host.value, "spawn") == (naturalEnd ? LIBERA_NOT_READY : LIBERA_OK),
            "The effect is not in the state it was asked for after the queue was drained.");
    }
}
// #290: a tag Stop whose Signal finds the queue full was heard: it counts as signalled, and a repeated Stop sends nothing.
void verifyFullQueueStop(const std::filesystem::path& folder)
{
    auto host = Host(read(folder / "InstanceGameIo.lfxp"), 2);
    require(libera_spawnable_host_advance(host.value, 0, 0) == LIBERA_OK &&
        libera_spawnable_host_fire_game_signal(host.value, "spawn") == LIBERA_OK &&
        libera_spawnable_host_fire_game_signal(host.value, "spawn") == LIBERA_OK, "Full queue stop: setup failed.");
    constexpr auto stop = 3u;
    auto outcome = std::uint32_t{};
    require(libera_spawnable_host_apply_game_tag_operation(host.value, stop, "spawn", &outcome) == LIBERA_OK && outcome == 1,
        "A Stop Signal that found the queue full must count as signalled.");
    auto spawns = spawned(host).size();
    require(libera_spawnable_host_advance(host.value, 0, 0) == LIBERA_OK, "Full queue stop: the effect ended.");
    require(libera_spawnable_host_apply_game_tag_operation(host.value, stop, "spawn", &outcome) == LIBERA_OK && outcome == 2,
        "A repeated Stop must send nothing.");
    spawns += spawned(host).size();
    require(spawns == 3, "The Stop Signal must arrive exactly once.");
}
}

auto main() -> int
{
    const auto* folder = std::getenv("LIBERAFX_INSTANCE_GAMEIO_FIXTURES");
    if (!folder || !*folder) return 77;
    try {
        verifyRootMatrix(folder);
        verifySignalValues(folder);
        verifyUnknownSignal(folder);
        verifyFullQueue(folder);
        verifyFullQueueStop(folder);
        const auto bytes = read(std::filesystem::path(folder) / "InstanceGameIo.lfxp");
        const auto container = read(std::filesystem::path(folder) / "InstanceGameIo.container");
        require(container.size() == 16, "Invalid instance container identity.");
        auto host = Host(bytes);
        require(libera_spawnable_host_advance(host.value, 0, 0) == LIBERA_OK, "Initial advance failed.");
        const auto first = spawn(host);
        const auto second = spawn(host);
        auto generation = std::uint64_t{};
        require(libera_spawnable_host_instance_target(host.value, container.data(), first, &generation) == LIBERA_OK &&
            generation != 0, "Cannot acquire generation-safe instance target.");
        const auto speed = 42.0;
        require(libera_spawnable_host_set_instance_property(host.value, generation, container.data(),
            first, "speed", &speed, 1) == LIBERA_OK, "Instance input update failed.");
        auto matrix = std::array<double, 16>{};
        for (auto index = 0u; index < 16; ++index) matrix[index] = index % 5 == 0 ? 1 : 0;
        matrix[3] = 123;
        require(libera_spawnable_host_set_instance_property(host.value, generation, container.data(),
            first, "matrix", matrix.data(), 16) == LIBERA_OK, "Matrix input update failed.");
        require(libera_spawnable_host_advance(host.value, 1, 1) == LIBERA_OK, "Instance evaluation failed.");
        auto values = std::array<double, 16>{};
        auto width = std::uint32_t{};
        require(libera_spawnable_host_get_instance_property(host.value, generation, container.data(),
            first, "result", values.data(), &width) == LIBERA_OK && width == 1 && values[0] == speed,
            "Targeted property did not reach its output.");
        const auto id = [](const char *name) { return libera_name_id(name, std::strlen(name)); };
        require(libera_spawnable_host_get_instance_property_by_id(host.value, generation, container.data(),
            first, id("result"), values.data(), &width) == LIBERA_OK && width == 1 && values[0] == speed &&
            libera_spawnable_host_set_instance_property_by_id(host.value, generation, container.data(),
            first, id("speed"), &speed, 1) == LIBERA_OK, "The numbers of the names reach the instance.");
        for (const auto wrong : {std::uint64_t{0}, id("result"), id("no such")})
            require(libera_spawnable_host_set_instance_property_by_id(host.value, generation, container.data(),
                first, wrong, &speed, 1) == LIBERA_NODE_NOT_FOUND &&
                libera_spawnable_host_fire_instance_signal_by_id(host.value, generation, container.data(),
                first, wrong) == LIBERA_NODE_NOT_FOUND, "A number without an input of the instance is refused.");
        require(libera_spawnable_host_get_instance_property(host.value, generation, container.data(),
            second, "result", values.data(), &width) == LIBERA_OK && values[0] == 0,
            "Targeted property leaked into its sibling.");
        require(libera_spawnable_host_get_instance_property(host.value, generation, container.data(),
            first, "matrixResult", values.data(), &width) == LIBERA_OK && width == 16 && values == matrix,
            "Matrix rows did not retain the instance-local override.");
        require(libera_spawnable_host_get_instance_property(host.value, generation, container.data(),
            second, "matrixResult", values.data(), &width) == LIBERA_OK && width == 16 &&
            values[0] == 1 && values[5] == 1 && values[10] == 1 && values[15] == 1 && values[3] == 0,
            "An untouched sibling must retain the identity Matrix default.");
        require(libera_spawnable_host_fire_instance_signal_by_id(host.value, generation, container.data(),
            first, id("ping")) == LIBERA_OK, "Targeted signal failed.");
        auto event = LiberaGameIoEvent{};
        auto has = std::uint32_t{};
        require(libera_spawnable_host_next_game_io_event(host.value, &event, &has) == LIBERA_OK &&
            has && event.instanceId == first && std::memcmp(event.containerId, container.data(), 16) == 0,
            "Output signal lost its instance identity.");
        auto name = std::array<std::uint8_t, 128>{};
        auto size = std::uint64_t{};
        require(libera_spawnable_host_copy_instance_game_io_port_name(host.value, container.data(),
            event.portIndex, name.data(), name.size(), &size) == LIBERA_OK &&
            std::string(reinterpret_cast<const char*>(name.data()), size) == "pong",
            "Output signal name resolved against the wrong port table.");
        const auto drainHost = [&] {
            auto notice = LiberaSpawnableHostEvent{};
            while (libera_spawnable_host_next_event(host.value, &notice, &has) == LIBERA_OK && has) {}
        };
        const auto drainGameIo = [&] {
            auto count = 0u;
            while (libera_spawnable_host_next_game_io_event(host.value, &event, &has) == LIBERA_OK && has) ++count;
            return count;
        };
        drainHost();
        // #376: the queue of 32 grows; the next advance asks the game to read it first.
        for (auto index = 0u; index < 40; ++index) {
            require(libera_spawnable_host_fire_instance_signal(host.value, generation, container.data(),
                first, "ping") == LIBERA_OK, "A full queue refused a Signal of an instance.");
            drainHost();
        }
        require(libera_spawnable_host_advance(host.value, 1, 0) == LIBERA_QUEUE_REJECTED && drainGameIo() == 40,
            "An advance must ask the game to read the instances' Signals first, and none may be lost.");
        require(libera_spawnable_host_advance(host.value, 1, 0) == LIBERA_OK && drainGameIo() == 0,
            "The effect must go on once the Signals are read, and send none twice.");
        // A game that answers each of them with a Signal which sends the next: it is asked to read once, and goes on.
        for (auto index = 0u; index < 40; ++index)
            require(libera_spawnable_host_fire_instance_signal(host.value, generation, container.data(), first, "ping") == LIBERA_OK, "Answering game: setup failed.");
        drainHost();
        require(libera_spawnable_host_advance(host.value, 1, 0) == LIBERA_QUEUE_REJECTED && drainGameIo() == 40, "Answering game: it must be asked to read.");
        for (auto index = 0u; index < 40; ++index)
            require(libera_spawnable_host_fire_instance_signal(host.value, generation, container.data(), first, "ping") == LIBERA_OK, "Answering game: an answer was refused.");
        drainHost();
        require(libera_spawnable_host_advance(host.value, 1, 0) == LIBERA_OK && drainGameIo() == 40, "A game that read and answered must not be stopped, and lose none.");
        drainHost();
        auto other = Host(bytes);
        require(libera_spawnable_host_advance(other.value, 0, 0) == LIBERA_OK, "Other host failed.");
        const auto otherInstance = spawn(other);
        require(libera_spawnable_host_set_instance_property(other.value, generation, container.data(),
            otherInstance, "speed", &speed, 1) == LIBERA_INVALID_HANDLE, "Cross-host generation was accepted.");
        require(libera_spawnable_host_fire_instance_signal(host.value, generation, container.data(),
            first, "ping") == LIBERA_OK &&
            libera_spawnable_host_fire_instance_signal(host.value, generation, container.data(),
            second, "ping") == LIBERA_OK, "Cannot queue the Force-cleanup fixture.");
        require(libera_spawnable_host_force_terminate(host.value, LIBERA_SPAWNABLE_SCOPE_INSTANCE,
            container.data(), first) == LIBERA_OK, "Force cleanup failed.");
        require(libera_spawnable_host_next_game_io_event(host.value, &event, &has) == LIBERA_OK &&
            has && event.instanceId == second && drainGameIo() == 0,
            "Force must discard only the selected instance's undelivered I/O.");
        require(libera_spawnable_host_set_instance_property(host.value, generation, container.data(),
            first, "speed", &speed, 1) == LIBERA_INVALID_HANDLE, "A retired instance remained writable.");
        require(libera_spawnable_host_fire_instance_signal(host.value, generation, container.data(),
            second, "ping") == LIBERA_OK && libera_spawnable_host_stop(host.value) == LIBERA_OK &&
            drainGameIo() == 0, "Manual Stop must retire live instances and clear their queued I/O.");
        require(libera_spawnable_host_get_instance_property(host.value, generation, container.data(),
            second, "result", values.data(), &width) == LIBERA_INVALID_HANDLE,
            "A manually stopped instance remained readable.");
        std::cout << "Compiler-produced instance Game I/O isolation, Matrix, signal and generation checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
