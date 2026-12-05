#include "LbRenderGraphInternal.h"
#include <cmath>

namespace liberafx {
auto renderViewFromHost(const CoordinateBasis& basis, const double hostCameraToWorld[16], double out[16]) noexcept -> Result
{
    if (!hostCameraToWorld || !out) return Result::InvalidArgument;
    return convertCoordinates(basis, SpatialValueKind::Transform, false, hostCameraToWorld, 16, out);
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
