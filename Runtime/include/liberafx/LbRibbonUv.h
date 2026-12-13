#ifndef LIBERAFX_RIBBON_UV_H
#define LIBERAFX_RIBBON_UV_H

/* The one U mapping of every CPU ribbon (#89). GpuShared/GpuRibbonUv.lsl is its
   GPU twin; keep both in step. Header-only so host adapters can validate too. */
#include "liberafx/LbRibbonDraw.h"

#ifdef __cplusplus
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace liberafx::ribbon {

inline auto uvFinite(float value) -> bool
{
    return std::isfinite(value) && std::abs(value) <= FLT_MAX;
}

/* The package's uvMode names (Ribbon renderer plane "uvMode"). */
inline auto uvModeFromName(const char* name, std::uint32_t& mode) -> bool
{
    const char* names[] = {"stretch", "tile", "threeSliceLength", "threeSliceRatio", "tileWorld"};
    for (auto index = 0u; index < 5u; ++index)
    {
        if (name && std::strcmp(name, names[index]) == 0)
        {
            mode = index;
            return true;
        }
    }
    return false;
}

/* Tile and Tile (World) (#149) repeat the texture every repeatLength. */
inline auto tiled(std::uint32_t mode) -> bool
{
    return mode == LIBERA_RIBBON_UV_TILE || mode == LIBERA_RIBBON_UV_TILE_WORLD;
}

/* #149 Tile (World): the U origin a source passes for a strip whose first point has
   travelled emitted (the length trimmed off it so far), wrapped into [0, repeatLength)
   so it stays exact in float; 0 for the other modes. */
inline auto uvOriginOf(const LiberaRibbonOptions& options, double emitted) -> float
{
    if (options.uvMode != LIBERA_RIBBON_UV_TILE_WORLD || !(options.repeatLength > 0) || !(emitted > 0)) return 0.0f;
    const auto wrapped = std::fmod(emitted, static_cast<double>(options.repeatLength));
    const auto origin = static_cast<float>(wrapped);
    return origin < options.repeatLength ? origin : 0.0f;
}

/* uvMode and its settings: repeatLength > 0 for Tile; head/tail lengths >= 0;
   ratios and U ranges 0..1 with head + tail <= 1. Checked for every mode so a
   switch of mode never meets stale invalid values. */
inline auto validUvOptions(const LiberaRibbonOptions& options) -> bool
{
    const auto unit = [](float value) { return uvFinite(value) && value >= 0 && value <= 1; };
    if (options.uvMode > LIBERA_RIBBON_UV_TILE_WORLD || !uvFinite(options.repeatLength) ||
        !uvFinite(options.uvOrigin) || options.uvOrigin < 0 ||
        !uvFinite(options.headLength) || !uvFinite(options.tailLength) ||
        options.headLength < 0 || options.tailLength < 0 ||
        !unit(options.headRatio) || !unit(options.tailRatio) || !unit(options.headU) || !unit(options.tailU))
    {
        return false;
    }
    if (static_cast<double>(options.headRatio) + options.tailRatio > 1.0 + 1e-6 ||
        static_cast<double>(options.headU) + options.tailU > 1.0 + 1e-6)
    {
        return false;
    }
    return !tiled(options.uvMode) || options.repeatLength > 0;
}

/* The GPU topology's Uv constant (GpuShared/GpuRibbonUv.lsl) as options: Tile
   (repeatLength, 0, 0, 0); 3-Slice (head, tail, headU, tailU) with lengths
   (mode 2) or ratios (mode 3); Stretch zeros. Engines validate GPU draws with it. */
inline auto gpuUvOptions(std::uint32_t mode, const float uv[4]) -> LiberaRibbonOptions
{
    auto options = LiberaRibbonOptions{};
    options.uvMode = mode;
    options.repeatLength = tiled(mode) ? uv[0] : 1.0f;
    if (mode == LIBERA_RIBBON_UV_THREE_SLICE_LENGTH)
    {
        options.headLength = uv[0];
        options.tailLength = uv[1];
    }
    if (mode == LIBERA_RIBBON_UV_THREE_SLICE_RATIO)
    {
        options.headRatio = uv[0];
        options.tailRatio = uv[1];
    }
    if (mode == LIBERA_RIBBON_UV_THREE_SLICE_LENGTH || mode == LIBERA_RIBBON_UV_THREE_SLICE_RATIO)
    {
        options.headU = uv[2];
        options.tailU = uv[3];
    }
    return options;
}

inline auto validGpuUv(std::uint32_t mode, const float uv[4]) -> bool
{
    return uvFinite(uv[0]) && uvFinite(uv[1]) && uvFinite(uv[2]) && uvFinite(uv[3]) &&
        validUvOptions(gpuUvOptions(mode, uv));
}

/* U at arc length distance (0..total) of a strip of length total.
   Stretch: distance / total. Tile: distance / repeatLength. Tile (World):
   (uvOrigin + distance) / repeatLength.
   3-Slice: the head [0, head] maps to U [0, headU], the tail [total - tail, total]
   to [1 - tailU, 1] and the body between them stretches over [headU, 1 - tailU].
   Head and tail are world lengths (Length) or fractions of total (Ratio); when
   they are longer than the strip together, both shrink proportionally.
   fallback is returned when total is 0 for every mode but Tile. */
inline auto ribbonU(const LiberaRibbonOptions& options, double distance, double total, double fallback = 0) -> double
{
    if (options.uvMode == LIBERA_RIBBON_UV_TILE)
    {
        return distance / options.repeatLength;
    }
    if (options.uvMode == LIBERA_RIBBON_UV_TILE_WORLD)
    {
        return (static_cast<double>(options.uvOrigin) + distance) / options.repeatLength;
    }
    if (!(total > 0))
    {
        return fallback;
    }
    if (options.uvMode != LIBERA_RIBBON_UV_THREE_SLICE_LENGTH && options.uvMode != LIBERA_RIBBON_UV_THREE_SLICE_RATIO)
    {
        return distance / total;
    }
    const auto ratio = options.uvMode == LIBERA_RIBBON_UV_THREE_SLICE_RATIO;
    auto head = ratio ? options.headRatio * total : static_cast<double>(options.headLength);
    auto tail = ratio ? options.tailRatio * total : static_cast<double>(options.tailLength);
    const auto ends = head + tail;
    if (ends > total)
    {
        head *= total / ends;
        tail *= total / ends;
    }
    const double headU = options.headU;
    const double tailU = options.tailU;
    if (distance < head)
    {
        return headU * distance / head;
    }
    const auto bodyEnd = total - tail;
    if (distance > bodyEnd && tail > 0)
    {
        return 1.0 - tailU * (total - distance) / tail;
    }
    const auto body = bodyEnd - head;
    if (!(body > 0))
    {
        return headU;
    }
    return headU + (1.0 - headU - tailU) * (distance - head) / body;
}

}
#endif
#endif
