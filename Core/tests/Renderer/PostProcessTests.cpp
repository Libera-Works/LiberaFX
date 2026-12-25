#include "liberafx/engine/Renderer/LbPostProcess.h"
#include "../TestCheck.h"
#include <array>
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

pp::ModuleEntry give(pp::Module module, std::vector<float> values, float weight = 1, std::int32_t priority = 0, pp::Mode mode = pp::Mode::Blend)
{
    auto e = pp::ModuleEntry{};
    e.module = module;
    for (std::size_t lane = 0; lane < values.size(); ++lane) e.values[lane] = values[lane];
    e.weight = weight;
    e.priority = priority;
    e.mode = mode;
    return e;
}

struct Merged
{
    std::array<pp::ModuleEntry, pp::kLbModules> items{};
    std::size_t count = 0;
    const pp::ModuleEntry *find(pp::Module module) const
    {
        for (std::size_t i = 0; i < count; ++i)
            if (items[i].module == module) return &items[i];
        return nullptr;
    }
};
Merged merged(const std::vector<pp::ModuleEntry> &list, const std::vector<float> &weights = {})
{
    auto out = Merged{};
    out.count = pp::mergeModules(list.data(), list.size(), weights.empty() ? nullptr : weights.data(), weights.size(), out.items.data());
    return out;
}

// #526: each module is merged by itself.
void modules()
{
    using pp::Module;
    LIBERAFX_CHECK(merged({}).count == 0 && pp::mergeModules(nullptr, 0, nullptr, 0, nullptr) == 0);
    // 0 changes nothing: the module is off. An unknown number is left out.
    LIBERAFX_CHECK(merged({give(Module::RadialBlur, {0, .2f, .3f}), give(static_cast<Module>(77), {1}), give(static_cast<Module>(0), {1})}).count == 0);

    // Sum, max, clamp; any order.
    std::vector<pp::ModuleEntry> list{give(Module::Flash, {1, 2, 3}, .5f), give(Module::Flash, {1, 0, 100}), give(Module::Vignette, {.3f}),
        give(Module::Vignette, {.8f}, .5f), give(Module::ChromaticAberration, {1})};
    const auto one = merged(list), other = merged({list.rbegin(), list.rend()});
    LIBERAFX_CHECK(one.count == 3 && other.count == 3);
    LIBERAFX_CHECK(one.items[0].module == Module::ChromaticAberration && one.items[2].module == Module::Flash); // by number
    for (std::size_t i = 0; i < one.count; ++i) LIBERAFX_CHECK(one.items[i].values == other.items[i].values);
    const auto &flash = one.find(Module::Flash)->values;
    LIBERAFX_CHECK(near(flash[0], 1.5f) && near(flash[1], 1) && near(flash[2], 64) && near(one.find(Module::Vignette)->values[0], .4f));
    LIBERAFX_CHECK(near(one.find(Module::ChromaticAberration)->values[0], .05f));

    // The centre is averaged by strength times weight.
    const auto blur = merged({give(Module::RadialBlur, {.2f, .1f, 0}), give(Module::RadialBlur, {1, .9f, 1}, .6f)});
    LIBERAFX_CHECK(near(blur.items[0].values[0], .6f) && near(blur.items[0].values[1], .7f) && near(blur.items[0].values[2], .75f));

    // An Override replaces what is below it in its own module only; what is beside or above it comes on top.
    const auto stack = merged({give(Module::Flash, {9, 9, 9}), give(Module::Vignette, {.7f}), give(Module::Flash, {1, 0, 0}, 1, 5, pp::Mode::Override),
        give(Module::Flash, {3, 0, 0}, 1, 5, pp::Mode::Override), give(Module::Flash, {0, 1, 0}, 1, 7), give(Module::Flash, {0, 0, 1}, 0, 9, pp::Mode::Override)});
    LIBERAFX_CHECK(near(stack.find(Module::Flash)->values[0], 2) && near(stack.find(Module::Flash)->values[1], 1) && stack.find(Module::Flash)->values[2] == 0);
    LIBERAFX_CHECK(near(stack.find(Module::Vignette)->values[0], .7f));

    // The game's weights work on the result; a place is not weakened.
    const auto weak = merged({give(Module::RadialBlur, {.8f, .2f, .4f}), give(Module::Flash, {500, 0, 0}), give(Module::Vignette, {1})}, {1, .5f, 1, 1, 0, .25f});
    LIBERAFX_CHECK(weak.count == 2 && near(weak.items[0].values[0], .4f) && near(weak.items[0].values[1], .2f) && near(weak.items[1].values[0], 16));

    // Neither a value nor a weight that is no number gets through.
    const auto junk = merged({give(Module::Flash, {NAN, 1, INFINITY}), give(Module::Vignette, {1}, NAN)});
    LIBERAFX_CHECK(junk.count == 1 && junk.items[0].values[0] == 0 && near(junk.items[0].values[1], 1) && junk.items[0].values[2] == 0);

    // What one Screen gave, its modules give too.
    auto screen = entry(pp::RadialBlur, .6f, .5f);
    screen.values[pp::BlurCentreU] = .25f;
    screen.values[pp::Vignette] = .4f;
    screen.values[pp::Aberration] = .01f;
    screen.values[pp::FlashR] = 3;
    std::uint32_t active = 0;
    const auto block = pp::merge(&screen, 1, active);
    const auto now = merged({give(Module::RadialBlur, {.6f, .25f, .5f}, .5f), give(Module::Vignette, {.4f}, .5f),
        give(Module::ChromaticAberration, {.01f}, .5f), give(Module::Flash, {3, 0, 0}, .5f)});
    LIBERAFX_CHECK(now.find(Module::RadialBlur)->values[0] == block[pp::RadialBlur] && now.find(Module::RadialBlur)->values[1] == block[pp::BlurCentreU] &&
        now.find(Module::Vignette)->values[0] == block[pp::Vignette] && now.find(Module::ChromaticAberration)->values[0] == block[pp::Aberration] &&
        now.find(Module::Flash)->values[0] == block[pp::FlashR]);

    LIBERAFX_CHECK(pp::propertyIndex("PostProcess.RadialBlur.Strength") == 0 && pp::propertyIndex("PostProcess.Weight") == static_cast<int>(pp::kLbModuleProperties));
    LIBERAFX_CHECK(pp::propertyIndex("PostProcess.Weights") == -1 && pp::propertyIndex("Weight") == -1 && pp::propertyIndex(nullptr) == -1);
}
} // namespace

int main()
{
    modules();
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
