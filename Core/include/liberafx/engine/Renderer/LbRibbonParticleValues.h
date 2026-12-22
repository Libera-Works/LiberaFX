#pragma once

// #341 (docs/design/ribbon-materials.md): the particle values a ribbon's Procedural Material reads, from the host that
// plays them: the ReadParticleValues every engine gives ribbon_adapter::Geometry::update.

#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Renderer/LbRibbonAdapterDefinition.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace liberafx::ribbon_adapter {

// capacity rows of definition.valueFloats() floats from the draw's particle system or Field in the scope, in the order of
// cpuParticleRead / cpuFieldRead. A Field keeps the age and life of what it captured; its Random and Custom are 0.
inline auto readRibbonParticleValues(const SpawnableHost& host, const SpawnableScope& scope, const Definition& definition,
    std::uint32_t first, float* output, std::uint32_t capacity, std::uint32_t& written) -> Result
{
    written = 0;
    const auto stride = definition.valueFloats();
    if (!output || stride == 0) return Result::InvalidArgument;
    constexpr auto page = std::size_t{128};
    while (written < capacity)
    {
        const auto want = std::min<std::size_t>(page, capacity - written);
        auto values = std::array<LiberaParticleMaterialValues, page>{};
        auto count = std::size_t{};
        auto* rows = output + static_cast<std::size_t>(written) * stride;
        if (definition.field >= 0)
        {
            auto snapshots = std::array<CpuParticleSnapshot, page>{};
            auto timings = std::array<CpuParticleTiming, page>{};
            const auto result = host.cpuFieldRead(scope, static_cast<std::size_t>(definition.field), first + written,
                snapshots.data(), timings.data(), want, count);
            if (result != Result::Ok) return result;
            for (auto index = std::size_t{}; index < count; ++index)
            {
                auto& out = values[index];
                const auto age = static_cast<float>(timings[index].age), life = static_cast<float>(timings[index].life);
                out.standard[0] = life > 0 ? std::clamp(age / life, 0.0f, 1.0f) : 0.0f;
                out.standard[1] = age;
                out.standard[2] = life;
                std::copy_n(snapshots[index].color, 4, out.color);
            }
        }
        else
        {
            auto slots = std::array<std::uint32_t, 16>{};
            const auto remapped = definition.materialSlots.size() >= slots.size();
            if (remapped) std::copy_n(definition.materialSlots.begin(), slots.size(), slots.begin());
            const auto result = host.cpuParticleReadMaterial(scope, definition.source.data(), first + written, values.data(), want,
                count, remapped ? slots.data() : nullptr);
            if (result != Result::Ok) return result;
        }
        for (auto index = std::size_t{}; index < count; ++index)
        {
            std::memcpy(rows + index * stride, &values[index], sizeof values[index]);
            std::fill_n(rows + index * stride + kLbMaterialValueFloats, stride - kLbMaterialValueFloats, 0.0f);
        }
        if (const auto extra = definition.extraValues(); extra && count && definition.field < 0)
        {
            auto slots = std::vector<std::uint32_t>(definition.materialSlots.begin() + 16, definition.materialSlots.end());
            auto custom = std::vector<float>(count * extra);
            auto read = std::size_t{};
            const auto result = host.cpuParticleReadMaterialCustom(scope, definition.source.data(), first + written, slots.data(),
                extra, custom.data(), count, read);
            if (result != Result::Ok || read != count) return result != Result::Ok ? result : Result::InvalidBinary;
            for (auto index = std::size_t{}; index < count; ++index)
                std::copy_n(custom.data() + index * extra, extra, rows + index * stride + kLbMaterialValueFloats);
        }
        written += static_cast<std::uint32_t>(count);
        if (count < want) break;
    }
    return Result::Ok;
}

}
