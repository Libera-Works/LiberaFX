// Read-backs through the C ABI (liberafx/Readbacks.h). Without arguments: the calls. With the directory of the compiled packages: the settings that
// Core reads from a package give the list that they gave when an engine copied them, and a host plays with what the test, as the engine, gives back.
#include "../TestCheck.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Fields/LbFluid3D.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <thread>
#include <vector>

namespace interop_readback_tests {
using namespace liberafx;
constexpr double kLbIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

auto readFile(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    return {std::istreambuf_iterator<char>(file), {}};
}

void calls()
{
    LIBERAFX_CHECK(libera_effect_world_give(0, 0, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_effect_world_give(12345, 1, nullptr, 0) == LIBERA_INVALID_HANDLE);
    auto world = LiberaEffectWorldHandle{};
    LIBERAFX_CHECK(libera_effect_world_create(4, 0, &world) == LIBERA_OK);
    auto readback = LiberaReadbackHandle{};
    LIBERAFX_CHECK(libera_readback_create(world, 0, &readback) == LIBERA_INVALID_ARGUMENT && !readback);
    LIBERAFX_CHECK(libera_readback_create(12345, 8, &readback) == LIBERA_INVALID_HANDLE && !readback);
    LIBERAFX_CHECK(libera_readback_create(world, 8, &readback) == LIBERA_OK && readback);
    auto tag = 0u, latency = 0u, fresh = 9u;
    double stamp[16]{}, back[16]{};
    stamp[15] = 4.5;
    std::uint64_t value = 0;
    LIBERAFX_CHECK(libera_readback_ask(readback, 2, stamp, &tag) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_readback_ask(readback, 0, stamp, &tag) == LIBERA_OK && tag == 0);
    LIBERAFX_CHECK(libera_readback_ask(readback, 1, stamp, &tag) == LIBERA_OK && tag != 0);
    LIBERAFX_CHECK(libera_readback_consume(readback, &value, 8, back, &latency, &fresh) == LIBERA_OK && fresh == 0);
    LIBERAFX_CHECK(libera_readback_consume(readback, &value, 7, back, &latency, &fresh) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_effect_world_give(0, tag, "12345678", 8) == LIBERA_INVALID_ARGUMENT); // another table
    // Any thread, also not the world's.
    const auto give = [&] { LIBERAFX_CHECK(libera_effect_world_give(world, tag, "12345678", 8) == LIBERA_OK); };
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__) // the build for the web cannot start a thread
    std::thread(give).join();
#else
    std::puts("left out: the give on another thread, it comes from this one. The build for the web cannot start a thread");
    give();
#endif
    LIBERAFX_CHECK(libera_readback_consume(readback, &value, 8, back, &latency, &fresh) == LIBERA_OK && fresh == 1 && back[15] == 4.5);
    LIBERAFX_CHECK(std::memcmp(&value, "12345678", 8) == 0);
    LIBERAFX_CHECK(libera_readback_ask(readback, 1, nullptr, &tag) == LIBERA_OK && libera_readback_forget(readback) == LIBERA_OK);
    LIBERAFX_CHECK(libera_effect_world_give(world, tag, "12345678", 8) == LIBERA_OK);
    LIBERAFX_CHECK(libera_readback_consume(readback, &value, 8, back, &latency, &fresh) == LIBERA_OK && fresh == 0);
    LIBERAFX_CHECK(libera_readback_ask(readback, 1, nullptr, &tag) == LIBERA_OK && tag != 0);
    libera_readback_release(readback);
    LIBERAFX_CHECK(libera_effect_world_give(world, tag, "12345678", 8) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_effect_world_release(world) == LIBERA_OK);
    LIBERAFX_CHECK(libera_effect_world_give(world, tag, "12345678", 8) == LIBERA_INVALID_HANDLE);
    libera_readback_release(nullptr);
    libera_gpu_source_release(nullptr);
    LIBERAFX_CHECK(libera_gpu_source_place(nullptr, kLbIdentity) == LIBERA_INVALID_HANDLE);

    // The next picture of a camera has the constants of a view that the engine filled.
    auto view = LiberaFakeLightView{};
    view.structSize = sizeof view;
    view.width = 1280;
    view.height = 720;
    view.pictureLight = view.clipUp = 1;
    const double projection[16] = {1, 0, 0.5, 0, 0, 2, 0.25, 0, 0, 0, 0, 0.1, 0, 0, 1, 0};
    float constants[20]{}, expected[20]{};
    auto draw = 9u;
    LIBERAFX_CHECK(libera_fake_light_next(7, 1, 0.5, 0, projection, &view, constants, &draw) == LIBERA_OK && draw == 0);
    LIBERAFX_CHECK(libera_fake_light_next(7, 1, 0.5, 1, projection, &view, constants, &draw) == LIBERA_OK && draw == 1);
    LIBERAFX_CHECK(view.step == 2 && libera_fake_light_used(7) == 0.5 && view.orthographic == 0 && view.scale[1] == 2 && view.shift[0] == 0.5);
    LIBERAFX_CHECK(libera_fake_light_constants(&view, expected) == LIBERA_OK && std::memcmp(constants, expected, sizeof expected) == 0);
    LIBERAFX_CHECK(libera_fake_light_next(7, 2, 0.5, 0, nullptr, nullptr, nullptr, &draw) == LIBERA_OK && draw == 0 && libera_fake_light_used(7) == 0); // it sees none
    LIBERAFX_CHECK(libera_fake_light_next(7, 2, 0.5, 1, nullptr, &view, constants, &draw) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_fake_light_next(0, 1, 0.5, 1, projection, &view, constants, &draw) == LIBERA_INVALID_ARGUMENT);
}

// A list as bytes, to compare two.
struct Made final
{
    std::vector<std::uint8_t> data;
    std::vector<LiberaGpuWorkResource> resources;
    std::vector<LiberaGpuWorkDispatch> dispatches;
    std::vector<LiberaGpuWorkReadback> readbacks;
    auto same(const Made& other) const -> bool
    {
        const auto equal = [](const auto& left, const auto& right) {
            return left.size() == right.size() && (left.empty() || std::memcmp(left.data(), right.data(), left.size() * sizeof left[0]) == 0);
        };
        return equal(data, other.data) && equal(resources, other.resources) && equal(dispatches, other.dispatches);
    }
};

struct Lists final
{
    LiberaGpuWorkHandle work = 0;
    Lists() { LIBERAFX_CHECK(libera_gpu_work_create(&work) == LIBERA_OK); }
    ~Lists() { (void)libera_gpu_work_release(work); }
    auto make(const std::function<void(LiberaGpuWorkInputs&)>& fill) const -> Made
    {
        auto inputs = LiberaGpuWorkInputs{};
        inputs.structSize = sizeof inputs;
        fill(inputs);
        auto list = LiberaGpuWorkList{};
        list.structSize = sizeof list;
        LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK);
        return {{list.data, list.data + list.dataSize}, {list.resources, list.resources + list.resourceCount},
            {list.dispatches, list.dispatches + list.dispatchCount}, {list.readbacks, list.readbacks + list.readbackCount}};
    }
};

// A list that is refused only after its sources were in it: the parameters have no usable pass. The engine gets nothing of it.
void refusedLate(const Lists& lists, const std::function<void(LiberaGpuWorkInputs&)>& fill)
{
    auto parameters = LiberaGpuWorkParameters{};
    parameters.structSize = sizeof parameters;
    parameters.sort = LIBERA_GPU_WORK_UNBOUND;
    auto inputs = LiberaGpuWorkInputs{};
    inputs.structSize = sizeof inputs;
    inputs.parametersCount = 1;
    inputs.parameters = &parameters;
    fill(inputs);
    auto list = LiberaGpuWorkList{};
    list.structSize = sizeof list;
    LIBERAFX_CHECK(libera_gpu_work_make(lists.work, &inputs, &list) == LIBERA_INVALID_ARGUMENT && list.readbackCount == 0 && list.resourceCount == 0);
}

// ---- The settings of a package ----

auto copied(const gpu_payload::Constraints& from, const gpu_payload::Program& program) -> LiberaGpuWorkConstraint
{
    auto out = LiberaGpuWorkConstraint{};
    out.iterations = from.iterations;
    out.substeps = from.substeps;
    out.idOffset = from.idOffset;
    out.prevOffset = from.prevOffset;
    out.restOffset = from.restOffset;
    out.invMassOffset = from.invMassOffset;
    out.linkOffset = from.linkOffset;
    out.restScaleOffset = from.restScaleOffset;
    out.tensionOffset = from.tensionOffset;
    out.shapeCount = from.shapeCount;
    out.compliance = from.compliance;
    out.bendCompliance = from.bendCompliance;
    out.damping = from.damping;
    out.breakStretch = from.breakStretch;
    out.collideRadius = from.collideRadius;
    out.collideFriction = from.collideFriction;
    out.tetherLength = from.tetherLength;
    for (const auto& set : program.pointSetPublishes)
        if (set.events == gpu_point_set::kLbEventLinks) out.breakEvents = program.capacity * 2;
    return out;
}

auto copied(const gpu_payload::TopologyDraw& from, std::uint32_t capacity) -> LiberaGpuWorkTopology
{
    auto out = LiberaGpuWorkTopology{};
    out.builtCapacity = from.builtCapacity(capacity);
    out.rule = static_cast<std::uint32_t>(from.rule);
    out.metric = from.metric;
    out.falloff = from.falloff;
    out.aggregate = from.aggregate;
    out.passes = from.passes;
    out.includeSelf = from.includeSelf;
    out.links = from.links;
    out.trailPoints = from.trailPoints;
    out.maxNeighbors = from.maxNeighbors;
    out.subdivisions = from.subdivisions;
    out.curve = from.curve;
    out.crossRibbon = from.crossRibbon;
    out.loop = from.loop;
    out.valueRows = from.valueRows;
    out.uvMode = from.uvMode;
    out.joinGroup = from.joinGroup;
    out.maxAge = from.maxAge;
    out.minDistance = from.minDistance;
    out.maxSegment = from.maxSegment;
    out.maxLength = from.maxLength;
    out.tailWidth = from.tailWidth;
    out.tailAlpha = from.tailAlpha;
    out.radius = from.radius;
    out.maxDistance = from.maxDistance;
    out.blendWeight = from.blendWeight;
    out.filterLength = from.filterLength;
    std::copy(from.uv.begin(), from.uv.end(), out.uv);
    std::copy(from.center.begin(), from.center.end(), out.center);
    out.pointValues = from.pointValues.data();
    out.pointValueCount = static_cast<std::uint32_t>(from.pointValues.size());
    if (!from.custom) return out;
    const auto& custom = *from.custom;
    out.customRegisters = custom.registers;
    out.customStride = custom.stride;
    out.customLinkTo = custom.linkTo;
    out.customWidth = custom.width;
    out.customColor = custom.color;
    out.customWrap = custom.wrap;
    out.customInputCount = static_cast<std::uint32_t>(custom.inputs.size());
    out.customInputs = custom.inputs.empty() ? nullptr : custom.inputs.front().data();
    return out;
}

void settings(const std::filesystem::path& directory)
{
    const auto lists = Lists{};
    auto constraints = 0, topologies = 0, customs = 0, broken = 0;
    for (const auto* folder : {"topo", "constraint", "gpu-constraint", "point-set", "samples"})
        for (const auto& file : std::filesystem::directory_iterator(directory / folder))
        {
            if (file.path().extension() != ".lfxp") continue;
            const auto bytes = readFile(file.path());
            auto package = SpawnablePackage{};
            if (loadSpawnablePackage(bytes.data(), bytes.size(), package) != Result::Ok || package.rootGpuBlock.empty()) continue;
            auto scope = gpu_payload::ScopePayload{};
            const auto source = gpu_payload::ScopeSource{package.rootGpuBlock.data(), package.rootGpuBlock.size(),
                package.rootRenderConfiguration.data(), package.rootRenderConfiguration.size()};
            if (gpu_payload::readGpuPayload(source, scope) != Result::Ok) continue;
            auto payload = LiberaGpuPayloadHandle{};
            LIBERAFX_CHECK(libera_gpu_payload_read(source.gpu, source.gpuBytes, source.renderConfiguration, source.renderConfigurationBytes, 0,
                &payload, nullptr, 0) == LIBERA_OK);
            for (auto index = 0u; index < scope.programs.size(); ++index)
            {
                const auto& program = scope.programs[index];
                for (auto at = 0u; at < program.constraints.size(); ++at)
                    for (const auto pass : {0u, 1u, 2u})
                    {
                        const auto step = [&](LiberaGpuWorkConstraint item) {
                            item.structSize = sizeof item;
                            item.pass = pass;
                            item.constraint = at;
                            item.particles = 0, item.positions = 1, item.links = 2, item.noPoints = 3, item.noWords = 4, item.events = 5;
                            item.shapes = program.constraints[at].shapeCount ? 6 : LIBERA_GPU_WORK_UNBOUND;
                            item.capacity = program.capacity;
                            item.spawnTotal = item.spawnCount = 3;
                            item.deltaTime = 1.0f / 60;
                            item.particleLayout = program.particleLayout;
                            return lists.make([&](auto& inputs) { inputs.constraintCount = 1, inputs.constraints = &item; });
                        };
                        auto named = LiberaGpuWorkConstraint{};
                        named.payload = payload;
                        named.program = index;
                        const auto hand = copied(program.constraints[at], program);
                        const auto made = step(named);
                        LIBERAFX_CHECK(!made.dispatches.empty() || pass == 1);
                        LIBERAFX_CHECK(made.same(step(hand)));
                        broken += hand.breakEvents != 0;
                        ++constraints;
                    }
                for (auto at = 0u; at < program.topologyDraws.size(); ++at)
                {
                    const auto& draw = program.topologyDraws[at];
                    const auto step = [&](LiberaGpuWorkTopology item) {
                        item.structSize = sizeof item;
                        item.capacity = program.capacity;
                        item.particleLayout = program.particleLayout;
                        item.time = 2;
                        item.width = 0.25f;
                        item.tint[0] = 0.5f;
                        item.toEffect[0] = item.toEffect[5] = item.toEffect[10] = 1;
                        item.customProgram = draw.custom ? 20 : LIBERA_GPU_WORK_UNBOUND;
                        auto next = 0u;
                        for (auto* buffer : {&item.particles, &item.drawn, &item.pointRows, &item.history, &item.meta, &item.points, &item.segments,
                                 &item.counters, &item.drawnPoints, &item.drawnSegments, &item.drawnCounters, &item.starts, &item.ranks, &item.outputs})
                            *buffer = next++;
                        auto sizes = LiberaGpuWorkTopologySizes{};
                        sizes.structSize = sizeof sizes;
                        LIBERAFX_CHECK(libera_gpu_work_topology_sizes(&item, &sizes) == LIBERA_OK);
                        auto made = lists.make([&](auto& inputs) { inputs.topologyCount = 1, inputs.topologies = &item; });
                        const auto* raw = reinterpret_cast<const std::uint8_t*>(&sizes);
                        made.data.insert(made.data.end(), raw, raw + sizeof sizes);
                        return made;
                    };
                    auto named = LiberaGpuWorkTopology{};
                    named.payload = payload;
                    named.program = index;
                    named.draw = at;
                    const auto made = step(named);
                    LIBERAFX_CHECK(!made.dispatches.empty() && made.same(step(copied(draw, program.capacity))));
                    customs += draw.custom ? 1 : 0;
                    ++topologies;
                    named.structSize = sizeof named;
                    named.draw = static_cast<std::uint32_t>(program.topologyDraws.size());
                    auto sizes = LiberaGpuWorkTopologySizes{};
                    sizes.structSize = sizeof sizes;
                    LIBERAFX_CHECK(libera_gpu_work_topology_sizes(&named, &sizes) == LIBERA_INVALID_ARGUMENT);
                }
            }
            libera_gpu_payload_destroy(payload);
        }
    std::printf("settings: %d constraint passes (%d with broken links), %d topologies (%d custom)\n", constraints, broken, topologies, customs);
    LIBERAFX_CHECK(constraints > 0 && broken > 0 && topologies > 0 && customs > 0);
}

// ---- A host that plays ----

struct Play final
{
    LiberaSpawnableHostHandle host = 0;
    LiberaGpuPayloadHandle payload = nullptr;
    LiberaGpuProgramInfo program{};
    std::uint64_t serial = 0;
    int frames = 0;

    explicit Play(const std::filesystem::path& path)
    {
        const auto bytes = readFile(path);
        LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4 * 1024 * 1024, 1024, 10000, &host) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_gpu_payload(host, 0, 0, &payload, nullptr, 0) == LIBERA_OK && payload);
        quality(3);
        (void)libera_spawnable_host_set_owner_matrix(host, kLbIdentity); // some read none
    }
    ~Play()
    {
        libera_gpu_payload_destroy(payload);
        (void)libera_spawnable_host_release(host);
    }
    void quality(std::uint8_t tier) { LIBERAFX_CHECK(libera_spawnable_host_set_quality(host, 1, tier, 1, ++serial) == LIBERA_OK); }
    void advance()
    {
        LIBERAFX_CHECK(libera_spawnable_host_advance(host, frames / 30.0, frames ? 1 / 30.0 : 0) == LIBERA_OK);
        ++frames;
    }
    auto source(std::uint32_t kind, std::uint32_t owner = LIBERA_GPU_SOURCE_OF_PROGRAM, std::uint32_t index = 0, std::uint32_t entry = 0,
        LiberaEffectWorldHandle world = 0) const -> LiberaGpuSourceHandle
    {
        auto input = LiberaGpuSourceInput{};
        input.structSize = sizeof input;
        input.kind = kind;
        input.owner = owner;
        input.payload = payload;
        input.index = index;
        input.entry = entry;
        auto out = LiberaGpuSourceHandle{};
        const auto result = libera_gpu_source_create(world, host, &input, &out);
        LIBERAFX_CHECK((result == LIBERA_OK) == (out != nullptr) && (out || result == LIBERA_INVALID_ARGUMENT));
        return out;
    }
    void publish() const { LIBERAFX_CHECK(libera_spawnable_host_publish_gpu_sources(host) == LIBERA_OK); }
    auto sample(double x, double y, double z, std::uint32_t field = 0) const -> std::array<double, 8>
    {
        const double at[3] = {x, y, z};
        auto out = std::array<double, 8>{};
        LIBERAFX_CHECK(libera_spawnable_host_world_field_sample(host, field, at, 1, out.data()) == LIBERA_OK);
        return out;
    }
};

auto stateOf(LiberaGpuSourceHandle source) -> LiberaGpuSourceState
{
    auto out = LiberaGpuSourceState{};
    out.structSize = sizeof out;
    LIBERAFX_CHECK(libera_gpu_source_state(source, &out) == LIBERA_OK);
    return out;
}

// The points of a system: the Field is the one that the points give when they are handed over by hand, and off again when the system stops.
void points(const std::filesystem::path& directory)
{
    const auto lists = Lists{};
    auto play = Play{directory / "wf/particles-stop-points.lfxp"}, hand = Play{directory / "wf/particles-stop-points.lfxp"};
    LIBERAFX_CHECK(!play.source(LIBERA_GPU_SOURCE_POINT_SET) && !play.source(LIBERA_GPU_SOURCE_POINTS, LIBERA_GPU_SOURCE_OF_PROGRAM, 5));
    LIBERAFX_CHECK(!play.source(LIBERA_GPU_SOURCE_POINTS, LIBERA_GPU_SOURCE_OF_FLUID3D));
    auto* source = play.source(LIBERA_GPU_SOURCE_POINTS);
    LIBERAFX_CHECK(source);
    double moved[16];
    std::copy_n(kLbIdentity, 16, moved);
    moved[3] = 0.5;
    LIBERAFX_CHECK(libera_gpu_source_place(source, moved) == LIBERA_OK);
    const auto list = [&] {
        auto item = LiberaGpuWorkFieldReduce{};
        item.structSize = sizeof item;
        item.particles = 3;
        item.count = 100;
        item.particleLayout = 67;
        item.source = source;
        return lists.make([&](auto& inputs) { inputs.reduceCount = 1, inputs.reduces = &item; });
    };
    LIBERAFX_CHECK(list().dispatches.empty()); // not registered yet
    const char* tags[] = {"Ki"};
    const double none[3] = {0, 0, 0}, at[3] = {(0.5 + 0.5 / 1024) * 0.5, (0.5 / 1024) * 0.5, (0.5 / 1024) * 0.5};
    const std::uint64_t id[] = {512u | 512u << 10 | 512u << 20};
    const auto byHand = [&](const double* place, std::uint32_t count) {
        LIBERAFX_CHECK(libera_spawnable_host_set_gpu_field_source(hand.host, 7, tags, 1, place, id, count) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_set_gpu_field_source_draw_matrix(hand.host, 7, moved) == LIBERA_OK);
    };
    play.publish();
    byHand(none, 0);
    play.advance();
    hand.advance();
    play.publish();
    LIBERAFX_CHECK(stateOf(source).readers == LIBERA_FLUID_READ_BY_CPU);
    const auto empty = play.sample(0.5, 0, 0);
    LIBERAFX_CHECK(empty == hand.sample(0.5, 0, 0));
    for (auto index = 0; index < 4; ++index) // more than may be on their way
    {
        auto item = LiberaGpuWorkFieldReduce{};
        item.structSize = sizeof item;
        item.particles = 3;
        item.count = 100;
        item.particleLayout = 67;
        item.source = source;
        refusedLate(lists, [&](auto& inputs) { inputs.reduceCount = 1, inputs.reduces = &item; });
        LIBERAFX_CHECK(stateOf(source).pending == 0);
    }
    auto undone = 0u;
    LIBERAFX_CHECK(libera_gpu_source_take_lost(source, &undone) == LIBERA_OK && undone == 1);
    const auto made = list();
    LIBERAFX_CHECK(made.dispatches.size() == 1 && made.readbacks.size() == 1 && made.readbacks[0].tag != 0 && stateOf(source).pending == 1);
    const auto& table = made.resources[made.readbacks[0].resource];
    LIBERAFX_CHECK(table.external == LIBERA_GPU_WORK_UNBOUND && table.clear == 1 && table.stride * table.count == made.readbacks[0].bytes);
    // One particle, half a cell of 0.5 from the origin.
    auto words = std::vector<std::uint32_t>(made.readbacks[0].bytes / 4);
    words[4] = static_cast<std::uint32_t>(id[0]) + 1;
    words[5] = 1;
    words[6] = 512;
    LIBERAFX_CHECK(libera_effect_world_give(0, made.readbacks[0].tag, words.data(), made.readbacks[0].bytes) == LIBERA_OK);
    play.publish();
    byHand(at, 1);
    play.advance();
    hand.advance();
    const auto filled = play.sample(0.5, 0, 0);
    LIBERAFX_CHECK(filled != empty && filled == hand.sample(0.5, 0, 0));
    // Lost, and then the system stops: the points go, and nothing is asked for.
    play.publish();
    LIBERAFX_CHECK(libera_effect_world_give(0, list().readbacks.at(0).tag, nullptr, 0) == LIBERA_OK);
    auto lost = 0u;
    LIBERAFX_CHECK(libera_gpu_source_take_lost(source, &lost) == LIBERA_OK && lost == 1);
    play.publish();
    play.advance();
    hand.advance();
    LIBERAFX_CHECK(play.sample(0.5, 0, 0) == hand.sample(0.5, 0, 0)); // what was there stays
    const auto late = list().readbacks.at(0); // of the run that stops now
    for (auto* host : {&play, &hand})
    {
        host->quality(0);
        host->advance();
    }
    play.publish();
    LIBERAFX_CHECK(stateOf(source).readers == 0 && list().dispatches.empty());
    const auto stays = hand.sample(0.5, 0, 0);
    byHand(none, 0);
    play.advance();
    hand.advance();
    const auto gone = play.sample(0.5, 0, 0); // only the effect's own CPU particle is left
    LIBERAFX_CHECK(gone == hand.sample(0.5, 0, 0) && gone != stays && gone != filled);
    // It runs again before the last read-back of the old run is here: that one is dropped, and a new one is taken.
    for (auto* host : {&play, &hand})
    {
        host->quality(3);
        host->advance();
    }
    play.publish();
    LIBERAFX_CHECK(stateOf(source).readers == LIBERA_FLUID_READ_BY_CPU);
    LIBERAFX_CHECK(libera_effect_world_give(0, late.tag, words.data(), late.bytes) == LIBERA_OK);
    play.publish();
    play.advance();
    hand.advance();
    LIBERAFX_CHECK(play.sample(0.5, 0, 0) == hand.sample(0.5, 0, 0));
    play.publish();
    LIBERAFX_CHECK(libera_effect_world_give(0, list().readbacks.at(0).tag, words.data(), late.bytes) == LIBERA_OK);
    play.publish();
    byHand(at, 1);
    play.advance();
    hand.advance();
    LIBERAFX_CHECK(play.sample(0.5, 0, 0) == hand.sample(0.5, 0, 0) && play.sample(0.5, 0, 0) != gone);
    libera_gpu_source_release(source);
    play.publish();
    play.advance();
}

void grid(const std::filesystem::path& directory)
{
    const auto lists = Lists{};
    auto play = Play{directory / "wf/particles-stop-grid.lfxp"};
    auto* source = play.source(LIBERA_GPU_SOURCE_PARTICLE_GRID);
    LIBERAFX_CHECK(source && !play.source(LIBERA_GPU_SOURCE_PARTICLE_GRID, LIBERA_GPU_SOURCE_OF_PROGRAM, 0, 1));
    LIBERAFX_CHECK(libera_gpu_source_place(source, kLbIdentity) == LIBERA_OK);
    const auto list = [&] {
        auto item = LiberaGpuWorkFieldGather{};
        item.structSize = sizeof item;
        item.particles = 3;
        item.count = 100;
        item.particleLayout = 67;
        item.source = source;
        return lists.make([&](auto& inputs) { inputs.gatherCount = 1, inputs.gathers = &item; });
    };
    auto wrong = LiberaGpuWorkFieldReduce{}; // a grid is no points
    wrong.structSize = sizeof wrong;
    wrong.count = 100;
    wrong.particleLayout = 67;
    wrong.source = source;
    auto inputs = LiberaGpuWorkInputs{};
    inputs.structSize = sizeof inputs;
    inputs.reduceCount = 1;
    inputs.reduces = &wrong;
    auto refused = LiberaGpuWorkList{};
    refused.structSize = sizeof refused;
    LIBERAFX_CHECK(libera_gpu_work_make(lists.work, &inputs, &refused) == LIBERA_INVALID_ARGUMENT && refused.dispatchCount == 0);
    play.publish();
    play.advance();
    play.publish();
    const auto empty = play.sample(0, 0, 0);
    const auto made = list();
    LIBERAFX_CHECK(made.dispatches.size() == 2 && made.readbacks.size() == 1 && made.readbacks[0].bytes % 16 == 0);
    auto words = std::vector<std::uint32_t>(made.readbacks[0].bytes / 4);
    for (auto cell = std::size_t{}; cell < words.size(); cell += 4) words[cell] = 32768 * 2;
    LIBERAFX_CHECK(libera_effect_world_give(0, made.readbacks[0].tag, words.data(), made.readbacks[0].bytes) == LIBERA_OK);
    play.publish();
    play.advance();
    LIBERAFX_CHECK(play.sample(0, 0, 0)[3] > empty[3]);
    const auto late = list().readbacks.at(0); // of the run that stops now
    play.quality(0);
    play.advance();
    play.publish();
    LIBERAFX_CHECK(stateOf(source).readers == 0 && list().dispatches.empty());
    play.advance();
    LIBERAFX_CHECK(play.sample(0, 0, 0) == empty);
    play.quality(3);
    play.advance();
    play.publish();
    LIBERAFX_CHECK(stateOf(source).readers == LIBERA_FLUID_READ_BY_CPU);
    LIBERAFX_CHECK(libera_effect_world_give(0, late.tag, words.data(), late.bytes) == LIBERA_OK);
    play.publish();
    play.advance();
    LIBERAFX_CHECK(play.sample(0, 0, 0) == empty);
    libera_gpu_source_release(source);
    play.publish();
}

void sets(const std::filesystem::path& directory)
{
    const auto lists = Lists{};
    auto play = Play{directory / "wf/particles-stop-sets.lfxp"};
    auto found = 0;
    for (auto program = 0u; program < 4; ++program)
        for (auto entry = 0u; entry < 4; ++entry)
        {
            auto* source = play.source(LIBERA_GPU_SOURCE_POINT_SET, LIBERA_GPU_SOURCE_OF_PROGRAM, program, entry);
            if (!source) continue;
            ++found;
            const auto list = [&](std::uint32_t last) {
                auto item = LiberaGpuWorkPointSet{};
                item.structSize = sizeof item;
                item.particles = 0, item.points = 1, item.segments = 2, item.counters = 3, item.region = 4, item.scratch = 5;
                item.particleLayout = 67;
                item.last = last;
                item.source = source;
                return lists.make([&](auto& inputs) { inputs.pointSetCount = 1, inputs.pointSets = &item; });
            };
            play.quality(3);
            play.advance();
            play.publish();
            LIBERAFX_CHECK(stateOf(source).readers == LIBERA_FLUID_READ_BY_CPU);
            LIBERAFX_CHECK(!list(0).dispatches.empty() && list(0).readbacks.empty()); // for the readers on the GPU, in every step
            const auto made = list(1);
            LIBERAFX_CHECK(made.readbacks.size() == 1 && made.resources[made.readbacks[0].resource].external == 4);
            // A region of the wrong shape is refused by the host and reported by the publish; the next one is taken.
            auto words = std::vector<std::uint32_t>(made.readbacks[0].bytes / 4);
            LIBERAFX_CHECK(libera_effect_world_give(0, made.readbacks[0].tag, words.data(), made.readbacks[0].bytes) == LIBERA_OK);
            LIBERAFX_CHECK(libera_spawnable_host_publish_gpu_sources(play.host) != LIBERA_OK);
            play.publish();
            // Stopped: the region is cleared once, the CPU has an empty set (its header is Core's), and nothing is read back.
            play.quality(0);
            play.advance();
            play.publish();
            for (auto index = 0; index < 4; ++index)
            {
                auto item = LiberaGpuWorkPointSet{};
                item.structSize = sizeof item;
                item.particles = 0, item.points = 1, item.segments = 2, item.counters = 3, item.region = 4, item.scratch = 5;
                item.particleLayout = 67;
                item.last = 1;
                item.source = source;
                refusedLate(lists, [&](auto& inputs) { inputs.pointSetCount = 1, inputs.pointSets = &item; });
            }
            const auto stopped = list(1); // the region still waits to be cleared
            LIBERAFX_CHECK(stopped.dispatches.empty() && stopped.readbacks.empty() && stopped.resources.size() == 1 && stopped.resources[0].clear == 1);
            LIBERAFX_CHECK(list(1).resources.empty() && stateOf(source).readers == 0);
            libera_gpu_source_release(source);
            play.publish();
        }
    LIBERAFX_CHECK(found == 3);
}

// The grids of two fluids: the id for the readers on the GPU, and the cells for those on the CPU.
void fluids(const std::filesystem::path& directory)
{
    auto play = Play{directory / "wf/fluid-stop-grid.lfxp"};
    LiberaGpuSourceHandle sources[2] = {play.source(LIBERA_GPU_SOURCE_FLUID_GRID, LIBERA_GPU_SOURCE_OF_FLUID2D),
        play.source(LIBERA_GPU_SOURCE_FLUID_GRID, LIBERA_GPU_SOURCE_OF_FLUID3D)};
    LIBERAFX_CHECK(sources[0] && sources[1] && stateOf(sources[0]).grid == 0);
    play.publish();
    play.advance();
    play.publish();
    LIBERAFX_CHECK(stateOf(sources[0]).grid != 0 && stateOf(sources[1]).grid != 0 && stateOf(sources[0]).grid != stateOf(sources[1]).grid);
    for (auto* source : sources) LIBERAFX_CHECK(stateOf(source).readers & LIBERA_FLUID_READ_BY_CPU);

    const auto lists = Lists{};
    auto core = gpu::Fluid2DSettings{};
    auto settings = LiberaFluid2DSettings{};
    settings.structSize = sizeof settings;
    std::memcpy(&settings.version, &core, sizeof core); // LbInteropFluid.cpp checks the layout
    std::memset(settings.reserved0, 0, sizeof settings.reserved0);
    auto state = LiberaGpuWorkFluid2DState{};
    const auto step = [&](double delta) {
        auto item = LiberaGpuWorkFluid2D{};
        item.structSize = sizeof item;
        item.settings = &settings;
        item.state = &state;
        item.delta = delta;
        for (auto axis = 0; axis < 4; ++axis) item.domainToEffect[axis * 5] = 1;
        for (auto field = 0u; field < 7; ++field) item.fields[field] = field;
        item.dye = 7, item.raw = 8, item.color = 9;
        item.worldFields = item.sourceMap = LIBERA_GPU_WORK_UNBOUND;
        item.gridSource = sources[0];
        auto made = lists.make([&](auto& inputs) { inputs.fluid2DCount = 1, inputs.fluid2Ds = &item; });
        LIBERAFX_CHECK(item.valid == 1);
        return made;
    };
    auto made = step(1.0 / 60);
    LIBERAFX_CHECK(made.readbacks.size() == 1 && made.readbacks[0].tag != 0 && stateOf(sources[0]).pending == 1);
    // No time passes: no entry, and the tag is not on its way for ever.
    LIBERAFX_CHECK(step(0).readbacks.empty() && stateOf(sources[0]).pending == 1);
    // What arrives fills the grid of the Field.
    const auto empty = play.sample(0, 0, 0);
    auto dense = std::vector<float>(made.readbacks[0].bytes / 4);
    for (auto cell = std::size_t{}; cell < dense.size(); cell += 4)
    {
        dense[cell] = 3;
        dense[cell + 3] = gpu::packFluidCell({1, 0});
    }
    LIBERAFX_CHECK(libera_effect_world_give(0, made.readbacks[0].tag, dense.data(), made.readbacks[0].bytes) == LIBERA_OK);
    play.publish();
    play.advance();
    LIBERAFX_CHECK(play.sample(0, 0, 0) != empty);
    LIBERAFX_CHECK(libera_gpu_source_fastest(sources[0]) == 3 && libera_gpu_source_fastest(sources[1]) == 0 && libera_gpu_source_fastest(nullptr) == 0);
    const auto late = step(1.0 / 60).readbacks.at(0); // of the run that stops now
    play.quality(0);
    play.advance();
    play.publish();
    LIBERAFX_CHECK(stateOf(sources[0]).readers == 0);
    play.quality(3);
    play.advance();
    play.publish();
    LIBERAFX_CHECK(stateOf(sources[0]).readers & LIBERA_FLUID_READ_BY_CPU);
    const auto deliveries = stateOf(sources[0]).deliveries;
    LIBERAFX_CHECK(libera_effect_world_give(0, late.tag, dense.data(), late.bytes) == LIBERA_OK && stateOf(sources[0]).deliveries == deliveries);
    play.publish();
    play.advance();
    LIBERAFX_CHECK(play.sample(0, 0, 0) == empty);
    LIBERAFX_CHECK(libera_gpu_source_forget(sources[0]) == LIBERA_OK);
    for (auto* source : sources) libera_gpu_source_release(source);
    play.publish();
    play.advance();
}

// A Fluid 3D with both of its sources: the table of cells is the list's own, and a step that is not made gives its tags up.
void fluid3D(const std::filesystem::path& directory)
{
    auto play = Play{directory / "wf/fluid-stop-points.lfxp"};
    auto* cells = play.source(LIBERA_GPU_SOURCE_POINTS, LIBERA_GPU_SOURCE_OF_FLUID3D);
    LIBERAFX_CHECK(cells);
    play.publish();
    play.advance();
    play.publish();
    LIBERAFX_CHECK(stateOf(cells).readers == LIBERA_FLUID_READ_BY_CPU);
    auto other = Play{directory / "wf/fluid-stop-grid.lfxp"};
    auto* grid = other.source(LIBERA_GPU_SOURCE_FLUID_GRID, LIBERA_GPU_SOURCE_OF_FLUID3D);
    other.publish();
    other.advance();
    other.publish();

    const auto lists = Lists{};
    auto core = gpu::Fluid3DSettings{};
    auto settings = LiberaFluid3DSettings{};
    settings.structSize = sizeof settings;
    std::memcpy(&settings.version, &core, sizeof core); // LbInteropFluid.cpp checks the layout
    std::memset(settings.reserved0, 0, sizeof settings.reserved0);
    auto state = LiberaGpuWorkFluid3DState{};
    const auto step = [&](double delta, std::uint32_t stop) {
        auto item = LiberaGpuWorkFluid3D{};
        item.structSize = sizeof item;
        item.settings = &settings;
        item.state = &state;
        item.delta = delta;
        item.stop = stop;
        for (auto axis = 0; axis < 4; ++axis) item.domainToEffect[axis * 5] = 1;
        for (auto field = 0u; field < 8; ++field) item.fields[field] = field;
        item.nodes = 8;
        item.worldFields = item.volumeFields = item.volumeHeat = LIBERA_GPU_WORK_UNBOUND;
        item.cells = 0; // not read
        item.cellsSource = cells;
        item.gridSource = grid;
        auto made = lists.make([&](auto& inputs) { inputs.fluid3DCount = 1, inputs.fluid3Ds = &item; });
        LIBERAFX_CHECK(item.valid == 1);
        return made;
    };
    const auto made = step(1.0 / 60, 0);
    LIBERAFX_CHECK(made.readbacks.size() == 2 && made.readbacks[0].tag != made.readbacks[1].tag);
    LIBERAFX_CHECK(stateOf(cells).pending == 1 && stateOf(grid).pending == 1);
    auto tables = 0;
    for (const auto& entry : made.readbacks)
    {
        const auto& buffer = made.resources[entry.resource];
        if (buffer.external != LIBERA_GPU_WORK_UNBOUND || buffer.clear != 1) continue;
        ++tables;
        LIBERAFX_CHECK(entry.bytes == buffer.stride * buffer.count);
        constexpr auto smoke = 2u; // after Core and Pull, which do not follow the fluid
        const std::array<double, 8> before[2] = {play.sample(0.5, 0, 0, 1), play.sample(0.5, 0, 0, smoke)};
        auto words = std::vector<std::uint32_t>(entry.bytes / 4);
        words[4] = (512u | 512u << 10 | 512u << 20) + 1;
        words[5] = 1;
        LIBERAFX_CHECK(libera_effect_world_give(0, entry.tag, words.data(), entry.bytes) == LIBERA_OK);
        play.publish();
        play.advance();
        LIBERAFX_CHECK(play.sample(0.5, 0, 0, 1) == before[0] && play.sample(0.5, 0, 0, smoke) != before[1]);
    }
    LIBERAFX_CHECK(tables == 1);
    LIBERAFX_CHECK(step(0, 0).readbacks.empty() && step(1.0 / 60, 1).readbacks.empty());
    LIBERAFX_CHECK(stateOf(cells).pending == 0 && stateOf(grid).pending == 1);
    libera_gpu_source_release(cells);
    libera_gpu_source_release(grid);
}

// The world goes, or the host goes, and the sources are still there: they add nothing to a list any more.
void outlived(const std::filesystem::path& directory)
{
    const auto lists = Lists{};
    const auto list = [&](LiberaGpuSourceHandle source) {
        auto item = LiberaGpuWorkFieldReduce{};
        item.structSize = sizeof item;
        item.particles = 3;
        item.count = 100;
        item.particleLayout = 67;
        item.source = source;
        return lists.make([&](auto& inputs) { inputs.reduceCount = 1, inputs.reduces = &item; });
    };
    auto world = LiberaEffectWorldHandle{};
    LIBERAFX_CHECK(libera_effect_world_create(4, 0, &world) == LIBERA_OK);
    LiberaGpuSourceHandle left = nullptr;
    {
        auto play = Play{directory / "wf/particles-stop-points.lfxp"};
        auto* source = play.source(LIBERA_GPU_SOURCE_POINTS, LIBERA_GPU_SOURCE_OF_PROGRAM, 0, 0, world);
        left = play.source(LIBERA_GPU_SOURCE_POINTS);
        play.publish();
        play.advance();
        play.publish();
        LIBERAFX_CHECK(list(source).readbacks.size() == 1 && stateOf(source).pending == 1);
        LIBERAFX_CHECK(list(left).readbacks.size() == 1);
        LIBERAFX_CHECK(libera_effect_world_release(world) == LIBERA_OK);
        auto lost = 0u;
        LIBERAFX_CHECK(stateOf(source).pending == 0 && libera_gpu_source_take_lost(source, &lost) == LIBERA_OK && lost == 1);
        play.publish();
        LIBERAFX_CHECK(list(source).dispatches.empty() && list(source).readbacks.empty());
        libera_gpu_source_release(source);
        LIBERAFX_CHECK(stateOf(left).readers != 0);
    }
    LIBERAFX_CHECK(stateOf(left).readers == 0 && list(left).dispatches.empty() && list(left).readbacks.empty());
    libera_gpu_source_release(left);
}

// A host from a pool begins without the sources of its last life; they may be let go of later.
void pool(const std::filesystem::path& directory)
{
    const auto bytes = readFile(directory / "wf/particles-stop-points.lfxp");
    auto options = LiberaSpawnableHostPoolOptions{1, 1, 1024, 10000, 8, 0, 64 * 1024 * 1024, 1};
    auto pool = LiberaSpawnableHostPoolHandle{};
    LIBERAFX_CHECK(libera_spawnable_host_pool_create(bytes.data(), bytes.size(), &options, &pool) == LIBERA_OK);
    auto payload = LiberaGpuPayloadHandle{};
    LiberaGpuSourceHandle kept[2]{};
    for (auto& source : kept)
    {
        auto host = LiberaSpawnableHostHandle{};
        LIBERAFX_CHECK(libera_spawnable_host_pool_acquire(pool, &host) == LIBERA_OK);
        if (!payload) LIBERAFX_CHECK(libera_spawnable_host_gpu_payload(host, 0, 0, &payload, nullptr, 0) == LIBERA_OK);
        (void)libera_spawnable_host_set_owner_matrix(host, kLbIdentity);
        auto input = LiberaGpuSourceInput{};
        input.structSize = sizeof input;
        input.kind = LIBERA_GPU_SOURCE_POINTS;
        input.payload = payload;
        LIBERAFX_CHECK(libera_gpu_source_create(0, host, &input, &source) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_publish_gpu_sources(host) == LIBERA_OK && libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_publish_gpu_sources(host) == LIBERA_OK && stateOf(source).readers != 0);
        LIBERAFX_CHECK(stateOf(kept[0]).readers == (&source == kept ? 1u : 0u));
        LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    }
    for (auto* source : kept) libera_gpu_source_release(source);
    libera_gpu_payload_destroy(payload);
    LIBERAFX_CHECK(libera_spawnable_host_pool_release(pool) == LIBERA_OK);
}
} // namespace interop_readback_tests

int main(int argc, char** argv)
{
    using namespace interop_readback_tests;
    calls();
    if (argc < 2) return 0;
    const auto directory = std::filesystem::path(argv[1]);
    if (!std::filesystem::is_directory(directory / "wf")) return 77;
    settings(directory);
    points(directory);
    grid(directory);
    sets(directory);
    fluids(directory);
    fluid3D(directory);
    outlived(directory);
    pool(directory);
    return 0;
}
