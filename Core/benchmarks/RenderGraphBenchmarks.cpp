// Render Graph evaluation cost per particle (#151 fix 2a): blocks of 32 against one particle at a time.
// Usage: liberafx_render_graph_benchmarks <package.lfxp | graph.lfrg> [particles=16384] [repeats=50]
// A package's first draw with a Render Graph is measured. Both paths must give the same bits.
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace liberafx;

static auto readFile(const char* path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

static auto programFrom(const std::vector<std::uint8_t>& bytes, std::string_view path) -> std::shared_ptr<const RenderGraphProgram>
{
    auto program = std::shared_ptr<const RenderGraphProgram>{};
    if (path.size() > 5 && path.substr(path.size() - 5) == ".lfrg")
    {
        RenderGraphProgram::load(bytes.data(), bytes.size(), program);
        return program;
    }
    auto package = SpawnablePackage{};
    if (loadSpawnablePackage(bytes.data(), bytes.size(), package) != Result::Ok) return nullptr;
    auto configurations = std::vector<const std::vector<std::uint8_t>*>{&package.rootRenderConfiguration};
    for (const auto& item : package.templates) configurations.push_back(&item.renderConfiguration);
    for (const auto* configuration : configurations)
    {
        auto description = draw::RenderDescription{};
        if (configuration->empty() ||
            draw::describeRender(configuration->data(), configuration->size(), description) != Result::Ok)
            continue;
        for (const auto& item : description.draws)
            if (item.renderGraph) return item.renderGraph;
    }
    return nullptr;
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s <package.lfxp | graph.lfrg> [particles] [repeats]\n", argv[0]);
        return 2;
    }
    const auto count = argc > 2 ? static_cast<std::size_t>(std::strtoull(argv[2], nullptr, 10)) : std::size_t{16384};
    const auto repeats = argc > 3 ? std::atoi(argv[3]) : 50;
    const auto program = programFrom(readFile(argv[1]), argv[1]);
    if (!program)
    {
        std::fprintf(stderr, "no Render Graph in %s\n", argv[1]);
        return 3;
    }
    auto particles = std::vector<RenderParticle>(count);
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto& value = particles[index];
        const auto t = static_cast<double>(index) * 0.001;
        value.position[0] = std::sin(t) * 3;
        value.position[1] = std::cos(t) * 2;
        value.position[2] = t;
        value.velocity[0] = std::cos(t * 3);
        value.velocity[2] = 1;
        for (auto lane = 0u; lane < 4; ++lane) value.color[lane] = 0.2 + 0.1 * lane;
        value.size[0] = value.size[1] = 0.1 + 0.01 * std::sin(t);
        value.age = std::fmod(t, 2.0);
        value.life = 2;
        value.id = index;
    }
    const auto slots = std::max<std::size_t>(program->customSlotCount(), 1);
    const auto custom = std::vector<double>(slots * count, 0.5);
    constexpr double view[16]{0, 0, 1, 5, 0, 1, 0, 6, -1, 0, 0, 7, 0, 0, 0, 1};
    constexpr double projection[4]{0, 1.0471975511965976, 1.7777, 0.1};
    constexpr double identity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::vector<double> outputs[2];
    double nanoseconds[2]{};
    const char* reason = "";
    for (auto mode = 0; mode < 2; ++mode)
    {
        auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
        if (RenderGraphEvaluator::create(program, evaluator) != Result::Ok || evaluator->setView(view, projection) != Result::Ok ||
            evaluator->setContext(identity, 1) != Result::Ok)
            return 4;
        evaluator->setBatching(mode == 0);
        if (mode == 0) reason = renderGraphBatchFallbackName(evaluator->batchFallback());
        outputs[mode].assign(program->stride() * count, 0.0);
        auto best = 1e300;
        for (auto repeat = 0; repeat < repeats; ++repeat)
        {
            const auto start = std::chrono::steady_clock::now();
            if (evaluator->evaluate(particles.data(), count, custom.data(), slots, outputs[mode].data()) != Result::Ok) return 5;
            const auto elapsed = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
            best = std::min(best, elapsed);
        }
        nanoseconds[mode] = best / static_cast<double>(count);
    }
    const auto same = std::memcmp(outputs[0].data(), outputs[1].data(), outputs[0].size() * sizeof(double)) == 0;
    std::printf("particles %zu, stride %zu, batch fallback %s\n", count, static_cast<std::size_t>(program->stride()), reason);
    std::printf("blocks of 32:       %8.1f ns/particle (%.3f ms)\n", nanoseconds[0], nanoseconds[0] * count * 1e-6);
    std::printf("one at a time:      %8.1f ns/particle (%.3f ms)\n", nanoseconds[1], nanoseconds[1] * count * 1e-6);
    std::printf("speed-up %.2fx, bit-identical %s\n", nanoseconds[1] / nanoseconds[0], same ? "yes" : "NO");
    return same ? 0 : 6;
}
