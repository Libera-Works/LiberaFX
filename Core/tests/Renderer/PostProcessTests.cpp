#include "liberafx/engine/Renderer/LbPostProcess.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstdio>
#include <vector>

// #112 Post Process merge (docs/design/post-process.md §3).
namespace pp = liberafx::post_process;

namespace
{
bool near(float a, float b) { return std::abs(a - b) < 1e-5f; }
pp::Entry entry(std::size_t parameter, float value, float weight = 1, std::int32_t priority = 0, pp::Mode mode = pp::Mode::Blend)
{
    auto e = pp::Entry{};
    e.values[pp::BlurCentreU] = 0.5f;
    e.values[pp::BlurCentreV] = 0.5f;
    e.values[parameter] = value;
    e.weight = weight;
    e.priority = priority;
    e.mode = mode;
    return e;
}
} // namespace

int main()
{
    std::uint32_t active = 99;
    auto block = pp::merge(nullptr, 0, active);
    LIBERAFX_CHECK(active == 0 && block[pp::Exposure] == 0 && block[pp::BlurCentreU] == 0.5f);

    // Sum and max by parameter, weights scale, order does not matter.
    std::vector<pp::Entry> list{entry(pp::Exposure, 1, 0.5f), entry(pp::Exposure, 2), entry(pp::Vignette, 0.3f), entry(pp::Vignette, 0.6f, 0.5f)};
    block = pp::merge(list.data(), list.size(), active);
    LIBERAFX_CHECK(active == 4 && near(block[pp::Exposure], 2.5f) && near(block[pp::Vignette], 0.3f));
    std::vector<pp::Entry> reversed(list.rbegin(), list.rend());
    LIBERAFX_CHECK(pp::merge(reversed.data(), reversed.size(), active) == block);

    // Clamped to range.
    std::vector<pp::Entry> hot{entry(pp::Exposure, 6), entry(pp::Exposure, 6), entry(pp::Aberration, 1)};
    block = pp::merge(hot.data(), hot.size(), active);
    LIBERAFX_CHECK(near(block[pp::Exposure], 8) && near(block[pp::Aberration], 0.05f));

    // Override at the highest priority replaces lower cards; Blend cards at or above it still add.
    std::vector<pp::Entry> stack{entry(pp::Exposure, 3, 1, 0), entry(pp::Saturation, -1, 1, 5, pp::Mode::Override),
        entry(pp::Saturation, -0.5f, 1, 5, pp::Mode::Override), entry(pp::Exposure, 1, 1, 7)};
    block = pp::merge(stack.data(), stack.size(), active);
    LIBERAFX_CHECK(active == 3 && near(block[pp::Exposure], 1) && near(block[pp::Saturation], -0.75f));

    // The radial blur centre is averaged by blur strength.
    auto left = entry(pp::RadialBlur, 0.2f);
    left.values[pp::BlurCentreU] = 0.1f;
    auto right = entry(pp::RadialBlur, 0.6f);
    right.values[pp::BlurCentreU] = 0.9f;
    std::vector<pp::Entry> blur{left, right};
    block = pp::merge(blur.data(), blur.size(), active);
    LIBERAFX_CHECK(near(block[pp::RadialBlur], 0.6f) && near(block[pp::BlurCentreU], 0.7f) && near(block[pp::BlurCentreV], 0.5f));

    // Non-finite values and zero weights are ignored.
    std::vector<pp::Entry> junk{entry(pp::Exposure, NAN), entry(pp::Exposure, 5, 0)};
    block = pp::merge(junk.data(), junk.size(), active);
    LIBERAFX_CHECK(active == 1 && block[pp::Exposure] == 0);
    std::puts("Post Process merge: sum, max, clamp, override priority, blur centre and junk passed.");
    return 0;
}
