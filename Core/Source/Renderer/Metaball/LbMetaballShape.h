#pragma once
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

#include <cstdint>

// What the mesher asks about a metaball with a shape (docs/design/metaball-shapes.md). The formulas are the shader's (MetaballShapeCpp.cmake).
namespace liberafx::metaball::shape_rule
{
struct Ready
{
    bool exists = false;        // false: a value is not finite, or the shape has no size
    std::uint32_t kind = 0;     // 0: a ball, as without a shape
    float melt = 0;
    float size[3]{};
    float axes[3][3]{};
    float reach[3]{};           // half the box of all that it reaches
};
auto ready(const Shape& shape, float radius, float voxelSize) noexcept -> Ready;
// From the point p, the middle of the shape being 0. Not for a ball.
auto distance(const Ready& shape, const float (&p)[3]) noexcept -> float;
// The field for a weight of 1 at eight points of one y and z.
auto fieldRow(const Ready& shape, const float (&x)[8], float y, float z, float core, float (&out)[8]) noexcept -> void;
} // namespace liberafx::metaball::shape_rule
