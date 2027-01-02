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
        auto now = std::array<double, 16>{};
        auto before = std::array<double, 16>{};
        now[12] = x;
        now[0] = slot + 1.0; // the whole matrix comes along
        places.move({slot, mark}, age, now.data(), before.data());
        LIBERAFX_CHECK(before[0] == now[0]);
        return before[12];
    }
};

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
    return 0;
}
