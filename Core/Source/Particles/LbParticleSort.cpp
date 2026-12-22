#include "liberafx/engine/Particles/LbParticleSort.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace liberafx {

bool parseParticleSortMode(const char* text, ParticleSortMode& out) noexcept
{
    if (text == nullptr) return false;
    static constexpr const char* names[kLbParticleSortModeCount]{"none", "viewDepth", "distance", "oldestFirst", "youngestFirst"};
    for (std::uint32_t index = 0; index < kLbParticleSortModeCount; ++index)
        if (std::strcmp(text, names[index]) == 0)
        {
            out = static_cast<ParticleSortMode>(index);
            return true;
        }
    return false;
}

float particleSortKey(ParticleSortMode mode, const double cameraToWorld[16], const double position[3], double age) noexcept
{
    // Columns of the view matrix (row-major, column vectors): 2 = Forward, 3 = Position.
    double value = 0;
    switch (mode)
    {
    case ParticleSortMode::ViewDepth:
    case ParticleSortMode::Distance:
    {
        const double d[3]{position[0] - cameraToWorld[3], position[1] - cameraToWorld[7], position[2] - cameraToWorld[11]};
        value = mode == ParticleSortMode::ViewDepth
            ? d[0] * cameraToWorld[2] + d[1] * cameraToWorld[6] + d[2] * cameraToWorld[10]
            : d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        value = -value; // farthest first
        break;
    }
    case ParticleSortMode::OldestFirst: value = -age; break;
    case ParticleSortMode::YoungestFirst: value = age; break;
    case ParticleSortMode::None: return 0;
    }
    const auto key = static_cast<float>(value);
    return std::isfinite(key) ? key : std::numeric_limits<float>::infinity();
}

bool parseParticleSortMethod(const char* text, ParticleSortMethod& out) noexcept
{
    if (text == nullptr) return false;
    static constexpr const char* names[kLbParticleSortMethodCount]{"exact", "cells", "buckets"};
    for (std::uint32_t index = 0; index < kLbParticleSortMethodCount; ++index)
        if (std::strcmp(text, names[index]) == 0)
        {
            out = static_cast<ParticleSortMethod>(index);
            return true;
        }
    return false;
}

bool validParticleSortSettings(const ParticleSortSettings& settings) noexcept
{
    if (static_cast<std::uint32_t>(settings.mode) >= kLbParticleSortModeCount ||
        static_cast<std::uint32_t>(settings.method) >= kLbParticleSortMethodCount)
        return false;
    const auto r = settings.resolution;
    switch (settings.method)
    {
    case ParticleSortMethod::Exact: return r == 0;
    case ParticleSortMethod::Cells:
    case ParticleSortMethod::Buckets:
        if (settings.mode != ParticleSortMode::ViewDepth && settings.mode != ParticleSortMode::Distance) return false;
        return settings.method == ParticleSortMethod::Cells
            ? r >= kLbParticleSortMinCells && r <= kLbParticleSortMaxCells
            : r >= kLbParticleSortMinBuckets && r <= kLbParticleSortMaxBuckets;
    }
    return false;
}

std::uint32_t particleSortDigits(const ParticleSortSettings& settings) noexcept
{
    if (!validParticleSortSettings(settings)) return 0;
    switch (settings.method)
    {
    case ParticleSortMethod::Cells: return settings.resolution * settings.resolution * settings.resolution;
    case ParticleSortMethod::Buckets: return settings.resolution;
    case ParticleSortMethod::Exact: break;
    }
    return 0;
}

std::size_t particleSortWorkWords(const ParticleSortSettings& settings, std::size_t count) noexcept
{
    const auto digits = particleSortDigits(settings);
    // Per particle its digit; per digit its count (+1 for the last, non-finite digit) and, for Cells, a cell key and rank.
    return digits == 0 ? 0 : count + (digits + 2) + 2u * digits;
}

// Float bits that compare as unsigned in the float's order (the GPU sort's LiberaGpuSortBits).
static std::uint32_t lbSortBits(float value) noexcept
{
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return (bits & 0x80000000u) != 0 ? ~bits : bits | 0x80000000u;
}

// Counting sort of order[0..count) by digit (0..digits, stable over particle index), then ascending id inside each
// digit when ids do not already ascend with the index.
static void lbCountingSortByDigit(const std::uint32_t* digit, std::size_t count, std::uint32_t digits, std::uint32_t* counts,
    const RenderParticle* particles, std::uint32_t* order) noexcept
{
    std::fill(counts, counts + digits + 2, 0u);
    for (std::size_t index = 0; index < count; ++index) ++counts[digit[index] + 1];
    for (std::uint32_t d = 1; d < digits + 2; ++d) counts[d] += counts[d - 1];
    for (std::size_t index = 0; index < count; ++index) order[counts[digit[index]]++] = static_cast<std::uint32_t>(index);
    auto ascending = true;
    for (std::size_t index = 1; index < count && ascending; ++index) ascending = particles[index - 1].id < particles[index].id;
    if (ascending) return;
    std::size_t begin = 0;
    while (begin < count)
    {
        auto end = begin + 1;
        while (end < count && digit[order[end]] == digit[order[begin]]) ++end;
        std::sort(order + begin, order + end, [&](std::uint32_t a, std::uint32_t b) {
            return particles[a].id != particles[b].id ? particles[a].id < particles[b].id : a < b;
        });
        begin = end;
    }
}

Result sortParticles(const ParticleSortSettings& settings, const double cameraToWorld[16], const double* outputs,
    std::size_t stride, std::size_t positionOffset, const RenderParticle* particles, std::size_t count, float* keys,
    std::uint32_t* work, std::uint32_t* order) noexcept
{
    if (!validParticleSortSettings(settings)) return Result::InvalidArgument;
    if (settings.method == ParticleSortMethod::Exact)
        return sortParticles(settings.mode, cameraToWorld, outputs, stride, positionOffset, particles, count, keys, order);
    if (count == 0) return Result::Ok;
    if (order == nullptr || keys == nullptr || work == nullptr || particles == nullptr || cameraToWorld == nullptr ||
        outputs == nullptr || positionOffset + 3 > stride || count > std::numeric_limits<std::uint32_t>::max())
        return Result::InvalidArgument;
    const auto digits = particleSortDigits(settings);
    auto* digit = work;
    auto* counts = work + count;
    auto* cellKeys = counts + digits + 2; // sortable key bits
    auto* cellRanks = counts + digits + 2 + digits;
    const auto position = [&](std::size_t index) { return outputs + index * stride + positionOffset; };
    const auto finite3 = [](const double* p) { return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]); };
    if (settings.method == ParticleSortMethod::Buckets)
    {
        auto low = std::numeric_limits<float>::infinity(), high = -std::numeric_limits<float>::infinity();
        for (std::size_t index = 0; index < count; ++index)
        {
            keys[index] = particleSortKey(settings.mode, cameraToWorld, position(index), particles[index].age);
            if (std::isfinite(keys[index]))
            {
                low = std::min(low, keys[index]);
                high = std::max(high, keys[index]);
            }
        }
        const auto scale = high > low ? static_cast<double>(digits) / (static_cast<double>(high) - low) : 0.0;
        for (std::size_t index = 0; index < count; ++index)
        {
            if (!std::isfinite(keys[index])) { digit[index] = digits; continue; }
            const auto value = std::floor((static_cast<double>(keys[index]) - low) * scale);
            digit[index] = static_cast<std::uint32_t>(std::clamp(value, 0.0, static_cast<double>(digits - 1)));
        }
    }
    else
    {
        const auto n = settings.resolution;
        double low[3]{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(),
            std::numeric_limits<double>::infinity()};
        double high[3]{-low[0], -low[1], -low[2]};
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto* p = position(index);
            if (!finite3(p)) continue;
            for (auto lane = 0; lane < 3; ++lane)
            {
                low[lane] = std::min(low[lane], p[lane]);
                high[lane] = std::max(high[lane], p[lane]);
            }
        }
        double size[3]{}, inv[3]{};
        for (auto lane = 0; lane < 3; ++lane)
        {
            if (!(high[lane] >= low[lane])) low[lane] = high[lane] = 0; // no finite position
            size[lane] = (high[lane] - low[lane]) / n;
            inv[lane] = size[lane] > 0 ? 1.0 / size[lane] : 0.0;
        }
        for (std::uint32_t cell = 0; cell < digits; ++cell)
        {
            const std::uint32_t c[3]{cell % n, cell / n % n, cell / (n * n)};
            double centre[3];
            for (auto lane = 0; lane < 3; ++lane) centre[lane] = low[lane] + (c[lane] + 0.5) * size[lane];
            cellKeys[cell] = lbSortBits(particleSortKey(settings.mode, cameraToWorld, centre, 0));
            counts[cell] = cell; // scratch until the counting sort: cells by centre key
        }
        std::sort(counts, counts + digits, [&](std::uint32_t a, std::uint32_t b) {
            return cellKeys[a] != cellKeys[b] ? cellKeys[a] < cellKeys[b] : a < b;
        });
        for (std::uint32_t rank = 0; rank < digits; ++rank) cellRanks[counts[rank]] = rank;
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto* p = position(index);
            keys[index] = particleSortKey(settings.mode, cameraToWorld, p, particles[index].age);
            if (!finite3(p)) { digit[index] = digits; continue; }
            std::uint32_t c[3];
            for (auto lane = 0; lane < 3; ++lane)
                c[lane] = static_cast<std::uint32_t>(std::clamp(std::floor((p[lane] - low[lane]) * inv[lane]), 0.0,
                    static_cast<double>(n - 1)));
            digit[index] = cellRanks[c[0] + n * (c[1] + n * c[2])];
        }
    }
    lbCountingSortByDigit(digit, count, digits, counts, particles, order);
    return Result::Ok;
}

Result particleSortPlan(const ParticleSortSettings& settings, const double cameraToWorld[16], const double boxCentre[3],
    const double boxExtent[3], GpuParticleSortPlan& out) noexcept
{
    out = GpuParticleSortPlan{};
    if (!validParticleSortSettings(settings)) return Result::InvalidArgument;
    out.mode = static_cast<std::uint32_t>(settings.mode);
    if (settings.method == ParticleSortMethod::Exact) return Result::Ok;
    if (cameraToWorld == nullptr || boxCentre == nullptr || boxExtent == nullptr) return Result::InvalidArgument;
    for (auto lane = 0; lane < 3; ++lane)
        if (!std::isfinite(boxCentre[lane]) || !std::isfinite(boxExtent[lane]) || boxExtent[lane] < 0)
            return Result::InvalidArgument;
    out.method = static_cast<std::uint32_t>(settings.method);
    out.digits = particleSortDigits(settings);
    double low[3], high[3];
    for (auto lane = 0; lane < 3; ++lane)
    {
        low[lane] = boxCentre[lane] - boxExtent[lane];
        high[lane] = boxCentre[lane] + boxExtent[lane];
        out.boxMin[lane] = static_cast<float>(low[lane]);
    }
    if (settings.method == ParticleSortMethod::Buckets)
    {
        // The key range over the box: the 8 corners for View Depth; for Distance the farthest corner and the box's
        // closest point (keys are negated, so the farthest is the minimum).
        auto keyLow = std::numeric_limits<double>::infinity(), keyHigh = -keyLow;
        for (auto corner = 0; corner < 8; ++corner)
        {
            const double p[3]{(corner & 1) ? high[0] : low[0], (corner & 2) ? high[1] : low[1], (corner & 4) ? high[2] : low[2]};
            const double key = particleSortKey(settings.mode, cameraToWorld, p, 0);
            keyLow = std::min(keyLow, key);
            keyHigh = std::max(keyHigh, key);
        }
        if (settings.mode == ParticleSortMode::Distance)
        {
            const double camera[3]{cameraToWorld[3], cameraToWorld[7], cameraToWorld[11]};
            double closest[3];
            for (auto lane = 0; lane < 3; ++lane) closest[lane] = std::clamp(camera[lane], low[lane], high[lane]);
            keyHigh = particleSortKey(settings.mode, cameraToWorld, closest, 0);
        }
        out.keyMin = static_cast<float>(keyLow);
        out.keyScale = keyHigh > keyLow ? static_cast<float>(out.digits / (keyHigh - keyLow)) : 0.0f;
        return std::isfinite(out.keyMin) && std::isfinite(out.keyScale) ? Result::Ok : Result::InvalidArgument;
    }
    const auto n = settings.resolution;
    out.cellsPerAxis = n;
    double size[3];
    for (auto lane = 0; lane < 3; ++lane)
    {
        size[lane] = (high[lane] - low[lane]) / n;
        out.invCell[lane] = size[lane] > 0 ? static_cast<float>(1.0 / size[lane]) : 0.0f;
    }
    float cellKeys[kLbParticleSortMaxDigits];
    std::uint32_t cells[kLbParticleSortMaxDigits];
    for (std::uint32_t cell = 0; cell < out.digits; ++cell)
    {
        const std::uint32_t c[3]{cell % n, cell / n % n, cell / (n * n)};
        double centre[3];
        for (auto lane = 0; lane < 3; ++lane) centre[lane] = low[lane] + (c[lane] + 0.5) * size[lane];
        cellKeys[cell] = particleSortKey(settings.mode, cameraToWorld, centre, 0);
        cells[cell] = cell;
    }
    std::sort(cells, cells + out.digits, [&](std::uint32_t a, std::uint32_t b) {
        return cellKeys[a] != cellKeys[b] ? cellKeys[a] < cellKeys[b] : a < b;
    });
    for (std::uint32_t rank = 0; rank < out.digits; ++rank) out.cellRanks[cells[rank]] = rank;
    return Result::Ok;
}

Result sortParticles(ParticleSortMode mode, const double cameraToWorld[16], const double* outputs, std::size_t stride,
    std::size_t positionOffset, const RenderParticle* particles, std::size_t count, float* keys, std::uint32_t* order) noexcept
{
    if (count == 0) return Result::Ok;
    if (order == nullptr || static_cast<std::uint32_t>(mode) >= kLbParticleSortModeCount ||
        count > std::numeric_limits<std::uint32_t>::max())
        return Result::InvalidArgument;
    std::iota(order, order + count, 0u);
    if (mode == ParticleSortMode::None) return Result::Ok;
    const auto byPosition = mode == ParticleSortMode::ViewDepth || mode == ParticleSortMode::Distance;
    if (keys == nullptr || particles == nullptr || cameraToWorld == nullptr ||
        (byPosition && (outputs == nullptr || positionOffset + 3 > stride)))
        return Result::InvalidArgument;
    for (std::size_t index = 0; index < count; ++index)
        keys[index] = particleSortKey(mode, cameraToWorld, byPosition ? outputs + index * stride + positionOffset : nullptr,
            particles[index].age);
    // Ascending key; equal keys by ascending particle id, then index (ids are unique in a system).
    std::sort(order, order + count, [&](std::uint32_t a, std::uint32_t b) {
        if (keys[a] != keys[b]) return keys[a] < keys[b];
        if (particles[a].id != particles[b].id) return particles[a].id < particles[b].id;
        return a < b;
    });
    return Result::Ok;
}

} // namespace liberafx
