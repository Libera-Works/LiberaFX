// scope-draws.lfxp (#369, Tests/ScopeDrawsFixture.cs) through the C ABI: two instances of the group "Cells" at once.
//   liberafx_scope_draws_tests <scope-draws.lfxp> [--print]
// Every renderer is described for its scope (CPU sprite, model, ribbon, decal, metaball; GPU the same in the inner group;
// both sprites of the Effect node), both instances hold their own particles where the Signal placed them, Stop leaves no scope,
// and a second play gives the same particles as the first.
#include "liberafx/LiberaFX.h"
#include "../TestCheck.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace
{
using Id = std::array<std::uint8_t, 16>;
using Bytes = std::vector<std::uint8_t>;

Bytes payload(LiberaSpawnableHostHandle host, const Id& container, std::uint32_t kind)
{
    auto size = std::uint64_t{};
    const auto asked = libera_spawnable_host_copy_template_payload(host, container.data(), kind, nullptr, 0, &size);
    LIBERAFX_CHECK(asked == LIBERA_OK || asked == LIBERA_INSUFFICIENT_WORK);
    auto bytes = Bytes(size);
    if (size > 0) LIBERAFX_CHECK(libera_spawnable_host_copy_template_payload(host, container.data(), kind, bytes.data(), size, &size) == LIBERA_OK);
    return bytes;
}

struct Template
{
    std::vector<LiberaDrawInfo> draws;
    std::map<std::uint32_t, int> cpu, gpu; // renderer kind -> count
    int topologies = 0;
};

Template describe(LiberaSpawnableHostHandle host, const Id& container)
{
    auto result = Template{};
    char message[256]{};
    const auto render = payload(host, container, LIBERA_SPAWNABLE_RENDER_CONFIGURATION);
    const auto containers = payload(host, container, LIBERA_SPAWNABLE_GPU_CONTAINERS);
    const auto programs = payload(host, container, LIBERA_SPAWNABLE_GPU_PROGRAMS);
    if (!render.empty())
    {
        auto description = LiberaRenderDescriptionHandle{};
        LIBERAFX_CHECK(libera_render_describe(render.data(), render.size(), 0, 0, &description, message, sizeof(message)) == LIBERA_OK);
        auto info = LiberaRenderDescriptionInfo{};
        info.structSize = sizeof(info);
        LIBERAFX_CHECK(libera_render_description_info(description, &info) == LIBERA_OK);
        for (auto index = 0u; index < info.drawCount; ++index)
        {
            auto draw = LiberaDrawInfo{};
            draw.structSize = sizeof(draw);
            LIBERAFX_CHECK(libera_render_description_draw(description, index, &draw) == LIBERA_OK);
            result.draws.push_back(draw);
            ++result.cpu[draw.kind];
        }
        libera_render_description_destroy(description);
    }
    if (!containers.empty() || !programs.empty())
    {
        auto gpu = LiberaGpuPayloadHandle{};
        LIBERAFX_CHECK(libera_gpu_payload_read(containers.data(), containers.size(), programs.data(), programs.size(), render.data(),
                                               render.size(), 0, &gpu, message, sizeof(message)) == LIBERA_OK);
        auto info = LiberaGpuPayloadInfo{};
        info.structSize = sizeof(info);
        LIBERAFX_CHECK(libera_gpu_payload_info(gpu, &info) == LIBERA_OK);
        for (auto p = 0u; p < info.programCount; ++p)
        {
            auto program = LiberaGpuProgramInfo{};
            program.structSize = sizeof(program);
            LIBERAFX_CHECK(libera_gpu_payload_program(gpu, p, &program) == LIBERA_OK);
            result.topologies += program.topologyDrawCount;
            for (auto r = 0u; r < program.rendererCount; ++r)
            {
                auto renderer = LiberaGpuRendererInfo{};
                renderer.structSize = sizeof(renderer);
                LIBERAFX_CHECK(libera_gpu_payload_renderer(gpu, p, r, &renderer) == LIBERA_OK);
                ++result.gpu[renderer.kind];
            }
        }
        libera_gpu_payload_destroy(gpu);
    }
    return result;
}

struct Scope
{
    Id container;
    std::uint64_t instance;
};

// (draw kind, x, z) in millimetres of every particle of every scope.
using Picture = std::map<std::tuple<std::uint32_t, int, int>, int>;

std::vector<Scope> drain(LiberaSpawnableHostHandle host)
{
    auto spawned = std::vector<Scope>{};
    for (;;)
    {
        auto event = LiberaSpawnableHostEvent{};
        auto has = std::uint32_t{};
        LIBERAFX_CHECK(libera_spawnable_host_next_event(host, &event, &has) == LIBERA_OK);
        if (!has) return spawned;
        if (event.kind != LIBERA_SPAWNABLE_EVENT_SPAWN) continue;
        auto scope = Scope{{}, event.instanceId};
        std::memcpy(scope.container.data(), event.containerId, 16);
        spawned.push_back(scope);
    }
}

// Where a scope draws a particle: its position through the rows of the draw's Draw Matrix (a placed effect has its place there, #396).
std::array<double, 3> drawn(LiberaSpawnableHostHandle host, const Scope& scope, const LiberaDrawInfo& draw, const float* position)
{
    auto result = std::array<double, 3>{position[0], position[1], position[2]};
    if ((draw.flags & LIBERA_DRAW_HAS_DRAW_MATRIX) == 0) return result;
    for (auto row = 0; row < 3; ++row)
    {
        auto value = LiberaValue{};
        LIBERAFX_CHECK(libera_spawnable_host_child_value(host, scope.container.data(), scope.instance, draw.drawMatrixRows[row], &value) == LIBERA_OK);
        LIBERAFX_CHECK(value.componentCount == 4);
        result[row] = value.x * position[0] + value.y * position[1] + value.z * position[2] + value.w;
    }
    return result;
}

Picture play(LiberaSpawnableHostHandle host, const std::map<Id, Template>& templates, bool print)
{
    auto scopes = std::vector<Scope>{};
    const auto step = [&](int frame, double delta) {
        LIBERAFX_CHECK(libera_spawnable_host_advance(host, frame / 60.0, delta) == LIBERA_OK);
        for (const auto& scope : drain(host)) scopes.push_back(scope);
    };
    step(0, 0);
    LIBERAFX_CHECK(scopes.empty());
    for (const auto x : {-3.0, 3.0})
    {
        const double place[] = {x, 0, 0};
        LIBERAFX_CHECK(libera_spawnable_host_fire_game_signal_value(host, "place", LIBERA_SIGNAL_VALUE_NUMERIC, place, 3) == LIBERA_OK);
    }
    for (auto frame = 1; frame <= 5; ++frame) step(frame, 1 / 60.0);
    auto active = std::uint64_t{};
    LIBERAFX_CHECK(libera_spawnable_host_active_count(host, &active) == LIBERA_OK);
    if (print) std::printf("%zu scopes spawned, %llu run\n", scopes.size(), static_cast<unsigned long long>(active));
    // Two of each: Cells, GPU cells, the Effect node and its group.
    LIBERAFX_CHECK(scopes.size() == 8 && active == 8);
    auto picture = Picture{};
    for (const auto& scope : scopes)
        for (const auto& draw : templates.at(scope.container).draws)
        {
            if (draw.kind == LIBERA_DRAW_RIBBON) continue; // drawn from its topology
            LiberaCpuParticleSnapshot particles[8]{};
            auto count = std::uint32_t{};
            LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_read(host, scope.container.data(), scope.instance, draw.systemNodeId, 0,
                                                                          particles, nullptr, 8, &count) == LIBERA_OK);
            for (auto index = 0u; index < count; ++index)
            {
                const auto position = drawn(host, scope, draw, particles[index].position);
                if (print) std::printf("  kind %u at %.2f %.2f %.2f\n", draw.kind, position[0], position[1], position[2]);
                ++picture[{draw.kind, static_cast<int>(std::lround(position[0] * 1000)), static_cast<int>(std::lround(position[2] * 1000))}];
            }
        }
    LIBERAFX_CHECK(libera_spawnable_host_stop(host) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_active_count(host, &active) == LIBERA_OK && active == 0);
    return picture;
}
} // namespace

int main(int argc, char** argv)
{
    LIBERAFX_CHECK(argc >= 2);
    const auto print = argc > 2 && std::string(argv[2]) == "--print";
    auto file = std::ifstream(argv[1], std::ios::binary);
    LIBERAFX_CHECK(file.good());
    const auto bytes = Bytes(std::istreambuf_iterator<char>(file), {});
    const auto create = [&] {
        auto host = LiberaSpawnableHostHandle{};
        LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4u << 20, 128, 10000, &host) == LIBERA_OK);
        return host;
    };
    auto host = create();
    auto count = std::uint64_t{};
    LIBERAFX_CHECK(libera_spawnable_host_template_count(host, &count) == LIBERA_OK && count == 4);
    auto templates = std::map<Id, Template>{};
    auto cpu = std::map<std::uint32_t, int>{}, gpu = std::map<std::uint32_t, int>{};
    auto topologies = 0;
    for (auto index = std::uint64_t{}; index < count; ++index)
    {
        auto id = Id{};
        LIBERAFX_CHECK(libera_spawnable_host_template_id(host, index, id.data()) == LIBERA_OK);
        const auto& item = templates[id] = describe(host, id);
        if (print) std::printf("template %02x%02x: gpu topologies %d\n", id[0], id[1], item.topologies);
        for (const auto& [kind, number] : item.cpu) { cpu[kind] += number; if (print) std::printf("  cpu draw kind %u x%d\n", kind, number); }
        for (const auto& [kind, number] : item.gpu) { gpu[kind] += number; if (print) std::printf("  gpu renderer kind %u x%d\n", kind, number); }
        topologies += item.topologies;
    }
    // The ribbon's own system has a sprite of no size beside its ribbon.
    LIBERAFX_CHECK(cpu[LIBERA_DRAW_SPRITE] == 3 && cpu[LIBERA_DRAW_MODEL] == 1 && cpu[LIBERA_DRAW_RIBBON] == 1 &&
                   cpu[LIBERA_DRAW_DECAL] == 1 && cpu[LIBERA_DRAW_METABALL] == 1);
    LIBERAFX_CHECK(gpu[LIBERA_GPU_RENDERER_SPRITE] == 3 && gpu[LIBERA_GPU_RENDERER_MODEL] == 1 && gpu[LIBERA_GPU_RENDERER_DECAL] == 1 &&
                   gpu[LIBERA_GPU_RENDERER_METABALL] == 1);
    const auto first = play(host, templates, print);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    for (const auto x : {-4000, 2000}) // the instance's place and the CPU column at -1 m
    {
        const auto at = [&](std::uint32_t kind, int offset, int z) {
            const auto found = first.find({kind, x + offset, z});
            return found == first.end() ? 0 : found->second;
        };
        LIBERAFX_CHECK(at(LIBERA_DRAW_SPRITE, 0, 5000) == 1 && at(LIBERA_DRAW_MODEL, 0, 3000) == 1 && at(LIBERA_DRAW_DECAL, 0, -1000) == 1 &&
                       at(LIBERA_DRAW_SPRITE, 0, -5000) == 1);
        for (const auto offset : {-600, -200, 200, 600}) LIBERAFX_CHECK(at(LIBERA_DRAW_SPRITE, offset, 1000) == 1); // the ribbon's points
        for (const auto offset : {-150, 150}) LIBERAFX_CHECK(at(LIBERA_DRAW_METABALL, offset, -3000) == 1);
    }
    LIBERAFX_CHECK(first.size() == 20);
    host = create();
    LIBERAFX_CHECK(play(host, templates, false) == first);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    std::printf("scope draws: ok (%d GPU topology draws)\n", topologies);
    return 0;
}
