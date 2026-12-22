// #144 stage 5: large worlds and long play. The instance origin O keeps everything inside an effect relative to the
// owner, so an effect a million units away computes the same bits as one at zero; time is kept in exact ticks, so a
// day in a key still fires on its frame. Fixture-bound checks take the compiler fixture root as argv[1].
#include "liberafx/LbInterop.h"
#include "liberafx/LbProceduralModel.h"
#include "liberafx/LbRenderGraph.h"
#include "liberafx/LbSpawnablePackage.h"
#include "../../Source/Host/LbTicks.h"
#include "../../Source/Particles/LbCpuParticlesInternal.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::large_world_tests {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}
void check(LiberaResult result, const char* what)
{
    if (result != LIBERA_OK) throw std::runtime_error(std::string(what) + ": result " + std::to_string(result));
}
auto readFile(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto stream = std::ifstream(path, std::ios::binary);
    require(stream.good(), "Missing compiler fixture " + path.string());
    return {std::istreambuf_iterator<char>(stream), {}};
}

// The far offset: a million units on X and far on the other axes too.
constexpr double kLbFar[3]{1e6, -2.5e6, 7.5e5};

void ticksExact()
{
    using namespace ticks;
    require(kLbTicksPerSecond == 705600000u, "The tick rate is 705,600,000 a second.");
    // float(2/60) is 1.7 ns after 2/60; read as a duration it is exactly 2/60 (23,520,000 ticks).
    require(durationTicks(static_cast<float>(2.0 / 60)) == 23520000u, "float(2/60) is a 2/60 duration.");
    require(snapDuration(static_cast<float>(1.0 / 3)) == 1.0 / 3, "float(1/3) snaps to the double nearest 1/3.");
    require(durationTicks(0.5f) == kLbTicksPerSecond / 2 && durationTicks(1.0f / 48) == kLbTicksPerSecond / 48,
        "Dyadic and film-rate durations are exact.");
    require(snapDuration(0.1f) == 0.1, "float(0.1) snaps to 1/10.");
    // A day in: grid time points add durations in ticks and come back on the grid.
    const auto day = 86400.0;
    const auto due = add(day, snapDuration(static_cast<float>(2.0 / 60)));
    require(ticksFromGridSeconds(due) == 86400ull * kLbTicksPerSecond + 23520000u &&
            due == secondsFromTicks(86400ull * kLbTicksPerSecond + 23520000u),
        "A key a day in is due on its exact tick.");
    require(elapsedSeconds(due, day) == 2.0 / 60, "Differences of grid time points are exact.");
    const auto frame = ticksFromSeconds(day + 2.0 / 60);
    require(frame == ticksFromGridSeconds(due), "A frame clock read a day in lands on the key's tick.");
    // 74 days of grid time points round-trip exactly.
    const auto late = 74ull * 86400ull * kLbTicksPerSecond + 7;
    require(ticksFromGridSeconds(secondsFromTicks(late)) == late, "Grid time points round-trip for 74 days.");
    // Binary32 time a day in is 7.8 ms coarse (1 ms vanishes): the reason time stays exact until it is used.
    require(static_cast<float>(day + 0.001) == static_cast<float>(day),
        "Binary32 time a day in is 7.8 ms coarse (documented VM float time behaviour).");
}

void renderViewOrigin()
{
    const auto basis = CoordinateBasis{};
    const double camera[16]{1, 0, 0, kLbFar[0] + 1.25, 0, 1, 0, kLbFar[1] - 2, 0, 0, 1, kLbFar[2] + 0.5, 0, 0, 0, 1};
    double view[16]{}, out[16]{};
    require(renderViewFromHost(basis, camera, view) == Result::Ok &&
            renderViewFromHost(basis, camera, out, kLbFar) == Result::Ok,
        "Render View conversion failed.");
    require(out[3] == 1.25 && out[7] == -2 && out[11] == 0.5 && out[0] == view[0] && out[10] == view[10],
        "The Render View's position is relative to the effect origin.");
}

auto systemsOf(const std::vector<std::uint8_t>& bytes) -> std::vector<std::array<std::uint8_t, 16>>
{
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok, "Invalid fixture package.");
    auto systems = std::vector<std::unique_ptr<cpu_particle_detail::System>>{};
    require(cpu_particle_detail::parse(package.cpuPrograms.data(), package.cpuPrograms.size(), systems) == Result::Ok,
        "Invalid CPU program.");
    auto ids = std::vector<std::array<std::uint8_t, 16>>{};
    for (const auto& system : systems) ids.push_back(system->id);
    return ids;
}

struct Host final {
    LiberaSpawnableHostHandle value = 0;
    explicit Host(const std::vector<std::uint8_t>& bytes)
    {
        check(libera_spawnable_host_create(bytes.data(), bytes.size(), 32, 64 * 1024 * 1024, 4096, 10000, &value),
            "Create host");
    }
    ~Host() { if (value) libera_spawnable_host_release(value); }
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
};

// An effect that reads no Owner Matrix answers NotReady / NodeNotFound; its owner still fixes the origin.
void setOwner(LiberaSpawnableHostHandle host, const double* matrix)
{
    const auto result = libera_spawnable_host_set_owner_matrix(host, matrix);
    require(result == LIBERA_OK || result == LIBERA_NOT_READY || result == LIBERA_NODE_NOT_FOUND,
        "Owner Matrix: result " + std::to_string(result));
}

// Owner frame f: a turning, scaling owner whose path uses values exact in double (dyadic), so the owner's motion
// relative to its first position is the same double at zero and a million away.
auto owner(int frame, bool moving, const double* offset) -> std::array<double, 12>
{
    const auto f = moving ? frame : 0;
    const auto angle = f * 0.037;
    const auto c = std::cos(angle), s = std::sin(angle), scale = 1.0 + 0.25 * std::sin(f * 0.11);
    return {c * scale, 0, s * scale, offset[0] + 0.5 * f, 0, scale, 0, offset[1] - 0.125 * f, -s * scale, 0, c * scale,
        offset[2] + 3.0 - 0.0078125 * f};
}

void compareParticles(Host& nearHost, Host& farHost, const std::vector<std::array<std::uint8_t, 16>>& systems,
    const std::string& label, int frame)
{
    for (const auto& id : systems)
    {
        auto a = std::uint32_t{}, b = std::uint32_t{};
        check(libera_spawnable_host_cpu_particle_count(nearHost.value, id.data(), &a), "Particle count");
        check(libera_spawnable_host_cpu_particle_count(farHost.value, id.data(), &b), "Particle count");
        require(a == b, label + ": the far effect emitted a different count at frame " + std::to_string(frame));
        for (auto index = 0u; index < a; ++index)
        {
            auto l = LiberaCpuParticleSnapshot{}, r = LiberaCpuParticleSnapshot{};
            check(libera_spawnable_host_cpu_particle_at(nearHost.value, id.data(), index, &l), "Particle");
            check(libera_spawnable_host_cpu_particle_at(farHost.value, id.data(), index, &r), "Particle");
            require(std::memcmp(&l, &r, sizeof(l)) == 0,
                label + ": particle " + std::to_string(index) + " differs at frame " + std::to_string(frame));
        }
    }
}

using Setup = std::function<void(LiberaSpawnableHostHandle, bool far)>;

// The same effect at O = 0 and O = kLbFar, owner still or moving: particle state equal bit for bit.
void farOrigin(const std::filesystem::path& path, bool moving, const char* label, const Setup& setup = {},
    bool expectOwnerOrigin = false)
{
    const auto bytes = readFile(path);
    const auto systems = systemsOf(bytes);
    require(!systems.empty(), std::string(label) + ": no CPU systems.");
    auto nearHost = Host(bytes), farHost = Host(bytes);
    const double zero[3]{};
    if (setup) { setup(nearHost.value, false); setup(farHost.value, true); }
    auto time = 0.0;
    for (auto frame = 0; frame < 150; ++frame)
    {
        const auto delta = frame == 0 ? 0.0 : frame % 7 == 0 ? 0.1 : 1.0 / 60;
        time += delta;
        if (frame == 0 || moving)
        {
            const auto a = owner(frame, moving, zero), b = owner(frame, moving, kLbFar);
            setOwner(nearHost.value, a.data());
            setOwner(farHost.value, b.data());
        }
        const auto left = libera_spawnable_host_advance(nearHost.value, time, delta);
        const auto right = libera_spawnable_host_advance(farHost.value, time, delta);
        require(left == right, std::string(label) + ": the far effect advanced with a different result.");
        check(left, "Advance");
        compareParticles(nearHost, farHost, systems, label, frame);
    }
    // O is the first owner position; it never moves and cannot be set once fixed.
    double effect[3]{}, host[3]{};
    auto fixed = std::uint32_t{};
    check(libera_spawnable_host_get_origin(farHost.value, effect, host, &fixed), "Origin");
    // An effect that reads Owner Matrix takes the first owner position as O; any other keeps O at the world origin.
    const auto first = owner(0, moving, kLbFar);
    const auto atOwner = host[0] == first[3] && host[1] == first[7] && host[2] == first[11];
    const auto atZero = host[0] == 0 && host[1] == 0 && host[2] == 0;
    require(fixed == 1 && (atOwner || atZero) && (!expectOwnerOrigin || atOwner),
        std::string(label) + ": O is the first owner position (or zero without Owner Matrix).");
    require(libera_spawnable_host_set_origin(farHost.value, kLbFar) == LIBERA_BUSY,
        std::string(label) + ": O cannot move once fixed.");
}

// An explicit origin set before the start, without an Owner Matrix: the effect is drawn there (Draw Matrix identity
// at O) and computes as at zero.
void explicitOrigin(const std::filesystem::path& path)
{
    const auto bytes = readFile(path);
    const auto systems = systemsOf(bytes);
    auto nearHost = Host(bytes), farHost = Host(bytes);
    auto fixed = std::uint32_t{9};
    check(libera_spawnable_host_get_origin(farHost.value, nullptr, nullptr, &fixed), "Origin");
    require(fixed == 0, "A new host has no fixed origin.");
    check(libera_spawnable_host_set_origin(farHost.value, kLbFar), "Set origin");
    for (auto frame = 0; frame < 60; ++frame)
    {
        const auto time = frame / 60.0, delta = frame == 0 ? 0.0 : 1.0 / 60;
        check(libera_spawnable_host_advance(nearHost.value, time, delta), "Advance");
        check(libera_spawnable_host_advance(farHost.value, time, delta), "Advance");
        compareParticles(nearHost, farHost, systems, "explicit origin", frame);
    }
    double host[3]{};
    check(libera_spawnable_host_get_origin(farHost.value, nullptr, host, &fixed), "Origin");
    require(fixed == 1 && host[0] == kLbFar[0] && host[1] == kLbFar[1] && host[2] == kLbFar[2],
        "The explicit origin is kept.");
}

// Engines sum their frame deltas: thirty 1/60 steps add up to just below 0.5, while the host clock is kept on the
// tick grid (exactly 0.5). The same time again, with a zero delta, is not going backwards; an earlier tick is.
void summedClock(const std::filesystem::path& path)
{
    const auto bytes = readFile(path);
    auto host = Host(bytes);
    auto elapsed = 0.0;
    check(libera_spawnable_host_advance(host.value, elapsed, 0), "Advance");
    for (auto frame = 0; frame < 30; ++frame)
    {
        elapsed += 1.0 / 60;
        check(libera_spawnable_host_advance(host.value, elapsed, 1.0 / 60), "Advance a summed time");
    }
    require(elapsed != 0.5, "The summed time is off the grid (the case under test).");
    check(libera_spawnable_host_advance(host.value, elapsed, 0), "Advance the same summed time by zero");
    require(libera_spawnable_host_advance(host.value, elapsed - 1.0 / 600, 0) == LIBERA_INVALID_ARGUMENT,
        "An earlier tick is refused.");
}

// #92 with an origin: an effect that reads Owner Matrix (O = the owner, a million units out) and leaves a system's
// Emitter and Draw Matrices unconnected. The Draw Matrix is the world identity in effect terms, T(-O), exactly, so an
// engine adding O back in double puts the system at the world origin bit for bit; the simulation is unchanged.
void worldAnchored(const std::filesystem::path& folder)
{
    const auto bytes = readFile(folder / "WorldAnchored.lfxp");
    const auto rows = readFile(folder / "WorldAnchored.rows");
    require(rows.size() == 64, "Invalid Draw Matrix row ids.");
    const auto systems = systemsOf(bytes);
    auto nearHost = Host(bytes), farHost = Host(bytes);
    const double zero[3]{};
    const auto a = owner(0, false, zero), b = owner(0, false, kLbFar);
    setOwner(nearHost.value, a.data());
    setOwner(farHost.value, b.data());
    for (auto frame = 0; frame < 30; ++frame)
    {
        const auto time = frame / 60.0, delta = frame == 0 ? 0.0 : 1.0 / 60;
        check(libera_spawnable_host_advance(nearHost.value, time, delta), "Advance");
        check(libera_spawnable_host_advance(farHost.value, time, delta), "Advance");
    }
    compareParticles(nearHost, farHost, systems, "world-anchored", 30);
    double origin[3]{};
    auto fixed = std::uint32_t{};
    check(libera_spawnable_host_get_origin(farHost.value, origin, nullptr, &fixed), "Origin");
    require(fixed == 1 && origin[0] != 0 && origin[0] == static_cast<float>(origin[0]),
        "O is the owner position, rounded to binary32.");
    // Default basis: effect and host coordinates agree.
    for (auto row = 0u; row < 3; ++row)
    {
        auto value = LiberaValue{};
        check(libera_spawnable_host_root_value(farHost.value, rows.data() + row * 16, &value), "Draw Matrix row");
        const double lanes[4]{value.x, value.y, value.z, value.w};
        for (auto column = 0u; column < 3; ++column)
            require(lanes[column] == (row == column ? 1.0 : 0.0), "The world identity has no rotation or scale.");
        require(lanes[3] == -origin[row] && origin[row] + lanes[3] == 0,
            "An unconnected Draw Matrix is T(-O) exactly: the system sits at the world origin.");
    }
}

// World Position (#144 stage 5): the game writes and reads absolute positions; inside the effect the value is
// relative to O.
void worldPosition(const std::filesystem::path& folder)
{
    const auto bytes = readFile(folder / "WorldPosition.lfxp");
    auto host = Host(bytes);
    const auto start = owner(0, false, kLbFar);
    setOwner(host.value, start.data());
    const double target[3]{kLbFar[0] + 0.25, kLbFar[1] - 1.5, kLbFar[2] + 3.0 + 0.125};
    check(libera_spawnable_host_set_game_property(host.value, "target", target, 3), "World Position input");
    check(libera_spawnable_host_advance(host.value, 0, 0), "Advance");
    auto echo = false, relative = false;
    auto event = LiberaGameIoEvent{};
    auto has = std::uint32_t{};
    while (libera_spawnable_host_next_game_io_event(host.value, &event, &has) == LIBERA_OK && has)
    {
        auto name = std::array<std::uint8_t, 64>{};
        auto size = std::uint64_t{};
        check(libera_spawnable_host_copy_game_io_port_name(host.value, event.portIndex, name.data(), name.size(), &size),
            "Port name");
        const auto text = std::string(reinterpret_cast<const char*>(name.data()), size);
        if (text != "echo" && text != "relative") continue;
        require(event.width == 3, "World Position ports are Float3.");
        if (text == "echo")
        {
            echo = true;
            for (auto axis = 0; axis < 3; ++axis)
                require(event.values[axis] == target[axis], "World Position must round-trip exactly: " +
                    std::to_string(event.values[axis]) + " vs " + std::to_string(target[axis]));
        }
        if (text == "relative")
        {
            relative = true;
            require(event.values[0] == 0.25 && event.values[1] == -1.5 && event.values[2] == 0.125,
                "Inside the effect a World Position is relative to the origin.");
        }
    }
    require(echo && relative, "The World Position outputs were not published.");
}

// The World Field origin F: set and read back through the C ABI in host coordinates.
void fieldOrigin()
{
    auto world = LiberaEffectWorldHandle{};
    check(libera_effect_world_create(4, 0, &world), "Create world");
    const auto unreal = LiberaCoordinateBasis{2, 3, 1, 100};
    const double position[3]{kLbFar[0] * 100, kLbFar[1] * 100, kLbFar[2] * 100};
    double back[3]{};
    const auto set = libera_effect_world_set_field_origin(world, position, &unreal);
    const auto got = libera_effect_world_get_field_origin(world, &unreal, back);
    libera_effect_world_release(world);
    check(set, "Set field origin");
    check(got, "Field origin");
    for (auto axis = 0; axis < 3; ++axis)
        require(back[axis] == position[axis], "The World Field origin round-trips in host coordinates.");
}

void fixtures(const std::filesystem::path& root)
{
    farOrigin(root / "samples" / "CpuFountain.lfxp", false, "CpuFountain still");
    farOrigin(root / "samples" / "CpuFountain.lfxp", true, "CpuFountain moving");
    // Reads the Emitter Matrix in Spawn (a batch-bound input) with the owner moving every frame.
    farOrigin(root / "batch" / "comparison" / "engine-fountain-sim-1k.lfxp", true, "Emitter Matrix moving", {}, true);
    explicitOrigin(root / "batch" / "comparison" / "engine-fountain-sim-1k.lfxp");
    summedClock(root / "batch" / "comparison" / "engine-fountain-sim-1k.lfxp");
    worldAnchored(root / "gameio");
    // Engine Mesh Point Set: the engine hands mesh-local vertices; at a far origin the samples are the same.
    farOrigin(root / "point-set" / "engine-mesh.lfxp", true, "Point Set mesh",
        [](LiberaSpawnableHostHandle host, bool) {
            char names[512]{};
            auto size = std::uint32_t{}, count = std::uint32_t{};
            check(libera_spawnable_host_point_set_mesh_identities(host, names, sizeof(names), &size, &count),
                "Mesh identities");
            require(count > 0, "The Engine Mesh fixture names no mesh.");
            LiberaProceduralModelVertex vertices[4]{};
            vertices[1].position[0] = 1;
            vertices[2].position[1] = 1;
            vertices[3].position[0] = vertices[3].position[1] = 1;
            for (auto& vertex : vertices) { vertex.normal[2] = 1; vertex.color[0] = vertex.color[3] = 1; }
            const std::uint32_t indices[6]{0, 1, 2, 2, 1, 3};
            check(libera_spawnable_host_set_point_set_mesh(host, names, vertices, 4, indices, 6), "Mesh");
        });
    worldPosition(root / "gameio");
}
}

auto main(int argc, char** argv) -> int
{
    using namespace liberafx::large_world_tests;
    try
    {
        ticksExact();
        renderViewOrigin();
        fieldOrigin();
        if (argc > 1) fixtures(argv[1]);
        else std::cout << "Fixture checks skipped: pass the compiler fixture root.\n";
        std::cout << "Large worlds (#144 stage 5): exact ticks, Render View origin, World Field origin, far-origin "
                     "equality (still, moving, Emitter Matrix, Point Set mesh, explicit origin), a summed engine clock and World Position passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
