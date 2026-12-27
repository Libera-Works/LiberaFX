#include "../../Source/Fields/LbWorldField.h"
#include "../../Source/Fields/LbWorldFieldFluids.h"
#include "../../Source/Fields/LbWorldFieldKinds.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Fields/LbFluidGridShare.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"
#include "../TestCheck.h"
#include <array>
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

// A 2 x 1 x 1 grid over a 2 m x 1 m x 1 m box at domain [0, 2] x [0, 1] x [0, 1]: velocity x 1 then 3, density 0.5 then 2,
// temperature 0 then 300.
std::shared_ptr<wf::Fluid> fluid(const wf::Matrix &domainToWorld, std::vector<std::string> tags, std::uintptr_t instance, std::uint32_t *readers)
{
    auto out = std::make_shared<wf::Fluid>();
    const double boxMin[3] = {0, 0, 0}, boxSize[3] = {2, 1, 1};
    const std::uint32_t dims[3] = {2, 1, 1};
    const float cells[8] = {1, 0, 0, liberafx::gpu::packFluidCell({0.5f, 0}), 3, 0, 0, liberafx::gpu::packFluidCell({2, 300})};
    LIBERAFX_CHECK(wf::detail::makeFluid(domainToWorld, boxMin, boxSize, dims, cells, *out));
    out->tags = std::move(tags);
    out->instance = instance;
    out->readers = readers;
    return out;
}

wf::Definition collect(std::vector<std::string> query)
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::CollectFluids;
    definition.queryTags = std::move(query);
    definition.strength = 2;
    definition.maxSources = 4;
    definition.cpu = true;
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
    LIBERAFX_CHECK(wf::detail::makeFluid(singular, boxMin, boxSize, one, cell, out));
    singular[0] = NAN;
    LIBERAFX_CHECK(!wf::detail::makeFluid(singular, boxMin, boxSize, one, cell, out));
    LIBERAFX_CHECK(wf::detail::makeFluid(wf::kLbIdentity, boxMin, boxSize, one, cell, out));
}

// A fluid that grows from nothing (Draw Matrix of scale 0) is a source from the start, but no point is in it.
void scaledToNothing()
{
    auto frame = wf::Frame{};
    std::uint32_t collected = 0;
    frame.addFluid(fluid({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, {"Smoke"}, 1, &collected));
    const auto definitions = std::vector<wf::Definition>{collect({"Smoke"})};
    const auto *view = frame.bind(&definitions, 2, definitions, wf::kLbIdentity);
    const double p[3] = {0, 0, 0};
    LIBERAFX_CHECK(collected != 0 && wf::sample(*view, 0, p).inside == 0 && wf::sample(*view, 0, p).count == 0);
}

void sampling()
{
    // The domain is turned 90 degrees about Z (domain x -> world y) and moved to (10, 0, 0).
    auto domainToWorld = wf::Matrix{0, -1, 0, 10, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::uint32_t collected = 0, other = 0;
    auto frame = wf::Frame{};
    frame.addFluid(fluid(domainToWorld, {"Smoke"}, 1, &collected));
    frame.addFluid(fluid(domainToWorld, {"Water"}, 1, &other));
    const auto definitions = std::vector<wf::Definition>{collect({"Smoke"})};
    const auto *view = frame.bind(&definitions, 2, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK(collected == liberafx::gpu::kLbFluidReadByCpu && other == 0);
    // Halfway between the two cell centres (domain x 1.0): velocity 2 along domain x = world y, density 1.25.
    const double middle[3] = {9.5, 1.0, 0.5};
    auto sample = wf::sample(*view, 0, middle);
    LIBERAFX_CHECK(sample.inside == 1 && sample.count == 1);
    LIBERAFX_CHECK(near(sample.velocity[0], 0) && near(sample.velocity[1], 2) && near(sample.velocity[2], 0));
    LIBERAFX_CHECK(near(sample.force[1], 4) && near(sample.direction[1], 1));
    LIBERAFX_CHECK(near(sample.influence, 1) && near(sample.density, 1.25) && near(sample.temperature, 150));
    // At the first cell centre: velocity 1, density 0.5.
    const double first[3] = {9.5, 0.5, 0.5};
    sample = wf::sample(*view, 0, first);
    LIBERAFX_CHECK(near(sample.velocity[1], 1) && near(sample.influence, 0.5));
    // On the face, also when a turned fluid rounds the point out by a hair: inside.
    const double face[3] = {9.5, 0.5, -1e-6};
    LIBERAFX_CHECK(near(wf::sample(*view, 0, face).velocity[1], 1));
    // Outside the box: nothing.
    const double outside[3] = {9.5, 3, 0.5};
    sample = wf::sample(*view, 0, outside);
    LIBERAFX_CHECK(sample.inside == 0 && near(sample.velocity[1], 0) && near(sample.influence, 0));
}

void overlapAndSelf()
{
    auto frame = wf::Frame{};
    std::uint32_t a = 0, b = 0;
    frame.addFluid(fluid(wf::kLbIdentity, {"Smoke"}, 1, &a));
    frame.addFluid(fluid(wf::kLbIdentity, {"Smoke"}, 2, &b));
    // Instance 1 reads: its own fluid is excluded by default.
    auto definitions = std::vector<wf::Definition>{collect({"Smoke"})};
    const double p[3] = {0.5, 0.5, 0.5};
    auto sample = wf::sample(*frame.bind(&definitions, 1, definitions, wf::kLbIdentity), 0, p);
    LIBERAFX_CHECK(a == 0 && b != 0 && sample.count == 1 && near(sample.velocity[0], 1));
    // Including itself, the two overlapping fluids add up.
    definitions[0].excludeSelf = false;
    sample = wf::sample(*frame.bind(&definitions, 1, definitions, wf::kLbIdentity), 0, p);
    LIBERAFX_CHECK(a != 0 && sample.count == 2 && near(sample.velocity[0], 2) && near(sample.influence, 0.5));
    const double hot[3] = {1.5, 0.5, 0.5};
    LIBERAFX_CHECK(near(wf::sample(*frame.bind(&definitions, 1, definitions, wf::kLbIdentity), 0, hot, wf::NeedTemperature).temperature, 600));
    // At most maxSources fluids.
    definitions[0].maxSources = 1;
    const auto *view = frame.bind(&definitions, 1, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK((*view->bindings)[0].fluids.size() == 1 && (*view->bindings)[0].truncated);
}

// #455: a GPU reader's block holds no cells. It names the grid, and the engine places it with the matrix of its own frame.
void packing()
{
    namespace pack = liberafx::world_field_pack;
    // The fluid is turned about an axis that is none of the box's, larger than life, and moved.
    const auto c = std::cos(0.7), s = std::sin(0.7);
    const auto turned = wf::multiply(wf::Matrix{c, -s, 0, 3, s, c, 0, -2, 0, 0, 1, 5, 0, 0, 0, 1},
        wf::Matrix{1.5, 0, 0, 0, 0, 1.5 * s, -1.5 * c, 0, 0, 1.5 * c, 1.5 * s, 0, 0, 0, 0, 1});
    auto reader = std::uint32_t{};
    auto near1 = fluid(turned, {"Smoke"}, 1, &reader), far2 = fluid(turned, {"Smoke"}, 2, nullptr), none = fluid(turned, {"Smoke"}, 2, nullptr);
    near1->grid = 7;
    far2->grid = 9;
    near1->gpuDims = far2->gpuDims = {2, 1, 1};
    far2->shift = {100, 0, -20};
    auto frame = wf::Frame{};
    for (const auto &item : {near1, far2, none}) frame.addFluid(item);
    auto definitions = std::vector<wf::Definition>{collect({"Smoke"})};
    definitions[0].excludeSelf = false;
    definitions[0].cpu = false;
    definitions[0].gpu = true;
    auto words = std::vector<std::uint32_t>{};
    wf::pack(*frame.bind(&definitions, 1, definitions, wf::kLbIdentity), words);
    LIBERAFX_CHECK(reader == liberafx::gpu::kLbFluidReadByGpu);
    const auto base = wf::kLbPackHeaderWords;
    LIBERAFX_CHECK(words[base + 0] == static_cast<std::uint32_t>(wf::Kind::CollectFluids) && words[base + 4] == 3);
    const auto header = std::size_t{words[base + 5]};
    // Nothing is placed yet: every fluid stands still. The third one has no grid on the GPU and stays so.
    for (std::size_t index = 0; index < 3; ++index) LIBERAFX_CHECK(words[header + index * pack::kLbFluidHeaderWords + 15] == 0);
    LIBERAFX_CHECK(words.size() == header + 3 * pack::kLbFluidHeaderWords + 1 + 2 * pack::kLbFluidGridWords);
    LIBERAFX_CHECK(pack::fluidGridCount(words.data(), words.size()) == 2);
    auto first = pack::FluidGridRead{}, second = pack::FluidGridRead{};
    LIBERAFX_CHECK(pack::fluidGrid(words.data(), words.size(), 0, first) && pack::fluidGrid(words.data(), words.size(), 1, second));
    LIBERAFX_CHECK(!pack::fluidGrid(words.data(), words.size(), 2, second));
    LIBERAFX_CHECK(first.grid == 7 && !first.otherEffect && second.grid == 9 && second.otherEffect);
    LIBERAFX_CHECK(first.header == header && second.header == header + pack::kLbFluidHeaderWords);
    LIBERAFX_CHECK(first.cells >= words.size() && first.cells % 4 == 0 && first.cellCount == 2 && second.cells == first.cells + 8);
    LIBERAFX_CHECK(pack::blockWords(words.data(), words.size()) == second.cells + 8);

    const double boxMin[3] = {0, 0, 0}, boxSize[3] = {2, 1, 1};
    const std::uint32_t dims[3] = {2, 1, 1}, others[3] = {1, 2, 1};
    auto flat = turned;
    flat[2] = flat[6] = flat[10] = 0;
    LIBERAFX_CHECK(!pack::placeFluidGrid(words.data(), words.size(), 0, flat.data(), boxMin, boxSize, dims));
    for (std::size_t row = 0; row < 3; ++row) // the shader's grid coordinate is -1 at every point
        for (std::size_t k = 0; k < 4; ++k) LIBERAFX_CHECK(asFloat(words[header + row * 4 + k]) == (k == 3 ? -1.0f : 0.0f));
    LIBERAFX_CHECK(!pack::placeFluidGrid(words.data(), words.size(), 0, turned.data(), boxMin, boxSize, others));
    LIBERAFX_CHECK(!pack::placeFluidGrid(words.data(), words.size(), 2, turned.data(), boxMin, boxSize, dims));
    LIBERAFX_CHECK(words[header + 15] == 0);
    for (auto index = 0u; index < 2; ++index)
        LIBERAFX_CHECK(pack::placeFluidGrid(words.data(), words.size(), index, turned.data(), boxMin, boxSize, dims));
    // What the shader makes of the block is what the CPU reads: the same place in the grid, the same velocity.
    const double p[3] = {3.4, -1.7, 5.9}, local[3] = {1, -2, 0.5};
    double g[3], v[3];
    wf::transformPoint(near1->worldToGrid, p, g);
    wf::transformVector(turned, local, v);
    for (auto index = 0u; index < 2; ++index)
    {
        const auto at = header + index * pack::kLbFluidHeaderWords;
        const double shift[3] = {index * 100.0, 0, index * -20.0};
        for (std::size_t row = 0; row < 3; ++row)
        {
            auto grid = double(asFloat(words[at + row * 4 + 3])), velocity = 0.0;
            for (std::size_t k = 0; k < 3; ++k)
            {
                grid += asFloat(words[at + row * 4 + k]) * (p[k] + shift[k]);
                velocity += asFloat(words[at + 16 + row * 4 + k]) * local[k];
            }
            LIBERAFX_CHECK(near(grid, g[row], 1e-4) && near(velocity, v[row], 1e-5));
        }
        LIBERAFX_CHECK(words[at + 12] == 2 && words[at + 13] == 1 && words[at + 14] == 1);
    }
    LIBERAFX_CHECK(words[header + 15] == first.cells && words[header + pack::kLbFluidHeaderWords + 15] == second.cells);
    // A reader on the CPU alone keeps no room for the grids.
    definitions[0].cpu = true;
    definitions[0].gpu = false;
    auto own = std::vector<std::uint32_t>{};
    wf::pack(*frame.bind(&definitions, 1, definitions, wf::kLbIdentity), own);
    LIBERAFX_CHECK(pack::fluidGridCount(own.data(), own.size()) == 0 && pack::blockWords(own.data(), own.size()) == own.size());
    // A block without fluids needs only its own words; one that is cut off names no grid.
    LIBERAFX_CHECK(pack::blockWords(words.data(), pack::kLbHeaderWords) == pack::kLbHeaderWords);
    LIBERAFX_CHECK(pack::fluidGridCount(words.data(), words.size() - 1) == 0 && pack::fluidGridCount(nullptr, 0) == 0);
}

// #455: only what something on the CPU reads is read back, also through a Composite or a Simulation.
void readers()
{
    auto fields = std::vector<wf::Definition>(7);
    for (const auto row : {0, 1, 2, 6}) fields[static_cast<std::size_t>(row)] = collect({"Smoke"});
    for (auto &field : fields) field.cpu = false;
    fields[3].kind = fields[4].kind = wf::Kind::Composite;
    fields[3].first = 0;
    fields[3].steps.push_back({wf::CompositeOp::Blend, 1, 5, 0.5});
    fields[4].first = 1;
    fields[4].gpu = true;
    fields[5].kind = wf::Kind::Simulation;
    fields[5].source = 2;
    auto marked = fields;
    wf::markReaders(marked, {3});
    // 0 and 1 through the Composite, 2 through the Simulation that the Composite takes as its weight, 6 by nobody.
    LIBERAFX_CHECK(marked[0].cpu && marked[1].cpu && marked[2].cpu && marked[5].cpu && !marked[4].cpu && !marked[6].cpu);
    LIBERAFX_CHECK(!marked[0].gpu && marked[1].gpu && !marked[2].gpu && !marked[6].gpu);
    marked = fields;
    wf::markReaders(marked, {});
    LIBERAFX_CHECK(!marked[0].cpu && !marked[1].cpu && marked[2].cpu && marked[1].gpu);
    wf::markReaders(marked, {wf::kLbNoField});
    for (const auto &field : marked) LIBERAFX_CHECK(field.cpu);
}
// #455: which grid each reader takes, whatever the order of the effects. A buffer is a number here.
void sharing()
{
    namespace pack = liberafx::world_field_pack;
    auto near1 = fluid(wf::kLbIdentity, {"Smoke"}, 1, nullptr), far2 = fluid(wf::kLbIdentity, {"Smoke"}, 2, nullptr);
    near1->grid = 7;
    far2->grid = 9;
    near1->gpuDims = far2->gpuDims = {2, 1, 1};
    auto frame = wf::Frame{};
    frame.addFluid(near1);
    frame.addFluid(far2);
    auto definitions = std::vector<wf::Definition>{collect({"Smoke"})};
    definitions[0].excludeSelf = false;
    definitions[0].gpu = true;
    auto packed = std::vector<std::uint32_t>{};
    wf::pack(*frame.bind(&definitions, 1, definitions, wf::kLbIdentity), packed);

    auto share = liberafx::gpu::FluidGridShare<int>{};
    auto grid = liberafx::gpu::FluidFieldGrid{};
    grid.dims[0] = 2;
    grid.boxSize[0] = 2; // a cell is one metre, so a header holds the frame as it is
    auto matrix = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto kept = 0;
    const auto step = [&](std::uint32_t id, int buffer, std::uint64_t number) {
        share.beginStep(id, [&](int now, int &before) {
            LIBERAFX_CHECK(now == buffer);
            before = -buffer;
            ++kept;
            return true;
        });
        matrix[3] = static_cast<double>(number);
        share.made(id, buffer, grid, matrix, number);
    };
    // The buffers that a reader copies, and the frame that each header was placed with.
    const auto read = [&](std::uint64_t number, bool late) {
        auto words = packed;
        auto taken = std::vector<int>{};
        share.place(words.data(), words.size(), number, late, [&](int cells, std::uint32_t, std::uint32_t count) {
            LIBERAFX_CHECK(count == 2);
            taken.push_back(cells);
        });
        const auto header = std::size_t{words[wf::kLbPackHeaderWords + 5]};
        for (auto index = 0u; index < 2; ++index)
        {
            const auto at = header + index * pack::kLbFluidHeaderWords;
            taken.push_back(words[at + 15] == 0 ? -1 : static_cast<int>(-asFloat(words[at + 3])));
        }
        return taken;
    };
    LIBERAFX_CHECK(read(1, false) == (std::vector<int>{-1, -1})); // no grid yet: both stand still
    step(7, 70, 1);
    step(9, 90, 1);
    // Its own effect's fluid: this frame. The other effect's came first, and nobody has kept its last grid yet.
    LIBERAFX_CHECK(read(1, false) == (std::vector<int>{70, 1, -1}) && kept == 0);
    // The next frame, before the other effect plays and after: the same grid, of frame 1.
    step(7, 70, 2);
    LIBERAFX_CHECK(read(2, false) == (std::vector<int>{70, 90, 2, 1}) && kept == 0);
    step(9, 90, 2);
    LIBERAFX_CHECK(read(2, false) == (std::vector<int>{70, -90, 2, 1}) && kept == 1);
    // A fluid takes the frame before of every fluid.
    LIBERAFX_CHECK(read(2, true) == (std::vector<int>{-90, -1, 1}));
    step(7, 70, 3);
    step(9, 90, 3);
    LIBERAFX_CHECK(read(3, true) == (std::vector<int>{-70, -90, 2, 2}) && kept == 3);
    // A fluid that stepped without a grid (nobody read it) has none, and neither has one that is gone.
    share.beginStep(7, [](int, int &) { return true; });
    LIBERAFX_CHECK(share.remove(9) == -90 && share.remove(9) == 0);
    LIBERAFX_CHECK(read(4, false) == (std::vector<int>{-1, -1}));
}

// #455: the row of a Fluid 2D / 3D. Two instances of a group each have a fluid with the same tag, and the root has one: a reader
// gets the one of the scope that owns the row, by how many scopes up that is.
void rows()
{
    const auto tag = wf::kLbInternalTag + ".fluid.a";
    auto readers = std::array<std::uint32_t, 4>{};
    const auto scoped = [&](std::uintptr_t instance, std::uint64_t scope, double velocity, std::uint32_t &reader) {
        auto item = fluid(wf::kLbIdentity, {tag}, instance, &reader);
        item->scope = scope;
        item->cells[0] = static_cast<float>(velocity);
        return item;
    };
    auto frame = wf::Frame{};
    frame.addFluid(scoped(1, 0, 10, readers[0]));
    frame.addFluid(scoped(1, 21, 21, readers[1]));
    frame.addFluid(scoped(1, 22, 22, readers[2]));
    frame.addFluid(scoped(2, 22, 99, readers[3])); // another effect
    auto definitions = std::vector<wf::Definition>{collect({tag}), collect({"Smoke"})};
    definitions[0].selfOnly = definitions[0].local = true;
    definitions[0].excludeSelf = false;
    definitions[0].maxSources = 1;
    definitions[1].mode = wf::QueryMode::None; // sees every fluid but those that only their own rows read
    definitions[1].excludeSelf = false;
    const double p[3] = {0.5, 0.5, 0.5};
    const auto velocity = [&](std::uint8_t depth, const std::vector<std::uint64_t> *scopes) {
        definitions[0].localDepth = depth;
        const auto *view = frame.bind(&definitions, 1, definitions, wf::kLbIdentity, 0, nullptr, nullptr, scopes);
        LIBERAFX_CHECK((*view->bindings)[1].fluids.empty());
        return wf::sample(*view, 0, p).velocity[0];
    };
    const auto child = std::vector<std::uint64_t>{22, 0}, nested = std::vector<std::uint64_t>{31, 21, 0};
    LIBERAFX_CHECK(near(velocity(0, nullptr), 10) && readers == (std::array<std::uint32_t, 4>{1, 0, 0, 0}));
    LIBERAFX_CHECK(near(velocity(0, &child), 22) && near(velocity(1, &child), 10));
    LIBERAFX_CHECK(near(velocity(0, &nested), 0) && near(velocity(1, &nested), 21) && near(velocity(2, &nested), 10));
    LIBERAFX_CHECK(velocity(wf::kLbLocalHidden, &child) == 0 && velocity(1, nullptr) == 0 && readers[3] == 0);

    // The density is not cut at 1 as the influence is; that of every other Field is its influence.
    definitions[0].localDepth = 0;
    definitions[1] = {};
    definitions[1].kind = wf::Kind::Procedural;
    definitions[1].pattern = wf::Pattern::Gradient;
    definitions[1].end = {2, 0, 0};
    definitions.push_back({});
    definitions[2].kind = wf::Kind::Composite;
    definitions[2].steps.push_back({wf::CompositeOp::Multiply, 1, wf::kLbNoField, 0.5});
    const double dense[3] = {1.5, 0.5, 0.5};
    const auto *view = frame.bind(&definitions, 1, definitions, wf::kLbIdentity);
    LIBERAFX_CHECK(near(wf::sample(*view, 0, dense).density, 2) && near(wf::sample(*view, 0, dense).influence, 1));
    LIBERAFX_CHECK(near(wf::sample(*view, 1, dense, wf::NeedDensity).density, 0.75) && near(wf::sample(*view, 2, dense).density, 1.5));
    LIBERAFX_CHECK(near(wf::sample(*view, 1, dense).temperature, 0) && near(wf::sample(*view, 2, dense).temperature, 225));
}

// #455: Carry Field, and the answer that masks or weighs. A Field that changes evenly along x, carried by an even flow, is the
// Field half of the Carry's seconds upstream, at every moment.
void carrying()
{
    auto definitions = std::vector<wf::Definition>(4);
    auto frame = wf::Frame{};
    frame.addFluid(fluid(wf::kLbIdentity, {"Smoke"}, 2, nullptr));
    definitions[0] = collect({"Smoke"});
    definitions[1].kind = wf::Kind::Procedural;
    definitions[1].pattern = wf::Pattern::Gradient;
    definitions[1].offset = {-8, 0, 0};
    definitions[1].end = {16, 0, 0};
    definitions[2].kind = definitions[3].kind = wf::Kind::Composite;
    definitions[2].first = 1;
    definitions[2].steps.push_back({wf::CompositeOp::Carry, 0, wf::kLbNoField, 0.4});
    definitions[3] = definitions[2];
    definitions[3].steps.insert(definitions[3].steps.begin(), {wf::CompositeOp::Add, 1, wf::kLbNoField, 0.5});
    definitions[3].steps.push_back({wf::CompositeOp::Multiply, 0, wf::kLbNoField, 0.5, wf::CompositeBy::Density});
    definitions[3].steps.push_back({wf::CompositeOp::Blend, 1, 0, 0.5, wf::CompositeBy::Temperature});
    const double slow[3] = {0.4, 0.5, 0.5}, fast[3] = {1.6, 0.5, 0.5}, outside[3] = {3, 0.5, 0.5};
    const auto slope = [](double x) { return (x + 8) / 16; };
    for (const auto time : {0.0, 0.05, 0.1, 0.2, 0.33, 7.77})
    {
        const auto *view = frame.bind(&definitions, 1, definitions, wf::kLbIdentity, time);
        LIBERAFX_CHECK(near(wf::sample(*view, 2, slow).influence, slope(0.4 - 0.2 * 1)));
        LIBERAFX_CHECK(near(wf::sample(*view, 2, fast).influence, slope(1.6 - 0.2 * 3)));
        LIBERAFX_CHECK(near(wf::sample(*view, 2, outside, wf::NeedInfluence).influence, slope(3))); // no flow there
        // Before the Carry at the place upstream, after it at the place itself: the density 0.5, and a temperature of 0 or 300.
        LIBERAFX_CHECK(near(wf::sample(*view, 3, slow).force[0], slope(0.2) * 2 * 0.5) && near(wf::sample(*view, 3, fast).force[0], slope(1.6)));
        auto words = std::vector<std::uint32_t>{};
        wf::pack(*view, words);
        LIBERAFX_CHECK(words[32 + 2 * 24 + 7] == 1 && words[32 + 3 * 24 + 7] == 2 && words[words[32 + 3 * 24 + 5] + 8] == (1u | 1u << 8));
    }
    // One reading alone has all the weight when the other starts again.
    const auto *view = frame.bind(&definitions, 1, definitions, wf::kLbIdentity, 0.4);
    LIBERAFX_CHECK(near((*view->bindings)[2].steps[0].phase, 0, 1e-12));
    // Who reads the carried Field reads the flow.
    for (auto &definition : definitions) definition.cpu = false;
    wf::markReaders(definitions, {3});
    LIBERAFX_CHECK(definitions[0].cpu && definitions[1].cpu && !definitions[2].cpu);
}

// #455: a carried Noise does not come back with the beat of the Carry, and shows no jump where a reading begins anew.
void carryingNoise()
{
    auto definitions = std::vector<wf::Definition>(3);
    auto frame = wf::Frame{};
    frame.addFluid(fluid(wf::kLbIdentity, {"Smoke"}, 2, nullptr));
    definitions[0] = collect({"Smoke"});
    definitions[1].kind = wf::Kind::Procedural;
    definitions[1].pattern = wf::Pattern::Noise;
    definitions[1].frequency = 7;
    definitions[1].octaves = 1;
    definitions[1].speed = 0;
    definitions[2].kind = wf::Kind::Composite;
    definitions[2].first = 1;
    const auto seconds = 0.4;
    definitions[2].steps.push_back({wf::CompositeOp::Carry, 0, wf::kLbNoField, seconds});
    const auto at = [&](double time, double x) {
        const auto *view = frame.bind(&definitions, 1, definitions, wf::kLbIdentity, time);
        const double p[3] = {x, 0.5, 0.5};
        return wf::sample(*view, 2, p).influence;
    };
    // How unlike the pictures of two times are, beside pictures that have nothing in common: 0 the same, about 1 different.
    const auto unlike = [&](double a, double b) {
        auto sum = 0.0, mean = 0.0, square = 0.0;
        const auto count = 200;
        for (auto i = 0; i < count; ++i)
        {
            const auto x = 1.4 + 0.55 * i / count, va = at(a, x), vb = at(b, x);
            sum += (va - vb) * (va - vb);
            mean += va / count;
            square += va * va / count;
        }
        return sum / count / (2 * (square - mean * mean));
    };
    // The contrast of the picture does not beat: in the middle of a mix it is what it is when one reading is alone.
    const auto contrast = [&](double phase) {
        auto sum = 0.0;
        for (auto turn = 0; turn < 40; ++turn)
        {
            auto mean = 0.0, square = 0.0;
            for (auto i = 0; i < 100; ++i)
            {
                const auto value = at((turn + phase) * seconds, 1.4 + 0.55 * i / 100);
                mean += value / 100;
                square += value * value / 100;
            }
            sum += square - mean * mean;
        }
        return std::sqrt(sum / 40);
    };
    LIBERAFX_CHECK(near(contrast(0.25) / contrast(0), 1, 0.12));
    auto returns = 0.0;
    for (auto beat = 1; beat <= 8; ++beat) returns += unlike(0.13, 0.13 + beat * seconds / 2) / 8;
    LIBERAFX_CHECK(returns > 0.5);
    for (const auto start : {seconds / 2, seconds, 3 * seconds / 2, 40 * seconds}) LIBERAFX_CHECK(unlike(start - 1e-6, start + 1e-6) < 1e-6);
    LIBERAFX_CHECK(at(0.13, 1.6) == at(0.13, 1.6)); // the time alone decides
    LIBERAFX_CHECK(near(at(0.13, 3), at(5.31, 3))); // no flow there: the Noise itself, at rest

    // Where the flow gets slow the Noise comes back to its place without an edge.
    auto binding = wf::Binding{};
    wf::detail::bindProcedural(definitions[1], wf::kLbIdentity, binding);
    const auto noise = [&](double reach) {
        const double p[3] = {1.6, 0.5, 0.5};
        auto result = wf::Sample{};
        double direction[3]{}, force[3]{}, nearest[3]{}, tangent[3]{};
        auto hasTangent = false;
        const auto anew = wf::detail::anewReading(5, reach, 0.5);
        wf::detail::sampleProcedural(binding, p, result, direction, force, nearest, tangent, hasTangent, wf::NeedAll, reach < 0 ? nullptr : &anew);
        return result.influence;
    };
    LIBERAFX_CHECK(noise(0) == noise(-1) && near(noise(0.001), noise(0), 1e-3) && std::abs(noise(0.2) - noise(0)) > 1e-3);
    for (auto reach = 0.0; reach < 0.2; reach += 0.001) LIBERAFX_CHECK(near(noise(reach), noise(reach + 0.001), 0.05));
}

// #455: density and temperature share a float of the coarse cell. It is an ordinary number whatever they are.
void cellState()
{
    namespace gpu = liberafx::gpu;
    for (const auto value : {0.0f, 1.0f, 0.5f, 2.0f, 1500.0f, 65504.0f})
        for (const auto other : {0.0f, 3.0f, 65504.0f})
        {
            const auto cell = gpu::packFluidCell({value, other});
            const auto state = gpu::unpackFluidCell(cell);
            LIBERAFX_CHECK(std::isnormal(cell) && state.density == value && state.temperature == other);
        }
    const auto fine = gpu::unpackFluidCell(gpu::packFluidCell({0.123456f, 1234.567f}));
    LIBERAFX_CHECK(near(fine.density / 0.123456f, 1, 5e-4) && near(fine.temperature / 1234.567f, 1, 5e-4));
    const auto cut = gpu::unpackFluidCell(gpu::packFluidCell({-1, 1e9f}));
    LIBERAFX_CHECK(cut.density == 0 && cut.temperature == 65504);
    const auto none = gpu::unpackFluidCell(0);
    LIBERAFX_CHECK(none.density == 0 && none.temperature == 0);
}

// #455: the grid for GPU readers is finer than that of the CPU, and fills the same box where the domain is a multiple of both.
void sizes()
{
    namespace gpu = liberafx::gpu;
    const auto dims = [](const gpu::FluidFieldGrid &grid, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
        return grid.dims[0] == x && grid.dims[1] == y && grid.dims[2] == z;
    };
    const auto thickness = [](const gpu::FluidFieldGrid &grid) { return grid.boxSize[2]; };
    auto volume = gpu::Fluid3DSettings{};
    volume.width = volume.height = volume.depth = 64;
    LIBERAFX_CHECK(dims(gpu::kLbFluid3DFieldGrid(volume), 32, 32, 32));
    LIBERAFX_CHECK(dims(gpu::kLbFluid3DFieldGrid(volume, gpu::kLbFluidFieldGpuLimit), 64, 64, 64));
    volume.width = volume.height = volume.depth = 128;
    LIBERAFX_CHECK(dims(gpu::kLbFluid3DFieldGrid(volume, gpu::kLbFluidFieldGpuLimit), 64, 64, 64));
    auto plane = gpu::Fluid2DSettings{};
    plane.width = plane.height = 256;
    const auto cpu = gpu::kLbFluid2DFieldGrid(plane), fine = gpu::kLbFluid2DFieldGrid(plane, gpu::kLbFluidFieldGpuLimit);
    LIBERAFX_CHECK(dims(cpu, 64, 64, 1) && dims(fine, 256, 256, 1));
    // One depth for every reader, however fine the grid is: the same points are in both.
    for (auto k = 0; k < 3; ++k) LIBERAFX_CHECK(near(cpu.boxMin[k], fine.boxMin[k], 1e-6) && near(cpu.boxSize[k], fine.boxSize[k], 1e-6));
    LIBERAFX_CHECK(thickness(cpu) == gpu::kLbFluid2DAnyDepth);
    plane.fieldDepth = 0.25f;
    LIBERAFX_CHECK(thickness(gpu::kLbFluid2DFieldGrid(plane)) == 0.25 && gpu::kLbFluid2DFieldGrid(plane).boxMin[2] == -0.125);
    LIBERAFX_CHECK(thickness(gpu::kLbFluid2DFieldGrid(plane, gpu::kLbFluidFieldGpuLimit)) == 0.25);
}
} // namespace

int main()
{
    validation();
    scaledToNothing();
    sampling();
    overlapAndSelf();
    packing();
    readers();
    sharing();
    rows();
    carrying();
    carryingNoise();
    cellState();
    sizes();
    return 0;
}
