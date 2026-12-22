#include "../../Source/Fields/LbWorldField.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

// #92: World Fields resolve in effect world; each consumer maps its simulation space there by its
// Draw Matrix. CPU systems sample through a View with world = Draw Matrix; GPU consumers get the
// same matrix written into their packed block's header (LbWorldFieldPack.h).
namespace wf = liberafx::world_field;

namespace {

const std::vector<std::string> kTags{"Ki"};

bool near(double a, double b) { return std::abs(a - b) < 1e-6; }

float word(std::uint32_t bits)
{
    float out = 0;
    std::memcpy(&out, &bits, sizeof out);
    return out;
}

// A 90° turn about +Z (x -> y), scale 2, at (10, 0, 0).
wf::Matrix draw()
{
    return {0, -2, 0, 10, 2, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1};
}

void cpuView()
{
    auto collect = wf::Definition{};
    collect.kind = wf::Kind::CollectParticles;
    collect.queryTags = kTags;
    collect.radius = 20; // collects within 20 of the consumer's effect-world origin
    const auto definitions = std::vector<wf::Definition>{collect};
    auto frame = wf::Frame{};
    // A source particle at world (10, 4, 0).
    frame.addSource(2, 7, kTags, {10, 4, 0}, {1}); // the frame keeps a pointer to the tags
    int consumer = 0;
    const auto *shared = frame.bind(&consumer, 1, definitions, wf::kLbIdentity, 0, nullptr);
    LIBERAFX_CHECK(shared && shared->bindings && shared->bindings->size() == 1);
    // The system's own view: same bindings, its Draw Matrix.
    auto view = wf::View{};
    view.bindings = shared->bindings;
    view.world = draw();
    LIBERAFX_CHECK(wf::invert(view.world, view.inverse));
    // Simulation (2, 0, 0) -> world (10, 4, 0): the particle is right there.
    const double at[3] = {2, 0, 0};
    const auto s = wf::sample(view, 0, at);
    LIBERAFX_CHECK(s.count == 1 && near(s.distance, 0));
    // Simulation (0, 2, 0) -> world (6, 0, 0): 4√2 away in world.
    const double away[3] = {0, 2, 0};
    LIBERAFX_CHECK(near(wf::sample(view, 0, away).distance, 4 * std::sqrt(2.0)));
}

void gpuHeader()
{
    auto view = wf::View{};
    auto bindings = std::vector<wf::Binding>{};
    view.bindings = &bindings;
    auto words = std::vector<std::uint32_t>{};
    wf::pack(view, words);
    LIBERAFX_CHECK(words.size() == wf::kLbPackHeaderWords && words[0] == wf::kLbPackMagic);
    LIBERAFX_CHECK(word(words[2]) == 1 && word(words[14]) == 1); // bound in effect world: identity
    const auto m = draw();
    LIBERAFX_CHECK(liberafx::world_field_pack::setConsumerMatrix(words.data(), words.size(), m.data()));
    for (auto i = 0; i < 12; ++i) LIBERAFX_CHECK(near(word(words[2 + i]), m[i]));
    // world-to-simulation: world (10, 4, 0) -> simulation (2, 0, 0).
    const double p[3] = {10, 4, 0};
    double q[3]{};
    for (auto row = 0; row < 3; ++row)
        q[row] = word(words[14 + row * 4]) * p[0] + word(words[15 + row * 4]) * p[1] +
            word(words[16 + row * 4]) * p[2] + word(words[17 + row * 4]);
    LIBERAFX_CHECK(near(q[0], 2) && near(q[1], 0) && near(q[2], 0));
    // Null is identity; a singular or non-finite matrix leaves the block untouched.
    LIBERAFX_CHECK(liberafx::world_field_pack::setConsumerMatrix(words.data(), words.size(), nullptr));
    LIBERAFX_CHECK(word(words[5]) == 0 && word(words[7]) == 1 && word(words[17]) == 0);
    const double flat[16]{1, 0, 0, 5, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    LIBERAFX_CHECK(!liberafx::world_field_pack::setConsumerMatrix(words.data(), words.size(), flat));
    LIBERAFX_CHECK(word(words[7]) == 1);
    LIBERAFX_CHECK(!liberafx::world_field_pack::setConsumerMatrix(words.data(), 8, m.data()));
}

} // namespace

int main()
{
    cpuView();
    gpuHeader();
    return 0;
}
