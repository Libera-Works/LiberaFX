// #394: what the CPU sprites of many effects cost on one thread, after the simulation and before the engine draws them: the whole
// preparation (LbCpuSpritePrepare.h) and its steps. The memory of all effects is touched once a frame, as in a game.
// Usage: sprite_prepare_benchmarks <CPU .lfxp> <effects> <warmup frames> <frames>
// Prints the shortest and the middle time of a frame, in ms and in ns for each particle: the shortest is the one that other
// programs disturb least.
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Renderer/LbCpuSpritePrepare.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace liberafx;

void check(Result result, const std::string& what)
{
    if (result != Result::Ok) throw std::runtime_error(what + ": result " + std::to_string(static_cast<int>(result)));
}

struct Row final {
    const char* name;
    std::vector<double> times;
};

template <typename Work> void time(Row& row, Work&& work)
{
    const auto start = std::chrono::steady_clock::now();
    work();
    row.times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
}
}

int main(int argc, char** argv)
{
    try {
        if (argc < 5) throw std::runtime_error("sprite_prepare_benchmarks <CPU .lfxp> <effects> <warmup frames> <frames>");
        auto stream = std::ifstream{argv[1], std::ios::binary};
        const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(stream), {}};
        const auto effects = static_cast<std::size_t>(std::stoul(argv[2]));
        const auto warmup = std::stoi(argv[3]), frames = std::stoi(argv[4]);
        auto hosts = std::vector<std::unique_ptr<SpawnableHost>>{};
        auto description = draw::RenderDescription{};
        for (auto index = std::size_t{}; index < effects; ++index) {
            auto package = SpawnablePackage{};
            check(loadSpawnablePackage(bytes.data(), bytes.size(), package), "The package does not load");
            if (index == 0) check(draw::describeRender(package.rootRenderConfiguration.data(), package.rootRenderConfiguration.size(), description),
                "The render configuration does not load");
            hosts.emplace_back();
            check(SpawnableHost::create(std::move(package), {}, hosts.back()), "The host is not made");
        }
        const auto item = std::find_if(description.draws.begin(), description.draws.end(),
            [](const auto& value) { return value.kind == draw::Kind::Sprite && value.gpuRenderGraph && value.gpuRenderGraph->program; });
        if (item == description.draws.end()) throw std::runtime_error("The effect has no CPU sprite with a GPU Render Graph.");
        const auto& program = *item->gpuRenderGraph;
        const auto customSlots = item->renderGraph ? item->renderGraph->customSlotCount() : 0u;
        auto options = EffectWorldOptions{};
        options.maximumEffects = effects;
        auto world = std::unique_ptr<EffectWorld>{};
        check(EffectWorld::create(options, world), "The world is not made");

        auto rows = std::vector<Row>{{"advance", {}}, {"prepare", {}}, {"prepare_without_bounds", {}}, {"read", {}}, {"read_pack", {}}};
        const double identity[12]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        auto draws = std::vector<CpuSpritePrepareDraw>(effects);
        auto words = std::vector<std::vector<std::uint32_t>>(effects);
        auto custom = std::vector<std::vector<float>>(effects);
        auto input = std::vector<EffectFrame>(effects);
        auto preparer = CpuSpritePreparer{};
        auto particles = std::size_t{};
        for (auto frame = 0; frame < warmup + frames; ++frame) {
            for (auto index = std::size_t{}; index < effects; ++index) input[index] = {hosts[index].get(), frame / 60.0, frame == 0 ? 0 : 1.0 / 60};
            const auto advance = [&] { check(world->advance(input.data(), input.size(), 1.0 / 60), "advance"); };
            if (frame < warmup) {
                advance();
                continue;
            }
            time(rows[0], advance);
            particles = 0;
            for (auto index = std::size_t{}; index < effects; ++index) {
                auto& draw = draws[index];
                draw = {};
                draw.host = hosts[index].get();
                std::copy(item->systemNodeId.begin(), item->systemNodeId.end(), draw.systemId);
                draw.program = &program;
                auto live = std::size_t{};
                check(draw.host->cpuParticleCount({}, draw.systemId, live), "count");
                particles += live;
                draw.count = static_cast<std::uint32_t>(live);
                draw.customSlots = customSlots;
                draw.bounds = draw.reaches = true;
                std::copy_n(identity, 12, draw.rows);
                draw.materialRandoms = true;
                words[index].resize(live * gpu::gpuParticleWords(program.particleLayout));
                custom[index].resize(live * program.customStride);
                draw.particles = words[index].data();
                draw.custom = custom[index].data();
            }
            const auto prepare = [&] {
                preparer.prepare({}, draws.data(), draws.size());
                for (const auto& draw : draws) check(draw.result, "prepare");
            };
            time(rows[1], prepare);
            for (auto& draw : draws) draw.bounds = draw.reaches = false;
            time(rows[2], prepare);
            RenderParticle block[256];
            auto written = std::size_t{};
            const auto blocks = [&](auto&& each) {
                for (auto& draw : draws)
                    for (auto first = std::size_t{}; first < draw.count; first += 256) each(draw, first);
            };
            time(rows[3], [&] { blocks([&](auto& draw, std::size_t first) {
                check(draw.host->cpuParticleReadRender({}, draw.systemId, first, block, 256, written), "read"); }); });
            if (customSlots == 0)
                time(rows[4], [&] { blocks([&](auto& draw, std::size_t first) {
                    check(draw.host->cpuParticleReadRender({}, draw.systemId, first, block, 256, written), "read");
                    check(packCpuSpriteGpuParticles(program, block, written, nullptr, 0, draw.particles + first * gpu::gpuParticleWords(program.particleLayout),
                        draw.custom + first * program.customStride), "pack"); }); });
        }
        std::cout << "effects," << effects << ",particles," << particles << ",particle_words," << gpu::gpuParticleWords(program.particleLayout) << ",custom_floats," << program.customStride << "\nstep,shortest_ms,middle_ms,shortest_ns_per_particle\n";
        for (auto& row : rows) {
            if (row.times.empty()) continue;
            std::sort(row.times.begin(), row.times.end());
            std::cout << row.name << ',' << row.times.front() << ',' << row.times[row.times.size() / 2] << ','
                      << row.times.front() * 1e6 / static_cast<double>(std::max<std::size_t>(particles, 1)) << '\n';
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
