#include "liberafx/engine/Renderer/LbPostProcess.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string_view>

// #526 The values that effects give for the modules of the engine's post process (docs/design/post-process.md §3).
namespace liberafx::post_process
{
namespace post_process_modules_detail
{
float number(float value) noexcept { return std::isfinite(value) ? value : 0.0f; }
float weightOf(const ModuleEntry &entry) noexcept { return std::clamp(number(entry.weight), 0.0f, 1.0f); }

// false: the module changes nothing.
bool mergeOne(Module module, const ModuleEntry *entries, std::size_t count, float controller, ModuleEntry &out) noexcept
{
    // The floor: the highest priority that holds an Override; nothing below it counts.
    auto floor = std::numeric_limits<std::int32_t>::min();
    auto anyOverride = false;
    auto total = 0.0f;
    for (auto i = std::size_t{}; i < count; ++i)
    {
        const auto &entry = entries[i];
        if (entry.module != module || entry.mode != Mode::Override || weightOf(entry) <= 0) continue;
        if (!anyOverride || entry.priority > floor) total = 0;
        floor = anyOverride ? std::max(floor, entry.priority) : entry.priority;
        anyOverride = true;
        if (entry.priority == floor) total += weightOf(entry);
    }
    out = {};
    out.module = module;
    auto changes = false;
    // Overrides at the floor are averaged by weight; the others there or above are added to them.
    const auto share = [&](const ModuleEntry &entry) {
        if (entry.module != module || entry.priority < floor) return 0.0f;
        if (entry.mode != Mode::Override) return weightOf(entry);
        return entry.priority == floor ? weightOf(entry) / std::max(total, 1.0f) : 0.0f;
    };
    for (const auto &property : kLbModulePropertyTable)
    {
        if (property.module != module) continue;
        for (auto lane = std::size_t{property.first}; lane < std::size_t{property.first} + property.count; ++lane)
        {
            auto replaced = 0.0f, value = 0.0f, places = 0.0f;
            for (auto i = std::size_t{}; i < count; ++i)
            {
                const auto &entry = entries[i];
                const auto weight = share(entry);
                if (weight <= 0) continue;
                if (property.combine == Combine::Average)
                {
                    const auto strength = std::max(number(entry.values[0]), 0.0f) * weight;
                    value += number(entry.values[lane]) * strength;
                    places += strength;
                }
                else if (entry.mode == Mode::Override) replaced += number(entry.values[lane]) * weight;
                else if (property.combine == Combine::Max) value = std::max(value, number(entry.values[lane]) * weight);
                else value += number(entry.values[lane]) * weight;
            }
            if (property.combine == Combine::Average) value = places > 0 ? value / places : 0.5f;
            else if (property.combine == Combine::Max) value = std::max(value, replaced);
            else value += replaced;
            value = std::clamp(value, property.low, property.high);
            if (property.combine != Combine::Average)
            {
                value *= controller;
                changes = changes || value != 0;
            }
            out.values[lane] = value;
        }
    }
    return changes;
}
} // namespace post_process_modules_detail
using namespace post_process_modules_detail;

int propertyIndex(const char *name) noexcept
{
    constexpr auto prefix = std::string_view{"PostProcess."};
    if (!name || std::strncmp(name, prefix.data(), prefix.size()) != 0) return -1;
    for (auto index = std::size_t{}; index < kLbModuleProperties; ++index)
        if (std::strcmp(name, kLbModulePropertyTable[index].name) == 0) return static_cast<int>(index);
    for (auto index = std::size_t{}; index < kLbEffectProperties; ++index)
        if (std::strcmp(name, kLbEffectPropertyTable[index].name) == 0) return static_cast<int>(kLbModuleProperties + index);
    for (auto index = std::size_t{}; index < kLbPointValues; ++index)
        if (std::strcmp(name, kLbPointPropertyTable[index].name) == 0) return static_cast<int>(kLbModuleProperties + kLbEffectProperties + index);
    return -1;
}

std::size_t propertyWidth(int index) noexcept
{
    return index >= 0 && static_cast<std::size_t>(index) < kLbModuleProperties ? kLbModulePropertyTable[index].width : 1;
}

std::size_t mergeModules(const ModuleEntry *entries, std::size_t count, const float *weights, std::size_t weightCount,
    ModuleEntry *out) noexcept
{
    auto written = std::size_t{};
    if (!entries || !out) return written;
    for (auto number = std::uint32_t{1}; number <= kLbModules; ++number)
    {
        const auto controller = weights && number <= weightCount ? std::clamp(post_process_modules_detail::number(weights[number - 1]), 0.0f, 1.0f) : 1.0f;
        auto merged = ModuleEntry{};
        if (controller > 0 && mergeOne(static_cast<Module>(number), entries, count, controller, merged)) out[written++] = merged;
    }
    return written;
}
} // namespace liberafx::post_process
