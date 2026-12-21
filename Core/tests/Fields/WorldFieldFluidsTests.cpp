#include "../../Source/Fields/LbWorldField.h"
#include "../../Source/Fields/LbWorldFieldFluids.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

// Fluid Field (docs/design/field-kinds.md §7.1): engine fluid grids placed in the world, matched by
// Collect Libera Fluids, sampled trilinearly on the CPU and packed for the GPU readers.
namespace wf = liberafx::world_field;

namespace
{
bool near(double a, double b, double tolerance = 1e-6) { return std::abs(a - b) <= tolerance; }

float asFloat(std::uint32_t u)
{
    float f;
    std::memcpy(&f, &u, sizeof f);
    return f;
}

// A 2 x 1 x 1 grid over a 2 m x 1 m x 1 m box at domain [0, 2] x [0, 1] x [0, 1]: velocity x 1 then 3, density 0.5 then 2.
std::shared_ptr<wf::Fluid> fluid(const wf::Matrix &domainToWorld, std::vector<std::string> tags, std::uintptr_t instance, bool *collected)
{
    auto out = std::make_shared<wf::Fluid>();
    const double boxMin[3] = {0, 0, 0}, boxSize[3] = {2, 1, 1};
    const std::uint32_t dims[3] = {2, 1, 1};
    const float cells[8] = {1, 0, 0, 0.5f, 3, 0, 0, 2};
    LIBERAFX_CHECK(wf::detail::makeFluid(domainToWorld, boxMin, boxSize, dims, cells, *out));
    out->tags = std::move(tags);
    out->instance = instance;
    out->collected = collected;
    return out;
}

wf::Definition collect(std::vector<std::string> query)
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::CollectFluids;
    definition.queryTags = std::move(query);
    definition.strength = 2;
    definition.maxSources = 4;
    return definition;
}

void validation()
{
    auto out = wf::Fluid{};
    const double boxMin[3] = {0, 0, 0}, boxSize[3] = {1, 1, 1}, flat[3] = {1, 0, 1};
    const std::uint32_t tooWide[3] = {65, 1, 1}, tooMany[3] = {64, 64, 9}, one[3] = {1, 1, 1};
    const float cell[4] = {0, 0, 0, 1}, bad[4] = {NAN, 0, 0, 1};
    LIBERAFX_CHECK(!wf::detail::makeFluid(wf::kLbIdentity, boxMin, boxSize, tooWide, cell, out));
    LIBERAFX_CHECK(!wf::detail::makeFluid(wf::kLbIdentity, boxMin, boxSize, tooMany, cell, out));
    LIBERAFX_CHECK(!wf::detail::makeFluid(wf::kLbIdentity, boxMin, flat, one, cell, out));
    LIBERAFX_CHECK(!wf::detail::makeFluid(wf::kLbIdentity, boxMin, boxSize, one, bad, out));
    auto singular = wf::kLbIdentity;
    singular[0] = 0;
    LIBERAFX_CHECK(!wf::detail::makeFluid(singular, boxMin, boxSize, one, cell, out));
    LIBERAFX_CHECK(wf::detail::makeFluid(wf::kLbIdentity, boxMin, boxSize, one, cell, out));
}

void sampling()
{
    // The domain is turned 90 degrees about Z (domain x -> world y) and moved to (10, 0, 0).
    auto domainToWorld = wf::Matrix{0, -1, 0, 10, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    bool collected = false, other = false;
    auto frame = wf::Frame{};
    frame.addFluid(fluid(domainToWorld, {"Smoke"}, 1, &collected));
    frame.addFluid(fluid(domainToWorld, {"Water"}, 1, &other));
    const auto definitions = std::vector<wf::Definition>{collect({"Smoke"})};
    const auto *view = frame.bind(&definitions, 2, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK(collected && !other);
    // Halfway between the two cell centres (domain x 1.0): velocity 2 along domain x = world y, density 1.25.
    const double middle[3] = {9.5, 1.0, 0.5};
    auto sample = wf::sample(*view, 0, middle);
    LIBERAFX_CHECK(sample.inside == 1 && sample.count == 1);
    LIBERAFX_CHECK(near(sample.velocity[0], 0) && near(sample.velocity[1], 2) && near(sample.velocity[2], 0));
    LIBERAFX_CHECK(near(sample.force[1], 4) && near(sample.direction[1], 1));
    LIBERAFX_CHECK(near(sample.influence, 1));
    // At the first cell centre: velocity 1, density 0.5.
    const double first[3] = {9.5, 0.5, 0.5};
    sample = wf::sample(*view, 0, first);
    LIBERAFX_CHECK(near(sample.velocity[1], 1) && near(sample.influence, 0.5));
    // Outside the box: nothing.
    const double outside[3] = {9.5, 3, 0.5};
    sample = wf::sample(*view, 0, outside);
    LIBERAFX_CHECK(sample.inside == 0 && near(sample.velocity[1], 0) && near(sample.influence, 0));
}

void overlapAndSelf()
{
    auto frame = wf::Frame{};
    bool a = false, b = false;
    frame.addFluid(fluid(wf::kLbIdentity, {"Smoke"}, 1, &a));
    frame.addFluid(fluid(wf::kLbIdentity, {"Smoke"}, 2, &b));
    // Instance 1 reads: its own fluid is excluded by default.
    auto definitions = std::vector<wf::Definition>{collect({"Smoke"})};
    const double p[3] = {0.5, 0.5, 0.5};
    auto sample = wf::sample(*frame.bind(&definitions, 1, definitions, wf::kLbIdentity), 0, p);
    LIBERAFX_CHECK(!a && b && sample.count == 1 && near(sample.velocity[0], 1));
    // Including itself, the two overlapping fluids add up.
    definitions[0].excludeSelf = false;
    sample = wf::sample(*frame.bind(&definitions, 1, definitions, wf::kLbIdentity), 0, p);
    LIBERAFX_CHECK(a && sample.count == 2 && near(sample.velocity[0], 2) && near(sample.influence, 0.5));
    // At most maxSources fluids.
    definitions[0].maxSources = 1;
    const auto *view = frame.bind(&definitions, 1, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK((*view->bindings)[0].fluids.size() == 1 && (*view->bindings)[0].truncated);
}

void packing()
{
    auto frame = wf::Frame{};
    frame.addFluid(fluid(wf::kLbIdentity, {"Smoke"}, 2, nullptr));
    const auto definitions = std::vector<wf::Definition>{collect({"Smoke"})};
    auto words = std::vector<std::uint32_t>{};
    wf::pack(*frame.bind(&definitions, 1, definitions, wf::kLbIdentity), words);
    const auto base = wf::kLbPackHeaderWords;
    LIBERAFX_CHECK(words[base + 0] == static_cast<std::uint32_t>(wf::Kind::CollectFluids));
    LIBERAFX_CHECK(words[base + 4] == 1 && near(asFloat(words[base + 19]), 2));
    const auto header = words[base + 5];
    // World to grid: x scaled by 2 cells over 2 m, so row 0 is (1, 0, 0, 0).
    LIBERAFX_CHECK(near(asFloat(words[header + 0]), 1) && near(asFloat(words[header + 5]), 1) && near(asFloat(words[header + 10]), 1));
    LIBERAFX_CHECK(words[header + 12] == 2 && words[header + 13] == 1 && words[header + 14] == 1);
    const auto cells = words[header + 15];
    LIBERAFX_CHECK(near(asFloat(words[cells + 0]), 1) && near(asFloat(words[cells + 3]), 0.5) && near(asFloat(words[cells + 4]), 3) &&
           near(asFloat(words[cells + 7]), 2));
    LIBERAFX_CHECK(words.size() == cells + 8);
}
} // namespace

int main()
{
    validation();
    sampling();
    overlapAndSelf();
    packing();
    return 0;
}
