#pragma once

#include "LbRibbonTopologyInternal.h"

// #409 (docs/design/line-interpolation.md): points between the points of a line. The one implementation on the CPU; the
// GPU has the same rules in Core/Shared/Shaders/GpuTopologyInterpolate.
namespace liberafx::ribbon_interpolate {

// Whether a strip has at least three points at different places, which a ring needs (as the strip generator counts them).
auto canClose(const std::vector<LiberaRibbonStripPoint>& input) noexcept -> bool;

// Every link of input becomes `pieces` pieces along the curve (LIBERA_RIBBON_CURVE_*). Width, colour and the source of the
// particle values are linear in t. An open strip keeps its two end points exactly. A ring lists each point once: its
// neighbours wrap around, the closing link gets pieces too, and the last of `points` is the one before the first. When
// the last point of a ring repeats the first, that point is the seam: it comes last and has no link of its own.
// input has two points or more.
auto interpolate(const std::vector<LiberaRibbonStripPoint>& input, std::uint32_t curve, std::uint32_t pieces, bool ring,
    std::vector<LiberaRibbonStripPoint>& points) -> void;

}
