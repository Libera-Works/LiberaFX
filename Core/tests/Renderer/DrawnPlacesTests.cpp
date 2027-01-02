// #573 docs/design/model-velocity.md: where a model was drawn in the frame before. By particle, not by draw order.
#include "liberafx/engine/Renderer/LbDrawnPlaces.h"
#include "../TestCheck.h"

#include <array>

using namespace liberafx;

namespace {

struct Draw final {
    DrawnPlaces places;
    // Draws the particle at x and gives the x of the frame before.
    auto at(std::uint32_t slot, std::uint32_t mark, double age, double x) -> double
    {
        auto now = std::array<double, 12>{};
        auto before = std::array<double, 12>{};
        now[11] = x;
        now[0] = slot + 1.0; // the whole matrix comes along
        places.move({slot, mark}, age, now.data(), before.data());
        LIBERAFX_CHECK(before[0] == now[0]);
        return before[11];
    }
};

// The entries of CPU particles in tables on the GPU that two draws share.
void entries()
{
    auto first = PlaceMember{}, second = PlaceMember{};
    const CpuParticlePlace three[] = {{4, 1}, {0, 2}, {1, 3}}, two[] = {{0, 1}, {2, 2}};
    PlaceEntry out[3]{}, other[2]{};
    constexpr auto none = 0xffffffffu;
    LIBERAFX_CHECK(addPlaceEntries(first, 7, 10, 0, three, 3, out) == 5 && addPlaceEntries(second, 7, 10, 5, two, 2, other) == 8);
    LIBERAFX_CHECK(out[0].now == 4 && out[1].now == 0 && out[2].now == 1 && other[0].now == 5 && other[1].now == 7);
    LIBERAFX_CHECK(out[0].before == none && other[1].before == none);
    LIBERAFX_CHECK(out[0].mark != other[0].mark); // the same mark in two draws
    const auto mark = out[0].mark;

    // The other draw comes first now: each finds its own entries of the frame before. Twice in the frame: the same answer.
    for (auto time = 0; time < 2; ++time) {
        LIBERAFX_CHECK(addPlaceEntries(second, 7, 11, 0, two, 2, other) == 3 && addPlaceEntries(first, 7, 11, 3, three, 3, out) == 8);
        LIBERAFX_CHECK(other[0].before == 5 && other[1].before == 7 && other[0].now == 0 && other[1].now == 2);
        LIBERAFX_CHECK(out[0].before == 4 && out[2].before == 1 && out[0].now == 7 && out[0].mark == mark);
    }
    // Other tables, then a frame left out: no place before.
    LIBERAFX_CHECK(addPlaceEntries(first, 8, 12, 0, three, 3, out) == 5 && out[0].before == none);
    LIBERAFX_CHECK(addPlaceEntries(first, 8, 13, 0, three, 3, out) == 5 && out[0].before == 4);
    LIBERAFX_CHECK(addPlaceEntries(first, 8, 15, 0, three, 3, out) == 5 && out[0].before == none);
    LIBERAFX_CHECK(addPlaceEntries(first, 8, 16, 2, nullptr, 0, nullptr) == 2); // no particles
    // The game put the draw somewhere else: no place before in this frame, also when it is made twice; the next frame has one again.
    LIBERAFX_CHECK(addPlaceEntries(second, 8, 20, 0, two, 2, other) == 3);
    LIBERAFX_CHECK(addPlaceEntries(second, 8, 21, 0, two, 2, other, true) == 3 && other[0].before == none && other[1].before == none);
    LIBERAFX_CHECK(addPlaceEntries(second, 8, 21, 0, two, 2, other) == 3 && other[0].before == none);
    LIBERAFX_CHECK(addPlaceEntries(second, 8, 22, 0, two, 2, other) == 3 && other[1].before == 2);
}

} // namespace

int main()
{
    auto draw = Draw{};
    draw.places.frame(10);
    LIBERAFX_CHECK(draw.at(0, 1, 0.0, 1) == 1 && draw.at(1, 2, 0.0, 2) == 2 && draw.at(2, 3, 0.0, 3) == 3); // new: where it is now

    // The draw order is another one, one particle has died and a new one has its slot.
    draw.places.frame(11);
    LIBERAFX_CHECK(draw.at(2, 3, 0.1, 30) == 3);
    LIBERAFX_CHECK(draw.at(1, 7, 0.0, 20) == 20);
    LIBERAFX_CHECK(draw.at(0, 1, 0.1, 10) == 1);

    // The draw is made twice in one frame: still the frame before, not the first of the two.
    draw.places.frame(12);
    LIBERAFX_CHECK(draw.at(0, 1, 0.2, 100) == 10);
    draw.places.frame(12);
    LIBERAFX_CHECK(draw.at(0, 1, 0.2, 101) == 10);

    // At rest, and then on: no movement is left over.
    draw.places.frame(13);
    LIBERAFX_CHECK(draw.at(0, 1, 0.2, 101) == 101);
    draw.places.frame(14);
    LIBERAFX_CHECK(draw.at(0, 1, 0.3, 102) == 101);

    // Not drawn for a frame (slot 2 since 11), and the whole draw after a gap.
    LIBERAFX_CHECK(draw.at(2, 3, 0.4, 33) == 33);
    draw.places.frame(16);
    LIBERAFX_CHECK(draw.at(0, 1, 0.5, 104) == 104);

    // The effect began again: the same slot and mark, but younger.
    draw.places.frame(17);
    LIBERAFX_CHECK(draw.at(0, 1, 0.0, 5) == 5);
    draw.places.frame(18);
    LIBERAFX_CHECK(draw.at(0, 1, 0.0, 6) == 5); // as old as before counts as the same

    // The game put the effect somewhere else: nothing has moved in that frame, and the next one goes on from there.
    draw.places.frame(19, true);
    LIBERAFX_CHECK(draw.at(0, 1, 0.1, 500) == 500);
    draw.places.frame(20);
    LIBERAFX_CHECK(draw.at(0, 1, 0.2, 501) == 500);

    entries();
    return 0;
}
