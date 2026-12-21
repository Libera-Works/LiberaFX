#include "LbRenderGraphInternal.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace liberafx {
auto renderViewFromHost(const CoordinateBasis& basis, const double hostCameraToWorld[16], double out[16],
    const double* effectOrigin) noexcept -> Result
{
    if (!hostCameraToWorld || !out) return Result::InvalidArgument;
    // Only the world side changes space (#126): the columns are Right, Up, Forward and Position whatever the
    // effect axes are. A basis conjugation would also permute the camera's local axes, which is right only for each
    // engine's default axes.
    auto result = std::array<double, 16>{};
    for (auto column = 0; column < 4; ++column) {
        const double source[3]{hostCameraToWorld[column], hostCameraToWorld[4 + column], hostCameraToWorld[8 + column]};
        double converted[3]{};
        const auto status = convertCoordinates(basis, column == 3 ? SpatialValueKind::Position : SpatialValueKind::Direction,
            false, source, 3, converted);
        if (status != Result::Ok) return status;
        for (auto row = 0; row < 3; ++row)
            result[row * 4 + column] = converted[row] - (column == 3 && effectOrigin ? effectOrigin[row] : 0.0);
    }
    result[15] = 1;
    std::copy(result.begin(), result.end(), out);
    return Result::Ok;
}

auto validRenderProjection(const double projection[4]) noexcept -> bool
{
    if (!projection || !std::all_of(projection, projection + 4, [](double value) { return std::isfinite(value); }))
        return false;
    const auto mode = projection[0], size = projection[1];
    if (mode == 0) {
        if (!(size > 0) || !(size < 3.141592653589793)) return false;
    } else if (mode == 1) {
        if (!(size > 0)) return false;
    } else {
        return false;
    }
    return projection[2] > 0 && projection[3] >= 0;
}

auto renderProjectionFromHost(const CoordinateBasis& basis, const double hostProjection[4], double out[4]) noexcept -> Result
{
    if (!hostProjection || !out || !validCoordinateBasis(basis)) return Result::InvalidArgument;
    if (!std::all_of(hostProjection, hostProjection + 4, [](double value) { return std::isfinite(value); }))
        return Result::NonFinite;
    if (!validRenderProjection(hostProjection)) return Result::InvalidArgument;
    // Effect space is metres: an orthographic height and the near distance are lengths; a field of view is not.
    const double converted[4]{hostProjection[0],
        hostProjection[0] == 1 ? hostProjection[1] / basis.unitsPerMetre : hostProjection[1],
        hostProjection[2], hostProjection[3] / basis.unitsPerMetre};
    if (!validRenderProjection(converted)) return Result::InvalidArgument;
    std::copy(converted, converted + 4, out);
    return Result::Ok;
}

auto convertRenderOutputsToHost(const RenderGraphProgram& program, const CoordinateBasis& basis,
    double* values, std::size_t count, const double* effectOrigin) noexcept -> Result
{
    if (!validCoordinateBasis(basis) || (count && !values)) return Result::InvalidArgument;
    const auto stride = program.stride();
    for (auto particle = std::size_t{}; particle < count; ++particle) {
        auto* item = values + particle * stride;
        for (auto index = std::size_t{}; index < program.outputCount(); ++index) {
            const auto& output = *program.output(index);
            auto* value = item + output.offset;
            switch (output.space) {
            case RenderGraphSpace::None: break;
            case RenderGraphSpace::Length:
                for (auto lane = 0u; lane < output.width; ++lane) {
                    if (!std::isfinite(value[lane])) return Result::NonFinite;
                    value[lane] *= basis.unitsPerMetre;
                }
                break;
            case RenderGraphSpace::Position:
            case RenderGraphSpace::Direction:
            case RenderGraphSpace::Vector: {
                const auto kind = output.space == RenderGraphSpace::Position ? SpatialValueKind::Position
                    : output.space == RenderGraphSpace::Direction ? SpatialValueKind::Direction : SpatialValueKind::Vector;
                if (effectOrigin && output.space == RenderGraphSpace::Position)
                    for (auto axis = 0u; axis < 3; ++axis) value[axis] += effectOrigin[axis];
                const auto status = convertCoordinates(basis, kind, true, value, 3, value);
                if (status != Result::Ok) return status;
                break;
            }
            }
        }
    }
    return Result::Ok;
}
}
