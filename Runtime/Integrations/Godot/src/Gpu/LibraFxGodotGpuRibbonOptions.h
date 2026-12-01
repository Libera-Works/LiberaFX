#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

// Adapter-private immutable snapshot. NOT a public capability, package reader,
// authoring setting or permission to attach resources to the SceneTree.
struct RibbonOptions final {
    std::uint32_t planes = 1;
    std::uint32_t trailPoints = 0;
    double minDistance = .0001; // Preserve original author bound before float cast.
    float widthScale = 1;
    bool waveEnabled = false;
    float wave[4]{};
    // Two vec4/key, same mathematical lanes as Core/other GPU adapters.
    // distance,value,in/outSlope,in/outWeight,mode,default-weight in/out bits.
    std::vector<float> keys;

    auto profile() const noexcept -> std::uint32_t { return keys.empty() ? 0u : 1u; }
    auto indirect() const noexcept -> bool { return planes == 2 || profile() || trailPoints; }
    static auto normalOrZero(float value) noexcept -> bool
    {
        return std::isfinite(value) && (value == 0 || std::isnormal(value));
    }
    auto valid(std::uint32_t capacity) const noexcept -> bool
    {
        if (capacity == 0 || capacity > 256 || (planes != 1 && planes != 2) ||
            (trailPoints && (capacity > 64 || trailPoints < 2 || trailPoints > 8 ||
                !std::isfinite(minDistance) || minDistance < .0001 || minDistance > 10000 ||
                !normalOrZero(float(minDistance)))) ||
            !normalOrZero(widthScale) || widthScale < 0 || widthScale > 10000 ||
            keys.size() > 256 || keys.size() % 8 || (waveEnabled && keys.empty()) ||
            (keys.empty() && widthScale != 1) || (!trailPoints && minDistance != .0001))
        {
            return false;
        }
        auto previous = -1.f;
        for (auto index = std::size_t{}; index < keys.size(); index += 8)
        {
            for (auto lane = std::size_t{}; lane < 8; ++lane)
            {
                if (!normalOrZero(keys[index + lane]))
                {
                    return false;
                }
            }
            const auto* key = keys.data() + index;
            if (key[0] < 0 || key[0] > 1 || key[0] <= previous || key[1] < 0 || key[1] > 1e6f ||
                std::abs(key[2]) > 1e6f || std::abs(key[3]) > 1e6f ||
                key[4] < .01f || key[4] > .99f || key[5] < .01f || key[5] > .99f ||
                key[6] < 0 || key[6] > 2 || key[6] != std::floor(key[6]) ||
                key[7] < 0 || key[7] > 3 || key[7] != std::floor(key[7]))
            {
                return false;
            }
            previous = key[0];
        }
        for (const auto value : wave)
        {
            if (!normalOrZero(value) || (!waveEnabled && value != 0))
            {
                return false;
            }
        }
        if (waveEnabled)
        {
            if (wave[0] < 0 || wave[0] > 1 || wave[1] < 0 || wave[1] > 2 ||
                std::abs(wave[2]) > 10 || wave[3] < 0 || wave[3] > 1)
            {
                return false;
            }
        }
        return true;
    }
    auto vertexCount(std::uint32_t capacity) const noexcept -> std::uint32_t
    {
        return capacity * (trailPoints ? trailPoints - 1 : 1) * 6 * planes * (profile() ? 16 : 1);
    }
};
}
