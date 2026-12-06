#include "../Core/LbWorldField.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <string>
#include <vector>

// W4 (world-layers.md §4.5): a Field with memory remembers each particle that
// came within radius of its center, when and in which order, and forgets it
// after it has been away for longer than forget seconds.
namespace wf = liberafx::world_field;

namespace {

const std::vector<std::string> kTags{"Libra.Debris"};

wf::Definition field()
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::CollectParticles;
    definition.queryTags = kTags;
    definition.radius = 2;
    definition.memory = true;
    definition.forget = 0.5;
    definition.offset = {10, 0, 0};
    return definition;
}

// Source particles (instance 2, system 7) at x positions with ids.
void frame(wf::Frame &frame, const std::vector<std::pair<std::uint64_t, double>> &particles)
{
    frame.clear();
    auto points = std::vector<double>{};
    auto ids = std::vector<std::uint64_t>{};
    for (const auto &[id, x] : particles)
    {
        points.insert(points.end(), {x, 0, 0});
        ids.push_back(id);
    }
    frame.addSource(2, 7, kTags, std::move(points), std::move(ids));
}

void capture()
{
    const auto definitions = std::vector<wf::Definition>{field()};
    auto memory = std::vector<wf::Memory>(1);
    auto world = wf::kIdentity;
    world[3] = 100; // the consumer effect sits at x = 100: its center is world x = 110
    auto f = wf::Frame{};
    int consumer = 0;

    // t=0: id 1 inside (world 109), id 2 outside.
    frame(f, {{1, 109}, {2, 120}});
    const auto *view = f.bind(&consumer, 1, definitions, world, 0, &memory);
    assert(memory[0].capturedOrder.size() == 1);
    assert(std::abs(memory[0].capturedPoints[0] - 9) < 1e-12); // effect space
    // Sampling at the captured particle reports it.
    const double at1[3] = {9, 0, 0};
    auto s = wf::sample(*view, 0, at1);
    assert(s.captured == 1 && s.captureOrder == 0 && s.sinceCaptured == 0);

    // t=0.25: id 2 comes in; id 1 is still first.
    frame(f, {{1, 110}, {2, 111}});
    view = f.bind(&consumer, 1, definitions, world, 0.25, &memory);
    assert(memory[0].capturedOrder.size() == 2 && memory[0].capturedOrder[0] < memory[0].capturedOrder[1]);
    assert(memory[0].capturedAt[0] == 0 && memory[0].capturedAt[1] == 0.25);
    const double at2[3] = {11, 0, 0};
    s = wf::sample(*view, 0, at2);
    assert(s.captured == 1 && s.captureOrder == 1 && s.sinceCaptured == 0);
    s = wf::sample(*view, 0, at1);
    assert(s.captured == 1 && s.captureOrder == 0 && s.sinceCaptured == 0.25);

    // t=0.4: id 1 steps out briefly; it is not drawn but still remembered.
    frame(f, {{1, 115}, {2, 111}});
    f.bind(&consumer, 1, definitions, world, 0.4, &memory);
    assert(memory[0].capturedOrder.size() == 1 && memory[0].entries.size() == 2);

    // t=0.6: back within forget: keeps its first capture time and order.
    frame(f, {{1, 110}, {2, 111}});
    f.bind(&consumer, 1, definitions, world, 0.6, &memory);
    assert(memory[0].capturedOrder.size() == 2 && memory[0].capturedAt[0] == 0);

    // id 1 leaves at 0.8 and is away for 0.7 s (> forget) while id 2 stays: forgotten; a return is a new capture.
    for (const auto time : {0.8, 1.0, 1.2})
    {
        frame(f, {{1, 130}, {2, 111}});
        f.bind(&consumer, 1, definitions, world, time, &memory);
    }
    assert(memory[0].entries.size() == 1);
    frame(f, {{1, 110}, {2, 111}});
    f.bind(&consumer, 1, definitions, world, 1.3, &memory);
    assert(memory[0].capturedOrder.size() == 2);
    assert(memory[0].capturedAt[0] == 0.25 && memory[0].capturedAt[1] == 1.3); // id 2 first now

    // Going back in time forgets everything.
    frame(f, {{2, 111}});
    f.bind(&consumer, 1, definitions, world, 0.1, &memory);
    assert(memory[0].capturedOrder.size() == 1 && memory[0].capturedAt[0] == 0.1);

    // A Field without memory does not touch it.
    auto plain = field();
    plain.memory = false;
    auto none = std::vector<wf::Memory>(1);
    f.bind(&consumer, 1, {plain}, world, 3, &none);
    assert(!none[0].started && none[0].capturedOrder.empty());
}

void limits()
{
    auto definition = field();
    definition.offset = {};
    definition.maxSources = 2;
    auto memory = std::vector<wf::Memory>(1);
    auto f = wf::Frame{};
    int consumer = 0;
    frame(f, {{1, 0}, {2, 0.5}, {3, 1}});
    const auto *view = f.bind(&consumer, 9, {definition}, wf::kIdentity, 0, &memory);
    assert(memory[0].capturedOrder.size() == 2 && (*view->bindings)[0].truncated);
    // Exclude this effect: the consumer's own particles are not captured.
    frame(f, {{1, 0}});
    f.bind(&consumer, 2, {field()}, wf::kIdentity, 1, &memory);
    assert(memory[0].capturedOrder.empty());
}

} // namespace

int main()
{
    capture();
    limits();
    return 0;
}
