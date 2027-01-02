#include "../../Math/LbFloatPolicy.h"
#include "LbMetaballShape.h"
#include "../../Gpu/LbLslCpp.h"

#include <cmath>

// Core/Shared/Shaders/GpuShared/Shapes.lsl and GpuMetaball/MetaballShape.lsl as C++ (MetaballShapeCpp.cmake, #489): the CPU and the GPU have one text.
namespace liberafx::metaball::shape_text
{
using namespace liberafx::gpu_reference;
#include "LbMetaballShape.generated.inl"
} // namespace liberafx::metaball::shape_text

namespace liberafx::metaball::shape_rule
{
namespace metaball_shape_detail
{
using gpu_reference::float3;

auto vector(const float (&v)[3]) noexcept -> float3 { return {v[0], v[1], v[2]}; }
auto store(const float3& v, float (&out)[3]) noexcept -> void
{
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
}
auto finite(const float (&v)[3]) noexcept -> bool { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
auto text(const Ready& shape) noexcept -> shape_text::LiberaMetaballShape
{
    return {shape.kind, shape.melt, vector(shape.size), vector(shape.axes[0]), vector(shape.axes[1]), vector(shape.axes[2])};
}
} // namespace metaball_shape_detail
using namespace metaball_shape_detail;

auto ready(const Shape& shape, float radius, float voxelSize) noexcept -> Ready
{
    auto out = Ready{};
    if (!std::isfinite(radius) || !std::isfinite(shape.shape) || !std::isfinite(shape.melt) || !finite(shape.size) || !finite(shape.xAxis) ||
        !finite(shape.yAxis) || !finite(shape.zAxis))
        return out;
    const auto made = shape_text::LiberaMetaballShapeOf(radius, shape.shape, vector(shape.size), shape.melt, vector(shape.xAxis), vector(shape.yAxis),
        vector(shape.zAxis), voxelSize);
    out.exists = shape_text::LiberaMetaballShapeExists(made);
    out.kind = made.kind;
    out.melt = made.melt;
    store(made.size, out.size);
    store(made.xAxis, out.axes[0]);
    store(made.yAxis, out.axes[1]);
    store(made.zAxis, out.axes[2]);
    store(shape_text::LiberaMetaballShapeReach(made), out.reach);
    return out;
}

auto distance(const Ready& shape, const float (&p)[3]) noexcept -> float
{
    return shape_text::LiberaMetaballShapeDistance(text(shape), vector(p));
}

auto fieldRow(const Ready& shape, const float (&x)[8], float y, float z, float core, float (&out)[8]) noexcept -> void
{
    const auto made = text(shape);
    for (auto i = 0; i < 8; ++i) out[i] = shape_text::LiberaMetaballShapeField(made, {x[i], y, z}, core);
}
} // namespace liberafx::metaball::shape_rule
