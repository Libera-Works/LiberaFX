#include "../../Source/Fields/LbWorldField.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

// W4 (world-layers.md §4.5): a Field with memory remembers each particle that
// came within radius of its center, when and in which order, and forgets it
// after it has been away for longer than forget seconds.
namespace wf = liberafx::world_field;

namespace {

const wf::TagList kTags{"Libera.Debris"};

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
    auto world = wf::kLbIdentity;
    world[3] = 100; // the consumer effect sits at x = 100: its center is world x = 110
    auto f = wf::Frame{};
    int consumer = 0;

    // t=0: id 1 inside (world 109), id 2 outside.
    frame(f, {{1, 109}, {2, 120}});
    const auto *view = f.bind(&consumer, 1, definitions, world, 0, &memory);
    LIBERAFX_CHECK(memory[0].capturedOrder.size() == 1);
    LIBERAFX_CHECK(std::abs(memory[0].capturedPoints[0] - 9) < 1e-12); // effect space
    // Sampling at the captured particle reports it.
    const double at1[3] = {9, 0, 0};
    auto s = wf::sample(*view, 0, at1);
    LIBERAFX_CHECK(s.captured == 1 && s.captureOrder == 0 && s.sinceCaptured == 0);

    // #396: a placed effect's Fields stand at its own place, and its topologies count from there, wherever the host stands.
    auto placed = std::vector<wf::Memory>(1);
    f.bind(&placed, 1, definitions, wf::kLbIdentity, 0, &placed, &world);
    LIBERAFX_CHECK(placed[0].capturedOrder.size() == 1 && std::abs(placed[0].capturedPoints[0] - 9) < 1e-12);

    // t=0.25: id 2 comes in; id 1 is still first.
    frame(f, {{1, 110}, {2, 111}});
    view = f.bind(&consumer, 1, definitions, world, 0.25, &memory);
    LIBERAFX_CHECK(memory[0].capturedOrder.size() == 2 && memory[0].capturedOrder[0] < memory[0].capturedOrder[1]);
    LIBERAFX_CHECK(memory[0].capturedAt[0] == 0 && memory[0].capturedAt[1] == 0.25);
    const double at2[3] = {11, 0, 0};
    s = wf::sample(*view, 0, at2);
    LIBERAFX_CHECK(s.captured == 1 && s.captureOrder == 1 && s.sinceCaptured == 0);
    s = wf::sample(*view, 0, at1);
    LIBERAFX_CHECK(s.captured == 1 && s.captureOrder == 0 && s.sinceCaptured == 0.25);

    // t=0.4: id 1 steps out briefly; it is not drawn but still remembered.
    frame(f, {{1, 115}, {2, 111}});
    f.bind(&consumer, 1, definitions, world, 0.4, &memory);
    LIBERAFX_CHECK(memory[0].capturedOrder.size() == 1 && memory[0].entries.size() == 2);

    // t=0.6: back within forget: keeps its first capture time and order.
    frame(f, {{1, 110}, {2, 111}});
    f.bind(&consumer, 1, definitions, world, 0.6, &memory);
    LIBERAFX_CHECK(memory[0].capturedOrder.size() == 2 && memory[0].capturedAt[0] == 0);

    // id 1 leaves at 0.8 and is away for 0.7 s (> forget) while id 2 stays: forgotten; a return is a new capture.
    for (const auto time : {0.8, 1.0, 1.2})
    {
        frame(f, {{1, 130}, {2, 111}});
        f.bind(&consumer, 1, definitions, world, time, &memory);
    }
    LIBERAFX_CHECK(memory[0].entries.size() == 1);
    frame(f, {{1, 110}, {2, 111}});
    f.bind(&consumer, 1, definitions, world, 1.3, &memory);
    LIBERAFX_CHECK(memory[0].capturedOrder.size() == 2);
    LIBERAFX_CHECK(memory[0].capturedAt[0] == 0.25 && memory[0].capturedAt[1] == 1.3); // id 2 first now

    // Going back in time forgets everything.
    frame(f, {{2, 111}});
    f.bind(&consumer, 1, definitions, world, 0.1, &memory);
    LIBERAFX_CHECK(memory[0].capturedOrder.size() == 1 && memory[0].capturedAt[0] == 0.1);

    // A Field without memory does not touch it.
    auto plain = field();
    plain.memory = false;
    auto none = std::vector<wf::Memory>(1);
    f.bind(&consumer, 1, {plain}, world, 3, &none);
    LIBERAFX_CHECK(!none[0].started && none[0].capturedOrder.empty());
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
    const auto *view = f.bind(&consumer, 9, {definition}, wf::kLbIdentity, 0, &memory);
    LIBERAFX_CHECK(memory[0].capturedOrder.size() == 2 && (*view->bindings)[0].truncated);
    // Exclude this effect: the consumer's own particles are not captured.
    frame(f, {{1, 0}});
    f.bind(&consumer, 2, {field()}, wf::kLbIdentity, 1, &memory);
    LIBERAFX_CHECK(memory[0].capturedOrder.empty());
}

float asFloat(std::uint32_t word)
{
    float value;
    std::memcpy(&value, &word, sizeof value);
    return value;
}

// W6-1: the bindings packed for the GPU keep every number of the CPU bindings.
void packed()
{
    auto points = field();
    points.offset = {0, -4, 0}; // world origin, as the effect sits at +4 Y
    auto ribbon = field();
    ribbon.memory = false;
    ribbon.shape = wf::Shape::Ribbon;
    auto attractors = wf::Definition{};
    attractors.kind = wf::Kind::CollectFields;
    attractors.queryTags = {"Libera.Attractor"};
    attractors.excludeSelf = false;
    auto publish = wf::Definition{};
    publish.kind = wf::Kind::PublishAttractor;
    publish.publishTags = {"Libera.Attractor"};
    publish.radius = 3;
    publish.strength = 2;
    publish.offset = {1, 2, 3};
    const auto definitions = std::vector<wf::Definition>{points, ribbon, attractors};
    auto memory = std::vector<wf::Memory>(3);
    auto world = wf::kLbIdentity;
    world[7] = 4; // effect +4 Y
    auto f = wf::Frame{};
    frame(f, {{1, 0.5}, {2, 1}, {3, 1.5}});
    f.addAttractor(1, publish, world);
    int consumer = 0;
    const auto *view = f.bind(&consumer, 1, definitions, world, 2, &memory);
    auto words = std::vector<std::uint32_t>{};
    wf::pack(*view, words);
    LIBERAFX_CHECK(words[0] == wf::kLbPackMagic && words[1] == 3);
    LIBERAFX_CHECK(asFloat(words[2 + 7]) == 4 && asFloat(words[14 + 7]) == -4); // world and inverse
    // Points: 3 points, a grid and capture data (all three are within 2 of the center).
    const auto *p = &words[wf::kLbPackHeaderWords];
    LIBERAFX_CHECK(p[0] == 1 && p[1] == 0 && (p[2] & 1) && asFloat(p[3]) == 2 && p[4] == 3);
    LIBERAFX_CHECK(asFloat(words[p[5] + 4]) == 1 && words[p[5] + 7] == 0xFFFFFFFFu /* carried colour: white */); // second point x, pad
    const auto &binding = (*view->bindings)[0];
    LIBERAFX_CHECK(p[12] == binding.dims[0] && asFloat(p[11]) == static_cast<float>(binding.cell));
    for (std::size_t c = 0; c < binding.cellStart.size(); ++c) LIBERAFX_CHECK(words[p[6] + c] == binding.cellStart[c]);
    for (std::size_t i = 0; i < binding.cellItems.size(); ++i) LIBERAFX_CHECK(words[p[7] + i] == binding.cellItems[i]);
    LIBERAFX_CHECK(words[p[16]] == 0 && words[p[16] + 2] == 1 && asFloat(words[p[16] + 1]) == 2 && asFloat(p[17]) == 2);
    // Ribbon: ids 1..3 form one strip of 2 segments, total length 1.
    const auto *r = &words[wf::kLbPackHeaderWords + wf::kLbPackFieldWords];
    LIBERAFX_CHECK(r[1] == 1 && r[4] == 2 && asFloat(r[15]) == 1);
    LIBERAFX_CHECK(asFloat(words[r[5] + 8 + 3]) == 0.5f); // second segment starts 0.5 along
    // Attractors: the published one, in world space.
    const auto *a = &words[wf::kLbPackHeaderWords + 2 * wf::kLbPackFieldWords];
    LIBERAFX_CHECK(a[0] == 3 && a[4] == 1);
    LIBERAFX_CHECK(asFloat(words[a[5]]) == 1 && asFloat(words[a[5] + 1]) == 6 && asFloat(words[a[5] + 3]) == 3 && asFloat(words[a[5] + 7]) == 2);
}

// W6-3: a GPU source is marked collected only when a Collect Libera Particles
// definition of another instance (or of itself with Exclude off) matches its tags.
void collected()
{
    auto f = wf::Frame{};
    bool gpu = true, other = true;
    const wf::TagList otherTags{"Libera.Other"};
    f.addSource(2, 1, kTags, {1, 0, 0}, {7}, &gpu);
    f.addSource(2, 2, otherTags, {}, {}, &other);
    gpu = other = false;
    auto definition = field();
    definition.memory = false;
    int consumer = 0;
    const auto *view = f.bind(&consumer, 1, {definition}, wf::kLbIdentity);
    LIBERAFX_CHECK(gpu && !other);
    LIBERAFX_CHECK((*view->bindings)[0].points.size() == 3);
    gpu = false;
    f.bind(&consumer, 2, {definition}, wf::kLbIdentity); // the source's own instance excludes itself
    LIBERAFX_CHECK(!gpu);
    definition.excludeSelf = false;
    f.bind(&consumer, 2, {definition}, wf::kLbIdentity);
    LIBERAFX_CHECK(gpu);
    gpu = false;
    definition.kind = wf::Kind::CollectFields; // collecting Fields does not take particles
    f.bind(&consumer, 1, {definition}, wf::kLbIdentity);
    LIBERAFX_CHECK(!gpu);
}

// #654: a captured particle keeps the colour it has now, in capture order, so a line of another effect is drawn in it.
void capturedColors()
{
    const double red[4] = {1, 0, 0, 1}, blue[4] = {0, 0, 1, .5};
    const auto definitions = std::vector<wf::Definition>{field()};
    auto memory = std::vector<wf::Memory>(1);
    auto f = wf::Frame{};
    int consumer = 0;
    f.addSource(2, 7, kTags, {10, 0, 0}, {5}, nullptr, {wf::packColor(blue)});
    f.bind(&consumer, 1, definitions, wf::kLbIdentity, 0, &memory);
    LIBERAFX_CHECK(memory[0].capturedColors == std::vector<std::uint32_t>{wf::packColor(blue)});
    // A second effect sends a particle; the first one's has another colour now, stands second in the frame and stays first.
    f.clear();
    f.addSource(3, 7, kTags, {11, 0, 0}, {5}); // without colours: white
    f.addSource(2, 7, kTags, {20, 0, 0, 10, 0, 0}, {4, 5}, nullptr, {wf::packColor(blue), wf::packColor(red)});
    f.bind(&consumer, 1, definitions, wf::kLbIdentity, .1, &memory);
    LIBERAFX_CHECK((memory[0].capturedColors == std::vector<std::uint32_t>{wf::packColor(red), 0xFFFFFFFFu}));
    memory[0].clear();
    LIBERAFX_CHECK(memory[0].capturedColors.empty());
}

} // namespace

// #103: each point carries an RGBA8 colour; a sample reads the nearest point's, on the CPU as in the GPU pack.
void carried()
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::CollectParticles;
    definition.queryTags = kTags;
    definition.radius = 2;
    auto f = wf::Frame{};
    const double red[4] = {1, 0, 0, 1}, blue[4] = {0, .5, 1, .25};
    f.addSource(2, 7, kTags, {0, 0, 0, 3, 0, 0}, {1, 2}, nullptr, {wf::packColor(red), wf::packColor(blue)});
    int consumer = 0;
    const auto *view = f.bind(&consumer, 1, {definition}, wf::kLbIdentity, 0, nullptr);
    const double nearBlue[3] = {2.6, 0, 0}, nearRed[3] = {.4, 0, 0};
    auto s = wf::sample(*view, 0, nearBlue);
    LIBERAFX_CHECK(s.color[0] == 0 && std::abs(s.color[1] - 128.0 / 255) < 1e-12 && s.color[2] == 1 && std::abs(s.color[3] - 64.0 / 255) < 1e-12);
    s = wf::sample(*view, 0, nearRed);
    LIBERAFX_CHECK(s.color[0] == 1 && s.color[1] == 0 && s.color[3] == 1);
    const double far[3] = {20, 0, 0};
    s = wf::sample(*view, 0, far);
    LIBERAFX_CHECK(s.color[0] == 0 && s.color[3] == 0);
    // A source without colours carries white.
    f.clear();
    f.addSource(2, 7, kTags, {0, 0, 0}, {1});
    view = f.bind(&consumer, 1, {definition}, wf::kLbIdentity, 0, nullptr);
    s = wf::sample(*view, 0, nearRed);
    LIBERAFX_CHECK(s.color[0] == 1 && s.color[1] == 1 && s.color[2] == 1 && s.color[3] == 1);
}

namespace {

// Forget 0: one that stays inside keeps its first capture; one frame away is a new capture.
void forgetAtOnce()
{
    auto definitions = std::vector<wf::Definition>{field()};
    definitions[0].forget = 0;
    auto memory = std::vector<wf::Memory>(1);
    auto f = wf::Frame{};
    int consumer = 0;
    for (const auto time : {0.0, 0.1, 0.2})
    {
        frame(f, {{1, 10}});
        f.bind(&consumer, 1, definitions, wf::kLbIdentity, time, &memory);
        LIBERAFX_CHECK(memory[0].capturedOrder.size() == 1 && memory[0].capturedOrder[0] == 1 && memory[0].capturedAt[0] == 0);
    }
    frame(f, {{1, 30}});
    f.bind(&consumer, 1, definitions, wf::kLbIdentity, 0.3, &memory);
    LIBERAFX_CHECK(memory[0].entries.empty());
    frame(f, {{1, 10}});
    f.bind(&consumer, 1, definitions, wf::kLbIdentity, 0.4, &memory);
    LIBERAFX_CHECK(memory[0].capturedOrder.size() == 1 && memory[0].capturedOrder[0] == 2 && memory[0].capturedAt[0] == 0.4);
}

} // namespace

int main()
{
    carried();
    capture();
    forgetAtOnce();
    capturedColors();
    limits();
    packed();
    collected();
    return 0;
}
