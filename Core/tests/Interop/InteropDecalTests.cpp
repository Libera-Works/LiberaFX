// #574 the boxes of a Decal Renderer through the C ABI (liberafx/renderer/Decal.h), from CPU rows (double) and GPU rows (float), against
// liberafx/engine/Renderer/LbDecalBox.h, which Unreal and Godot call directly.
#include "../TestCheck.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbDecalBox.h"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <limits>
#include <vector>

namespace {

constexpr auto stride = 20u;
// Not the order of the slots, and one number that nobody reads.
constexpr int32_t slots[6] = {17, 0, 3, 6, 9, 12};

// Axes turned by a quarter about Z, a box of 2 x 3 x 4 m around (10, 20, 30).
auto rowOf() -> std::vector<double>
{
    return {0, 1, 0, -1, 0, 0, 0, 0, 1, 2, 3, 4, .25, .5, .75, 1, 99, 10, 20, 30};
}

template <class Real>
void check()
{
    constexpr auto big = std::numeric_limits<double>::infinity();
    auto rows = std::vector<Real>{};
    const auto add = [&](std::vector<double> row) { for (const auto value : row) rows.push_back(static_cast<Real>(value)); };
    add(std::vector<double>(stride)); // a dead slot
    add(rowOf());
    auto row = rowOf();
    row[10] = 0; // flat
    add(row);
    row = rowOf();
    row[17] = big;
    add(row);
    row = rowOf();
    row[15] = big; // the alpha
    add(row);
    row = rowOf();
    row[9] = -2; // mirrored: it has a volume
    row[12] = 2; // brighter than white (#647)
    add(row);

    auto input = LiberaDecalRows{};
    input.structSize = sizeof input;
    input.count = 6;
    input.stride = stride;
    std::copy(std::begin(slots), std::end(slots), input.slots);
    if constexpr (sizeof(Real) == 8) input.rows64 = rows.data();
    else input.rows32 = rows.data();
    LiberaDecalBox out[6]{};
    auto count = 9u;
    LIBERAFX_CHECK(libera_decal_boxes(&input, out, &count) == LIBERA_OK && count == 2);
    LIBERAFX_CHECK(out[0].row == 1 && out[1].row == 5 && out[1].box[4] == -2 && out[1].color[0] == 2);
    input.plain = 1;
    LIBERAFX_CHECK(libera_decal_boxes(&input, out, &count) == LIBERA_OK && count == 2 && out[1].color[0] == 1 && out[1].color[1] == .5f);
    // Columns: X times 2, Y times 3, Z times 4, the centre.
    const double expected[12] = {0, -3, 0, 10, 2, 0, 0, 20, 0, 0, 4, 30};
    for (auto index = 0; index < 12; ++index) LIBERAFX_CHECK(out[0].box[index] == expected[index]);
    LIBERAFX_CHECK(out[0].color[0] == .25f && out[0].color[1] == .5f && out[0].color[2] == .75f && out[0].color[3] == 1);
    auto core = liberafx::decal::Box{};
    LIBERAFX_CHECK(liberafx::decal::box(rows.data() + stride, slots, core) && !liberafx::decal::box(rows.data(), slots, core));
    for (auto index = 0u; index < 12; ++index) LIBERAFX_CHECK(core.rows[index] == out[0].box[index]);

    // What cannot be read.
    const auto refused = [&](const LiberaDecalRows& bad) {
        count = 9;
        LIBERAFX_CHECK(libera_decal_boxes(&bad, out, &count) == LIBERA_INVALID_ARGUMENT && count == 0);
    };
    auto bad = input;
    bad.structSize = 8;
    refused(bad);
    bad = input;
    bad.slots[0] = 18; // three numbers do not fit
    refused(bad);
    bad = input;
    bad.slots[5] = -1;
    refused(bad);
    bad = input;
    bad.rows32 = nullptr;
    bad.rows64 = nullptr;
    refused(bad);
    const double cpu[stride]{};
    const float gpu[stride]{};
    bad.rows64 = cpu;
    bad.rows32 = gpu; // both
    refused(bad);
    bad = input;
    bad.count = 0;
    LIBERAFX_CHECK(libera_decal_boxes(&bad, nullptr, &count) == LIBERA_OK && count == 0);
    LIBERAFX_CHECK(libera_decal_boxes(&input, nullptr, &count) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_decal_boxes(&input, out, nullptr) == LIBERA_INVALID_ARGUMENT);
}

} // namespace

int main()
{
    check<double>();
    check<float>();
    // #647 the Draw Stack inside one Global Order, and a Global Order before every place of the one below it.
    LIBERAFX_CHECK(libera_decal_sort_order(0, 0) == 0 && libera_decal_sort_order(0, 1) > 0 && libera_decal_sort_order(1, 0) > libera_decal_sort_order(0, 70000));
    LIBERAFX_CHECK(libera_decal_sort_order(-1, 70000) < 0 && libera_decal_sort_order(-128, 0) < libera_decal_sort_order(-127, 0));
    LIBERAFX_CHECK(liberafx::decal::sortDistance(2, 100) == 20000);
    std::puts("decal boxes: ok");
    return 0;
}
