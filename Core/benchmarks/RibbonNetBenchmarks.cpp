// Times the CPU ribbons of a compiled package without an engine (#487): each frame it advances the host, updates every ribbon of the
// effect's root as an engine does (LbInteropAdapters.cpp), and evaluates the Render Graph of its other CPU draws.
// liberafx_ribbon_net_benchmarks <package.lfxp> [first frame] [frames] [rounds] [checksum file] [kind of ribbon, or -] [graph.lfrg]
// The checksum file gets a hash of each frame's vertices and indices, so two builds can be compared bit for bit.
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"
#include "liberafx/engine/Renderer/LbRibbonParticleValues.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace liberafx;

namespace ribbon_net_benchmarks {
using Clock = std::chrono::steady_clock;

enum Part { kLbAdvance, kLbPoints, kLbUpdate, kLbView, kLbOther, kLbPartCount };
constexpr const char* kLbNames[kLbPartCount]{"advance the host", "ribbon: read points, links only", "ribbon: whole update",
    "ribbon: again for another camera (graph and strips)", "Render Graph of the other draws"};

struct Ribbon final {
    const ribbon_adapter::Definition* definition = nullptr;
    std::unique_ptr<ribbon_adapter::Geometry> geometry;
    ribbon_adapter::HistoryScope history;
    ribbon_adapter::Geometry::Mesh view;
};

struct Other final {
    const draw::Draw* draw = nullptr;
    std::unique_ptr<RenderGraphEvaluator> evaluator;
};

static auto milliseconds(Clock::time_point start) -> double
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

static void check(bool ok, const char* what)
{
    if (ok) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::exit(3);
}

static auto hash(std::uint64_t value, const void* data, std::size_t bytes) -> std::uint64_t
{
    const auto* at = static_cast<const std::uint8_t*>(data);
    for (auto index = std::size_t{}; index < bytes; ++index) value = (value ^ at[index]) * 1099511628211ull;
    return value;
}

// Other ribbons than the package's, for the checksums: "subdivisions" (four pieces a link, on a curve), "linear" (four straight pieces),
// "cross", "loop", "wide" (thirty times as wide as the particles, so every bend is a tight one) and "broken" (in two of three frames the
// middle particle is so far away that a graph fails there and not at its first particle).
static auto variant = std::string{};

static void change(ribbon_adapter::Definition& ribbon, const char* graph)
{
    if (variant == "subdivisions" || variant == "linear") ribbon.topology.subdivisions = 4;
    if (variant == "linear") ribbon.topology.curve = LIBERA_RIBBON_CURVE_LINEAR;
    if (variant == "cross") ribbon.crossRibbon = true;
    if (variant == "loop") ribbon.loop = true;
    if (graph)
    {
        auto file = std::ifstream(graph, std::ios::binary);
        const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
        auto program = std::shared_ptr<const RenderGraphProgram>{};
        check(RenderGraphProgram::load(bytes.data(), bytes.size(), program) == Result::Ok, "load the graph");
        ribbon.renderGraph = std::move(program);
    }
    check(ribbon_adapter::validate(ribbon), "a ribbon of this kind");
}

static void change(LiberaCpuParticleSnapshot* particles, std::uint32_t count, double time)
{
    if (variant == "wide")
        for (auto index = 0u; index < count; ++index) particles[index].size[0] *= 30;
    if (variant == "broken" && count != 0 && std::lround(time * 60) % 3 != 0) std::fill_n(particles[count / 2].position, 3, std::numeric_limits<float>::max());
}

static auto hashStrip(std::uint64_t sum, const ribbon_adapter::Geometry& geometry) -> std::uint64_t
{
    const auto counts = geometry.counts();
    sum = hash(sum, &counts, sizeof counts);
    sum = hash(sum, geometry.vertices().data(), counts.vertices * sizeof(LiberaSpriteVertex));
    return hash(sum, geometry.indices().data(), counts.indices * sizeof(std::uint32_t));
}

static auto reader(const SpawnableHost& host) -> ribbon_adapter::Read
{
    return [&host](const ribbon_adapter::Id& source, double* values, std::uint8_t& width) {
        return static_cast<LiberaResult>(host.rootValue(source.data(), values, width));
    };
}

static auto update(Ribbon& ribbon, SpawnableHost& host, double time, const ribbon_adapter::Camera& camera) -> LiberaResult
{
    const auto& definition = *ribbon.definition;
    const auto scope = SpawnableScope{};
    const auto read = reader(host);
    auto particles = ribbon_adapter::ReadParticles{};
    if (definition.particles)
        particles = [&](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t capacity, std::uint32_t& written) {
            auto count = std::size_t{};
            auto* snapshots = reinterpret_cast<CpuParticleSnapshot*>(output);
            const auto result = definition.field >= 0
                ? host.cpuFieldRead(scope, static_cast<std::size_t>(definition.field), first, snapshots, nullptr, capacity, count)
                : host.cpuParticleRead(scope, definition.source.data(), first, snapshots, nullptr, capacity, count);
            written = static_cast<std::uint32_t>(count);
            change(output, written, time);
            return static_cast<LiberaResult>(result);
        };
    auto values = ribbon_adapter::ReadParticleValues{};
    if (definition.particleValues)
        values = [&](std::uint32_t first, float* output, std::uint32_t capacity, std::uint32_t& written) {
            return static_cast<LiberaResult>(ribbon_adapter::readRibbonParticleValues(host, scope, definition, first, output, capacity, written));
        };
    const auto broken = [&](std::vector<std::uint64_t>& pairs) {
        return static_cast<LiberaResult>(host.cpuBrokenLinks(scope, definition.source.data(), definition.field, definition.tear, pairs));
    };
    ribbon.geometry->setQuality(host.hostQuality());
    ribbon.history.beginUpdate();
    return ribbon.geometry->update(definition, ribbon.history, read, time, camera, particles, values, broken);
}

static auto camera(float x, float y, float z) -> ribbon_adapter::Camera
{
    auto out = ribbon_adapter::Camera{};
    out.position[0] = x; out.position[1] = y; out.position[2] = z;
    out.back[0] = 0; out.back[1] = 0; out.back[2] = 1;
    out.projection[1] = 0.87;
    out.projection[2] = 1.7777;
    return out;
}

static void play(const SpawnablePackage& package, const draw::RenderDescription& description, int first, int frames,
    double (&best)[kLbPartCount], std::FILE* sums)
{
    auto host = std::unique_ptr<SpawnableHost>{};
    check(SpawnableHost::create(package, SpawnableHostOptions{}, host) == Result::Ok, "create the host");
    auto ribbons = std::vector<Ribbon>{};
    auto others = std::vector<Other>{};
    for (const auto& draw : description.draws)
    {
        if (draw.ribbon)
        {
            auto ribbon = Ribbon{};
            ribbon.definition = &*draw.ribbon;
            ribbon.geometry = std::make_unique<ribbon_adapter::Geometry>(*draw.ribbon);
            ribbons.push_back(std::move(ribbon));
        }
        else if (draw.renderGraph)
        {
            auto other = Other{&draw, nullptr};
            check(RenderGraphEvaluator::create(draw.renderGraph, other.evaluator) == Result::Ok, "create an evaluator");
            others.push_back(std::move(other));
        }
    }
    const auto eye = camera(0, 6.5f, 25), second = camera(3, 1.7f, -6);
    constexpr double view[16]{1, 0, 0, 0, 0, 1, 0, 6.5, 0, 0, -1, 25, 0, 0, 0, 1};
    std::vector<double> times[kLbPartCount];
    auto particles = std::vector<CpuParticleSnapshot>{};
    auto points = std::vector<RenderParticle>{};
    auto outputs = std::vector<double>{};
    check(host->advance(0, 0) == Result::Ok, "advance");
    for (auto frame = 1; frame < first + frames; ++frame)
    {
        const auto time = frame / 60.0;
        double part[kLbPartCount]{};
        auto start = Clock::now();
        check(host->advance(time, 1 / 60.0) == Result::Ok, "advance");
        part[kLbAdvance] = milliseconds(start);
        auto sum = std::uint64_t{14695981039346656037ull};
        for (auto& ribbon : ribbons)
        {
            ribbon.geometry->setBuildMesh(false);
            start = Clock::now();
            check(update(ribbon, *host, time, eye) == LIBERA_OK || variant == "broken", "update without a mesh");
            part[kLbPoints] += milliseconds(start);
            // What such an update leaves for a view that sees the ribbon after all must be the strip of a whole update.
            const auto late = ribbon.geometry->pending()
                ? ribbon.geometry->buildPending(*ribbon.definition, reader(*host), eye) : LiberaResult{LIBERA_INVALID_ARGUMENT};
            const auto lateSum = late == LIBERA_OK ? hashStrip(sum, *ribbon.geometry) : 0u;
            ribbon.geometry->setBuildMesh(true);
            start = Clock::now();
            const auto result = update(ribbon, *host, time, eye);
            part[kLbUpdate] += milliseconds(start);
            const auto before = sum;
            sum = hash(sum, &result, sizeof result);
            if (result != LIBERA_OK) continue; // a graph that fails in the middle: the next frame may be right again
            check(late == LIBERA_OK && lateSum == hashStrip(before, *ribbon.geometry), "a strip built late is the strip built at once");
            sum = hashStrip(sum, *ribbon.geometry);
            start = Clock::now();
            check(ribbon.geometry->buildView(second, ribbon.view) == LIBERA_OK, "build a view");
            part[kLbView] += milliseconds(start);
            sum = hash(sum, ribbon.view.vertices.data(), ribbon.view.counts.vertices * sizeof(LiberaSpriteVertex));
            sum = hash(sum, ribbon.view.indices.data(), ribbon.view.counts.indices * sizeof(std::uint32_t));
        }
        start = Clock::now();
        for (auto& other : others)
        {
            const auto scope = SpawnableScope{};
            auto count = std::size_t{};
            particles.resize(4096);
            if (host->cpuParticleRead(scope, other.draw->systemNodeId.data(), 0, particles.data(), nullptr, particles.size(), count) != Result::Ok) continue;
            points.assign(count, RenderParticle{});
            for (auto index = std::size_t{}; index < count; ++index)
            {
                std::copy_n(particles[index].position, 3, points[index].position);
                std::copy_n(particles[index].color, 4, points[index].color);
                points[index].id = particles[index].id;
            }
            const auto slots = other.draw->renderGraph->customSlotCount();
            const auto custom = std::vector<double>(std::max<std::size_t>(slots * count, 1), .5);
            outputs.resize(count * other.draw->renderGraph->stride());
            other.evaluator->setClock({time, time, time, time, 1 / 60.0});
            other.evaluator->setView(view, eye.projection);
            check(other.evaluator->evaluate(points.data(), count, custom.data(), slots, outputs.data()) == Result::Ok, "evaluate a draw");
        }
        part[kLbOther] = milliseconds(start);
        if (sums) std::fprintf(sums, "%d %016llx\n", frame, static_cast<unsigned long long>(sum));
        if (frame < first) continue;
        for (auto index = 0; index < kLbPartCount; ++index) times[index].push_back(part[index]);
    }
    for (auto index = 0; index < kLbPartCount; ++index)
    {
        auto& values = times[index];
        std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2), values.end());
        best[index] = std::min(best[index], values[values.size() / 2]);
    }
    for (const auto& ribbon : ribbons)
        std::printf("ribbon: %u vertices, %u indices\n", ribbon.geometry->counts().vertices, ribbon.geometry->counts().indices);
}
} // namespace ribbon_net_benchmarks

int main(int argc, char** argv)
{
    using namespace ribbon_net_benchmarks;
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s <package.lfxp> [first frame] [frames] [rounds] [checksum file] [kind of ribbon, or -] [graph.lfrg]\n", argv[0]);
        return 2;
    }
    const auto first = argc > 2 ? std::max(std::atoi(argv[2]), 1) : 60, frames = argc > 3 ? std::max(std::atoi(argv[3]), 1) : 120;
    const auto rounds = argc > 4 ? std::max(std::atoi(argv[4]), 1) : 5;
    auto file = std::ifstream(argv[1], std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    auto package = SpawnablePackage{};
    check(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok, "load the package");
    auto description = draw::RenderDescription{};
    check(draw::describeRender(package.rootRenderConfiguration.data(), package.rootRenderConfiguration.size(), description) == Result::Ok, "read its renderers");
    variant = argc > 6 ? argv[6] : "-";
    for (auto& draw : description.draws)
        if (draw.ribbon) change(*draw.ribbon, argc > 7 ? argv[7] : nullptr);
    auto* sums = argc > 5 ? std::fopen(argv[5], "wb") : nullptr;
    for (const auto& draw : description.draws)
    {
        const auto& graph = draw.ribbon ? draw.ribbon->renderGraph : draw.renderGraph;
        auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
        if (!graph || RenderGraphEvaluator::create(graph, evaluator) != Result::Ok) continue;
        const auto steps = evaluator->stepCounts();
        std::printf("%s: %u steps once a call, %u once a point, %u for each %s, blocks: %s\n", draw.ribbon ? "ribbon" : "other draw", steps.once,
            steps.group, steps.particle, draw.ribbon ? "line end" : "particle", renderGraphBatchFallbackName(evaluator->batchFallback()));
    }
    double best[kLbPartCount];
    std::fill_n(best, kLbPartCount, 1e300);
    for (auto round = 0; round < rounds; ++round) play(package, description, first, frames, best, round == 0 ? sums : nullptr);
    if (sums) std::fclose(sums);
    std::printf("the middle frame of the best of %d rounds, ms\n", rounds);
    for (auto index = 0; index < kLbPartCount; ++index) std::printf("%8.3f  %s\n", best[index], kLbNames[index]);
    return 0;
}
