#include "LbRenderGraphInternal.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace liberafx {
auto renderViewFromHost(const CoordinateBasis& basis, const double hostCameraToWorld[16], double out[16]) noexcept -> Result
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
        for (auto row = 0; row < 3; ++row) result[row * 4 + column] = converted[row];
    }
    result[15] = 1;
    std::copy(result.begin(), result.end(), out);
    return Result::Ok;
}

auto convertRenderOutputsToHost(const RenderGraphProgram& program, const CoordinateBasis& basis,
    double* values, std::size_t count) noexcept -> Result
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
