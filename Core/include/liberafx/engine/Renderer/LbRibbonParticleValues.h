#pragma once

// #341, #494 (docs/design/ribbon-materials.md): the particle values a ribbon's Procedural Material and its Render Graph read, from
// the host that plays them: the ReadParticleValues every engine gives ribbon_adapter::Geometry::update.

#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Renderer/LbRibbonAdapterDefinition.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace liberafx::ribbon_adapter {

namespace ribbon_particle_values_detail {

inline constexpr auto kLbPage = std::size_t{128};

// The material's part of at most kLbPage rows. A Field keeps the age and life of what it captured; its Random and Custom are 0.
inline auto readMaterialValues(const SpawnableHost& host, const SpawnableScope& scope, const Definition& definition, std::size_t first,
    LiberaParticleMaterialValues* values, std::size_t capacity, std::size_t& count) -> Result
{
    if (definition.field < 0)
    {
        auto slots = std::array<std::uint32_t, 16>{};
        const auto remapped = definition.materialSlots.size() >= slots.size();
        if (remapped) std::copy_n(definition.materialSlots.begin(), slots.size(), slots.begin());
        return host.cpuParticleReadMaterial(scope, definition.source.data(), first, values, capacity, count,
            remapped ? slots.data() : nullptr);
    }
    auto snapshots = std::array<CpuParticleSnapshot, kLbPage>{};
    auto timings = std::array<CpuParticleTiming, kLbPage>{};
    const auto result = host.cpuFieldRead(scope, static_cast<std::size_t>(definition.field), first, snapshots.data(), timings.data(),
        capacity, count);
    for (auto index = std::size_t{}; result == Result::Ok && index < count; ++index)
    {
        auto& out = values[index];
        const auto age = static_cast<float>(timings[index].age), life = static_cast<float>(timings[index].life);
        out.standard[0] = life > 0 ? std::clamp(age / life, 0.0f, 1.0f) : 0.0f;
        out.standard[1] = age;
        out.standard[2] = life;
        std::copy_n(snapshots[index].color, 4, out.color);
    }
    return result;
}

} // namespace ribbon_particle_values_detail

// #98: the age and life of the same particles or captured points, for a Custom Topology that reads them.
inline auto readRibbonParticleTiming(const SpawnableHost& host, const SpawnableScope& scope, const Definition& definition,
    std::uint32_t first, LiberaCpuParticleTiming* output, std::uint32_t capacity, std::uint32_t& written) -> Result
{
    written = 0;
    if (!output) return Result::InvalidArgument;
    constexpr auto page = ribbon_particle_values_detail::kLbPage;
    auto snapshots = std::array<CpuParticleSnapshot, page>{};
    auto timing = std::array<CpuParticleTiming, page>{};
    while (written < capacity)
    {
        const auto want = std::min<std::size_t>(page, capacity - written);
        auto count = std::size_t{};
        const auto result = definition.field >= 0
            ? host.cpuFieldRead(scope, static_cast<std::size_t>(definition.field), first + written, snapshots.data(), timing.data(), want, count)
            : host.cpuParticleRead(scope, definition.source.data(), first + written, snapshots.data(), timing.data(), want, count);
        if (result != Result::Ok) return result;
        for (auto index = std::size_t{}; index < count; ++index) output[written + index] = {timing[index].age, timing[index].life};
        written += static_cast<std::uint32_t>(count);
        if (count < want) break;
    }
    return Result::Ok;
}

// capacity rows of definition.valueFloats() floats from the draw's particle system or Field in the scope, in the order of
// cpuParticleRead / cpuFieldRead.
inline auto readRibbonParticleValues(const SpawnableHost& host, const SpawnableScope& scope, const Definition& definition,
    std::uint32_t first, float* output, std::uint32_t capacity, std::uint32_t& written) -> Result
{
    written = 0;
    const auto stride = definition.valueFloats();
    if (!output || stride == 0) return Result::InvalidArgument;
    const auto material = definition.materialFloats();
    // The slots past the first 16 of the material, then those of the Render Graph; a Field has none of them.
    auto slots = std::vector<std::uint32_t>{};
    if (definition.field < 0)
    {
        if (definition.extraValues() && material) slots.assign(definition.materialSlots.begin() + 16, definition.materialSlots.end());
        slots.insert(slots.end(), definition.graphSlots.begin(), definition.graphSlots.end());
    }
    const auto behind = material ? kLbMaterialValueFloats : definition.graphOffset(); // where those start in the row
    auto custom = std::vector<float>{};
    constexpr auto page = ribbon_particle_values_detail::kLbPage;
    while (written < capacity)
    {
        const auto want = std::min<std::size_t>(page, capacity - written);
        auto* rows = output + static_cast<std::size_t>(written) * stride;
        auto count = std::size_t{};
        if (material)
        {
            auto values = std::array<LiberaParticleMaterialValues, page>{};
            const auto result = ribbon_particle_values_detail::readMaterialValues(host, scope, definition, first + written, values.data(), want, count);
            if (result != Result::Ok) return result;
            for (auto index = std::size_t{}; index < count; ++index)
            {
                std::memcpy(rows + index * stride, &values[index], sizeof values[index]);
                std::fill_n(rows + index * stride + kLbMaterialValueFloats, stride - kLbMaterialValueFloats, 0.0f);
            }
        }
        if (!slots.empty() && (count || !material))
        {
            custom.resize(want * slots.size());
            auto read = std::size_t{};
            const auto result = host.cpuParticleReadMaterialCustom(scope, definition.source.data(), first + written, slots.data(),
                slots.size(), custom.data(), material ? count : want, read);
            if (result != Result::Ok || (material && read != count)) return result != Result::Ok ? result : Result::InvalidBinary;
            count = read;
            for (auto index = std::size_t{}; index < count; ++index)
            {
                if (!material) std::fill_n(rows + index * stride, behind, 0.0f);
                std::copy_n(custom.data() + index * slots.size(), slots.size(), rows + index * stride + behind);
            }
        }
        written += static_cast<std::uint32_t>(count);
        if (count < want) break;
    }
    return Result::Ok;
}

}
