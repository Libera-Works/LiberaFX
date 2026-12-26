#include "../../Source/Fields/LbWorldField.h"
#include "../TestCheck.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <new>
#include <random>
#include <string>
#include <utility>
#include <vector>

// #388: a consumer keeps the memory of its bindings from frame to frame. Every frame here is bound twice, in a frame object
// that is used again and in a new one: both must give the same, whatever the consumer bound before.
namespace wf = liberafx::world_field;

namespace {
auto gAllocations = std::size_t{};

const auto kTags = std::vector<std::string>{"Libera.Debris"};
const auto kWind = std::vector<std::string>{"Libera.Wind"};

struct Sources final
{
    std::vector<double> points, velocities;
    std::vector<std::uint64_t> ids;
    std::vector<std::uint32_t> colors;
};

auto definition(std::uint32_t kind, std::uint32_t variant) -> wf::Definition
{
    auto out = wf::Definition{};
    out.queryTags = kTags;
    out.radius = 1 + variant % 3;
    out.offset = {double(variant % 2), 0.5, 0};
    out.strength = 1 + 0.5 * variant;
    switch (kind)
    {
        case 0: break;
        case 1: out.memory = true; out.forget = 0.04; break;
        case 2: out.shape = wf::Shape::Ribbon; break;
        case 3: out.maxSources = 5; break; // truncated
        case 4: out.kind = wf::Kind::CollectFields; out.queryTags = kWind; break;
        case 5: out.kind = wf::Kind::Procedural; out.pattern = wf::Pattern::Radial; break;
        case 6: out.kind = wf::Kind::CollectExternal; out.queryTags = kWind; break;
        case 7:
            out.kind = wf::Kind::Composite;
            out.first = 0;
            out.steps.push_back({wf::CompositeOp::Add, 0, wf::kLbNoField, 0.5});
            break;
        default:
            out.kind = wf::Kind::Simulation;
            out.extent = {1, 1, 1};
            out.cell = 0.5;
            out.source = 0;
            break;
    }
    return out;
}

void fill(wf::Frame &frame, const std::vector<Sources> &sources, const wf::Definition &wind)
{
    frame.clear();
    for (auto index = std::size_t{}; index < sources.size(); ++index)
        frame.addSourceCopy(2, 7 + index, kTags, sources[index].points, sources[index].ids, sources[index].colors);
    frame.addAttractor(3, wind, wf::kLbIdentity, 0.1);
    auto shape = wf::External{};
    frame.addExternal(kWind, shape);
}

void sameAsNew()
{
    auto random = std::mt19937{388};
    auto kept = wf::Frame{};
    auto keptMemory = std::vector<wf::Memory>{}, newMemory = std::vector<wf::Memory>{};
    auto definitions = std::vector<wf::Definition>{};
    auto wind = wf::Definition{};
    wind.kind = wf::Kind::PublishAttractor;
    wind.publishTags = kWind;
    wind.radius = 3;
    auto consumer = 0;
    auto packed = std::vector<std::uint32_t>{}, expected = std::vector<std::uint32_t>{};
    for (auto step = 0u; step < 600; ++step)
    {
        // Now and then the consumer gets other Fields, also fewer or more.
        if (step % 7 == 0)
        {
            definitions.clear();
            const auto count = 1 + random() % 5;
            for (auto index = 0u; index < count; ++index)
                definitions.push_back(definition(index == 0 ? random() % 4 : random() % 9, static_cast<std::uint32_t>(random() % 6)));
            keptMemory.assign(count, {});
            newMemory.assign(count, {});
        }
        auto sources = std::vector<Sources>(random() % 4);
        for (auto &source : sources)
        {
            const auto count = random() % 5 == 0 ? 0 : random() % 40;
            for (auto point = 0u; point < count; ++point)
            {
                for (auto axis = 0; axis < 3; ++axis) source.points.push_back(static_cast<double>(random() % 4000) / 1000 - 2);
                source.ids.push_back(random() % 60);
                source.colors.push_back(static_cast<std::uint32_t>(random()));
            }
        }
        const auto time = step / 60.0;
        auto fresh = wf::Frame{};
        fill(kept, sources, wind);
        fill(fresh, sources, wind);
        const auto *reused = kept.bind(&consumer, 1, definitions, wf::kLbIdentity, time, &keptMemory);
        if (step % 11 == 0) reused = kept.bind(&consumer, 1, definitions, wf::kLbIdentity, time, &keptMemory); // twice in one frame
        const auto *made = fresh.bind(&consumer, 1, definitions, wf::kLbIdentity, time, &newMemory);
        if (step % 11 == 0) made = fresh.bind(&newMemory, 1, definitions, wf::kLbIdentity, time, &newMemory);
        wf::pack(*reused, packed);
        wf::pack(*made, expected);
        LIBERAFX_CHECK(packed == expected);
        LIBERAFX_CHECK(reused->bindings->size() == definitions.size());
        for (auto index = std::size_t{}; index < definitions.size(); ++index)
        {
            const auto &a = (*reused->bindings)[index];
            const auto &b = (*made->bindings)[index];
            LIBERAFX_CHECK(a.points == b.points && a.colors == b.colors && a.cellStart == b.cellStart && a.cellItems == b.cellItems);
            LIBERAFX_CHECK(a.captureRank == b.captureRank && a.capturedAt == b.capturedAt && a.linger == b.linger);
            LIBERAFX_CHECK(a.attractors.size() == b.attractors.size() && a.externals.size() == b.externals.size());
            LIBERAFX_CHECK(a.steps.size() == b.steps.size() && a.truncated == b.truncated && a.kind == b.kind);
            LIBERAFX_CHECK(keptMemory[index].capturedPoints == newMemory[index].capturedPoints);
            LIBERAFX_CHECK(keptMemory[index].capturedOrder == newMemory[index].capturedOrder);
        }
    }
}

// An effect that was large once gives the memory back when it stays small; one that is small now and then does not.
void givesBack()
{
    auto frame = wf::Frame{};
    const auto definitions = std::vector<wf::Definition>{definition(0, 0)};
    auto consumer = 0;
    auto bind = [&](std::size_t points) {
        auto source = Sources{};
        source.points.assign(points * 3, 1.0);
        source.ids.assign(points, 1);
        frame.clear();
        frame.addSourceCopy(2, 7, kTags, source.points, source.ids, source.colors);
        return (*frame.bind(&consumer, 1, definitions, wf::kLbIdentity)->bindings)[0].points.capacity();
    };
    const auto large = bind(4000);
    LIBERAFX_CHECK(large >= 12000);
    for (auto step = 0u; step < liberafx::kLbSpareFrames * 3; ++step) LIBERAFX_CHECK(bind(step % 60 == 0 ? 4000 : 10) >= 12000);
    auto left = std::size_t{};
    for (auto step = 0u; step < liberafx::kLbSpareFrames + 2; ++step) left = bind(10);
    LIBERAFX_CHECK(left < 200);
}

// The grid of a Particle Field is filled again in the next frame, but not while a reader still holds it.
void gathered()
{
    auto random = std::mt19937{120};
    auto kept = wf::Frame{};
    auto consumer = 0;
    auto held = std::vector<std::pair<std::shared_ptr<const wf::Fluid>, std::vector<float>>>{};
    auto packed = std::vector<std::uint32_t>{}, expected = std::vector<std::uint32_t>{};
    auto again = 0;
    const void *last = nullptr;
    for (auto step = 0u; step < 400; ++step)
    {
        auto field = wf::Definition{};
        field.kind = wf::Kind::Gather;
        field.queryTags = kTags;
        field.extent = {1.0 + step / 50 % 3, 1, 1};
        field.cell = 0.5;
        field.fullDensity = 1;
        field.gatherChannel = static_cast<std::uint8_t>(step / 100 % 2); // Density, Velocity
        const auto definitions = std::vector<wf::Definition>{field};
        auto source = Sources{};
        const auto count = random() % 30;
        for (auto point = 0u; point < count; ++point)
        {
            for (auto axis = 0; axis < 3; ++axis) source.points.push_back(static_cast<double>(random() % 2000) / 1000 - 1);
            source.ids.push_back(point);
        }
        auto values = std::vector<double>(source.points.size());
        for (auto &value : values) value = static_cast<double>(random() % 100) / 10;
        auto fresh = wf::Frame{};
        for (auto *frame : {&kept, &fresh})
        {
            frame->clear();
            frame->addSourceCopy(1, 7, kTags, source.points, source.ids, source.colors);
            auto own = frame->gatherValues();
            LIBERAFX_CHECK(own.empty());
            own.insert(own.end(), values.begin(), values.end());
            frame->addGatherValues(0, std::move(own));
        }
        const auto *reused = kept.bind(&consumer, 1, definitions, wf::kLbIdentity, 0);
        wf::pack(*reused, packed);
        wf::pack(*fresh.bind(&consumer, 1, definitions, wf::kLbIdentity, 0), expected);
        LIBERAFX_CHECK(packed == expected);
        const auto &grid = (*reused->bindings)[0].fluids.at(0);
        again += grid.get() == last;
        last = grid.get();
        for (const auto &[reader, cells] : held) LIBERAFX_CHECK(reader->cells == cells);
        if (held.size() > 3 || step % 13 == 0) held.clear();
        if (random() % 3 == 0) held.emplace_back(grid, grid->cells);
    }
    LIBERAFX_CHECK(again > 100);
}

// The index of a polyline keeps both of its buffers while it is as long as it was.
void polylineStays()
{
    auto index = liberafx::field::PolylineIndex{};
    auto points = std::vector<double>{};
    for (auto point = 0; point < 400; ++point) points.insert(points.end(), {point * 0.1, 0.0, 0.0});
    const auto strips = std::uint32_t{400};
    const auto build = [&] {
        index.reuse();
        LIBERAFX_CHECK(index.build(points.data(), 400, &strips, 1, 1.0) == liberafx::Result::Ok);
    };
    for (auto step = 0; step < 4; ++step) build();
    const auto before = gAllocations;
    for (auto step = 0u; step < liberafx::kLbSpareFrames * 3; ++step) build();
    LIBERAFX_CHECK(gAllocations == before);
}
} // namespace

// Counts what the test and Core, which is linked in, ask for.
void *operator new(std::size_t size)
{
    ++gAllocations;
    if (auto *memory = std::malloc(size ? size : 1)) return memory;
    throw std::bad_alloc{};
}
void operator delete(void *memory) noexcept { std::free(memory); }
void operator delete(void *memory, std::size_t) noexcept { std::free(memory); }

int main()
{
    sameAsNew();
    givesBack();
    gathered();
    polylineStays();
    std::puts("World Field bindings that are used again passed.");
    return 0;
}
