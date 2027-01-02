#include "../Math/LbDoublePair.h"
#include "LbWorldFieldSdf.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"

#include <algorithm>
#include <cmath>
#include <cstring>

// SDF Field (#111, docs/design/sdf.md). The shader module WorldField.lsl evaluates the same shapes, operations
// and steps in float, so CPU and GPU particles read the same surface.
namespace liberafx::world_field::detail
{
namespace world_field_sdf_detail
{
using math::absOf;
using math::clampOf;
using math::maxOf;
using math::minOf;
using math::sqrtOf;

double length3(const double v[3]) noexcept { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

// The shape formulas are templates over double and math::DoublePair (two points at once, the same bits, #292).
template <typename Value> Value lengthOf(const Value v[3]) noexcept { return sqrtOf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

// v rotated by the inverse of the unit quaternion q (field -> shape local).
template <typename Value> void rotateInverse(const std::array<double, 4> &q, const Value v[3], Value out[3]) noexcept
{
    const Value x = -q[0], y = -q[1], z = -q[2], w = q[3], two = 2.0;
    const Value t[3] = {two * (y * v[2] - z * v[1]), two * (z * v[0] - x * v[2]), two * (x * v[1] - y * v[0])};
    out[0] = v[0] + w * t[0] + (y * t[2] - z * t[1]);
    out[1] = v[1] + w * t[1] + (z * t[0] - x * t[2]);
    out[2] = v[2] + w * t[2] + (x * t[1] - y * t[0]);
}

double gridValue(const bake::Data &grid, std::int64_t x, std::int64_t y, std::int64_t z) noexcept
{
    const auto &dims = grid.header.dims;
    return grid.values[static_cast<std::size_t>((z * dims[1] + y) * dims[0] + x)];
}

// Trilinear on cell centres; beyond the outer centres, the value there plus the distance to it.
double gridDistance(const bake::Data &grid, const double q[3]) noexcept
{
    const auto &h = grid.header;
    const auto cell = h.boxSize[0] / h.dims[0];
    double clamped[3], gap[3], u[3];
    std::int64_t i0[3];
    for (auto k = 0; k < 3; ++k)
    {
        // Clamped to the outer cell centres, so the value plus the gap stays exact for a true distance grid.
        const auto low = h.boxMin[static_cast<std::size_t>(k)], high = low + h.boxSize[static_cast<std::size_t>(k)];
        clamped[k] = std::clamp(q[k], low + 0.5 * cell, high - 0.5 * cell);
        gap[k] = q[k] - clamped[k];
        const auto last = static_cast<double>(h.dims[static_cast<std::size_t>(k)] - 1);
        u[k] = std::clamp((clamped[k] - low) / cell - 0.5, 0.0, last);
        i0[k] = std::min(static_cast<std::int64_t>(std::floor(u[k])), static_cast<std::int64_t>(last));
        u[k] -= static_cast<double>(i0[k]);
    }
    auto value = 0.0;
    for (auto corner = 0; corner < 8; ++corner)
    {
        std::int64_t c[3];
        auto weight = 1.0;
        for (auto k = 0; k < 3; ++k)
        {
            const auto high = (corner >> k) & 1;
            c[k] = std::min<std::int64_t>(i0[k] + high, h.dims[static_cast<std::size_t>(k)] - 1);
            weight *= high ? u[k] : 1 - u[k];
        }
        if (weight != 0) value += gridValue(grid, c[0], c[1], c[2]) * weight;
    }
    return value + length3(gap);
}
// A shape's grid at one place, and at two.
double gridOf(const SdfShape &shape, const double p[3]) noexcept { return shape.grid ? gridDistance(*shape.grid, p) : 1e30; }
math::DoublePair gridOf(const SdfShape &shape, const math::DoublePair p[3]) noexcept
{
    const double first[3] = {p[0].first(), p[1].first(), p[2].first()}, second[3] = {p[0].second(), p[1].second(), p[2].second()};
    return {gridOf(shape, first), gridOf(shape, second)};
}

template <typename Value> Value primitive(const SdfShape &shape, const Value p[3]) noexcept
{
    switch (shape.primitive)
    {
    case SdfPrimitive::Sphere: return lengthOf(p) - Value(shape.size[0]);
    case SdfPrimitive::Box:
    {
        Value q[3], outside[3];
        for (auto k = 0; k < 3; ++k)
        {
            q[k] = absOf(p[k]) - Value(shape.size[static_cast<std::size_t>(k)]);
            outside[k] = maxOf(q[k], Value(0.0));
        }
        return lengthOf(outside) + minOf(maxOf(q[0], maxOf(q[1], q[2])), Value(0.0));
    }
    case SdfPrimitive::Capsule:
    {
        const Value q[3] = {p[0], p[1] - clampOf(p[1], Value(-shape.size[1]), Value(shape.size[1])), p[2]};
        return lengthOf(q) - Value(shape.size[0]);
    }
    case SdfPrimitive::Torus:
    {
        const auto ring = sqrtOf(p[0] * p[0] + p[2] * p[2]) - Value(shape.size[0]);
        return sqrtOf(ring * ring + p[1] * p[1]) - Value(shape.size[1]);
    }
    case SdfPrimitive::Plane: return p[1];
    case SdfPrimitive::Grid: return gridOf(shape, p);
    }
    return Value(0.0);
}

template <typename Value> Value fold(SdfOp op, Value a, Value b, double smoothness) noexcept
{
    const auto smooth = smoothness > 0;
    const Value k = smoothness, half = 0.5, zero = 0.0, one = 1.0;
    switch (op)
    {
    case SdfOp::Union: return minOf(a, b);
    case SdfOp::Subtract: return maxOf(a, -b);
    case SdfOp::Intersect: return maxOf(a, b);
    case SdfOp::SmoothUnion:
    {
        if (!smooth) return minOf(a, b);
        const auto h = clampOf(half + half * (b - a) / k, zero, one);
        return b + (a - b) * h - k * h * (one - h);
    }
    case SdfOp::SmoothSubtract:
    {
        if (!smooth) return maxOf(a, -b);
        const auto h = clampOf(half - half * (b + a) / k, zero, one);
        return a + (-b - a) * h + k * h * (one - h);
    }
    case SdfOp::SmoothIntersect:
    {
        if (!smooth) return maxOf(a, b);
        const auto h = clampOf(half - half * (b - a) / k, zero, one);
        return b + (a - b) * h + k * h * (one - h);
    }
    }
    return a;
}

} // namespace world_field_sdf_detail
using namespace world_field_sdf_detail;

namespace world_field_sdf_detail
{
template <typename Value> Value shapesDistance(const std::vector<SdfShape> &shapes, const Value q[3]) noexcept
{
    Value distance = 1e30;
    for (std::size_t index = 0; index < shapes.size(); ++index)
    {
        const auto &shape = shapes[index];
        const Value offset[3] = {q[0] - Value(shape.center[0]), q[1] - Value(shape.center[1]), q[2] - Value(shape.center[2])};
        Value local[3];
        rotateInverse(shape.rotation, offset, local);
        const auto d = primitive(shape, local);
        distance = index == 0 ? d : fold(shape.op, distance, d, shape.smooth);
    }
    return distance;
}
} // namespace world_field_sdf_detail

double sdfShapesDistance(const std::vector<SdfShape> &shapes, const double q[3]) noexcept { return shapesDistance(shapes, q); }

double sdfLocalDistance(const Binding &binding, const double q[3]) noexcept
{
    return sdfShapesDistance(binding.sdfShapes, q);
}

void bindSdf(const Definition &definition, const Matrix &world, Binding &binding) noexcept
{
    // local -> world = world × translate(offset); the inverse's rows go to the binding.
    auto local = world;
    for (auto row = 0; row < 3; ++row)
        local[static_cast<std::size_t>(row * 4 + 3)] += world[static_cast<std::size_t>(row * 4)] * definition.offset[0] +
            world[static_cast<std::size_t>(row * 4 + 1)] * definition.offset[1] + world[static_cast<std::size_t>(row * 4 + 2)] * definition.offset[2];
    Matrix inverse = kLbIdentity;
    if (!invert(local, inverse)) inverse = kLbIdentity;
    for (auto i = 0; i < 12; ++i) binding.sdfWorldToLocal[static_cast<std::size_t>(i)] = inverse[static_cast<std::size_t>(i)];
    auto scale = 0.0;
    for (auto column = 0; column < 3; ++column)
    {
        const double axis[3] = {local[static_cast<std::size_t>(column)], local[static_cast<std::size_t>(4 + column)], local[static_cast<std::size_t>(8 + column)]};
        scale += length3(axis) / 3;
    }
    binding.sdfScale = scale > 0 && std::isfinite(scale) ? scale : 1;
    double direction[3] = {definition.direction[0], definition.direction[1], definition.direction[2]}, worldDirection[3];
    transformVector(world, direction, worldDirection);
    const auto length = length3(worldDirection);
    for (auto k = 0; k < 3; ++k) binding.sdfDirection[static_cast<std::size_t>(k)] = length > 0 ? worldDirection[k] / length : (k == 0 ? 1 : 0);
    binding.sdfForce = definition.sdfForce;
    binding.hover = definition.hover;
    binding.sdfShapes = definition.sdfShapes;
    // Half the smallest cell, so that a normal is made of two different places of every grid.
    auto cell = 0.0;
    for (const auto &shape : binding.sdfShapes)
        if (shape.grid)
        {
            const auto own = shape.grid->header.boxSize[0] / shape.grid->header.dims[0];
            cell = cell > 0 ? std::min(cell, own) : own;
        }
    binding.sdfStep = cell > 0 ? 0.5 * cell : 1e-3;
}

void sampleSdf(const Binding &binding, const double p[3], Sample &result, double direction[3], double force[3],
               double nearest[3], std::uint32_t needs) noexcept
{
    const auto &m = binding.sdfWorldToLocal;
    const double q[3] = {m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3], m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7],
                         m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11]};
    const auto local = sdfLocalDistance(binding, q);
    const auto distance = local * binding.sdfScale;
    const auto influence = distance <= 0 ? 1.0 : std::max(0.0, 1.0 - distance / binding.radius);
    result.distance = distance;
    result.inside = distance <= 0 ? 1 : 0;
    result.influence = influence;
    result.count = influence > 0 ? 1 : 0;
    // #292: the normal takes six more distances, so it is found only for a reader that uses it. A force beyond the reach
    // is zero whatever the normal is.
    const auto pushes = (needs & NeedForce) != 0 && binding.sdfForce != SdfForce::None && influence != 0;
    if (!pushes && (needs & (NeedDirection | NeedNearest)) == 0) return;
    const auto step = binding.sdfStep;
    double gradient[3];
    for (auto k = 0; k < 3; ++k)
    {
        double a[3] = {q[0], q[1], q[2]}, b[3] = {q[0], q[1], q[2]};
        a[k] += step;
        b[k] -= step;
        const math::DoublePair both[3] = {{a[0], b[0]}, {a[1], b[1]}, {a[2], b[2]}};
        const auto distances = shapesDistance(binding.sdfShapes, both);
        gradient[k] = distances.first() - distances.second();
    }
    // To world by the transpose of the world-to-local rows.
    double normal[3];
    for (auto k = 0; k < 3; ++k) normal[k] = m[static_cast<std::size_t>(k)] * gradient[0] + m[static_cast<std::size_t>(4 + k)] * gradient[1] + m[static_cast<std::size_t>(8 + k)] * gradient[2];
    const auto length = length3(normal);
    if (length > 1e-12)
        for (auto k = 0; k < 3; ++k) normal[k] /= length;
    else
        normal[0] = 0, normal[1] = 1, normal[2] = 0;
    for (auto k = 0; k < 3; ++k)
    {
        direction[k] = normal[k];
        nearest[k] = p[k] - normal[k] * distance;
    }
    double push[3]{};
    switch (binding.sdfForce)
    {
    case SdfForce::Repel:
        for (auto k = 0; k < 3; ++k) push[k] = normal[k];
        break;
    case SdfForce::Attract:
    {
        const auto pull = std::clamp((distance - binding.hover) / binding.radius, -1.0, 1.0);
        for (auto k = 0; k < 3; ++k) push[k] = -normal[k] * pull;
        break;
    }
    case SdfForce::Flow:
    {
        const auto &d = binding.sdfDirection;
        const auto along = d[0] * normal[0] + d[1] * normal[1] + d[2] * normal[2];
        double tangent[3];
        for (auto k = 0; k < 3; ++k) tangent[k] = d[static_cast<std::size_t>(k)] - normal[k] * along;
        const auto size = length3(tangent);
        if (size > 1e-9)
            for (auto k = 0; k < 3; ++k) push[k] = tangent[k] / size;
        break;
    }
    case SdfForce::None: break;
    }
    for (auto k = 0; k < 3; ++k) force[k] += push[k] * binding.strength * influence;
}

static std::uint32_t bits(double value) noexcept
{
    const auto f = static_cast<float>(value);
    std::uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    return u;
}

static constexpr std::uint32_t kLbGridHeaderWords = 8;
static std::uint32_t gridWords(const SdfShape &shape) noexcept
{
    return shape.grid ? kLbGridHeaderWords + static_cast<std::uint32_t>(shape.grid->header.cellsPerFrame()) : 0u;
}

static std::uint32_t mix(std::uint32_t key, std::uint32_t word) noexcept { return (key ^ word) * 16777619u; } // FNV-1a by words

std::uint32_t sdfGridKey(const bake::Data &grid) noexcept
{
    const auto &h = grid.header;
    auto key = 2166136261u;
    for (auto axis = 0; axis < 3; ++axis) key = mix(mix(mix(key, bits(h.boxMin[axis])), bits(h.boxSize[axis])), static_cast<std::uint32_t>(h.dims[axis]));
    for (const auto value : grid.values) key = mix(key, bits(value));
    return key;
}

std::uint32_t packSdfGrids(const std::vector<Binding> *bindings, std::size_t fixed, std::vector<std::uint32_t> &out)
{
    auto words = 0u, key = 2166136261u;
    const auto each = [&](auto &&visit) {
        if (!bindings) return;
        for (const auto &binding : *bindings)
            if (binding.kind == Kind::Sdf)
                for (const auto &shape : binding.sdfShapes)
                    if (shape.grid) visit(shape);
    };
    each([&](const SdfShape &shape) { words += gridWords(shape); key = mix(mix(key, gridWords(shape)), shape.gridKey); });
    if (words == 0)
    {
        out.assign(fixed, 0u);
        return 0;
    }
    words += 2;
    const auto at = static_cast<std::uint32_t>(fixed);
    const auto before = world_field_pack::stillWords(out.data(), out.size());
    if (before == world_field_pack::StillWords{at, words, key})
    {
        out.resize(fixed + words);
        std::fill_n(out.begin(), fixed, 0u);
        return at + 2;
    }
    out.assign(fixed, 0u);
    out.reserve(fixed + words);
    out.insert(out.end(), {words, key});
    each([&](const SdfShape &shape) {
        const auto &h = shape.grid->header;
        out.insert(out.end(), {bits(h.boxMin[0]), bits(h.boxMin[1]), bits(h.boxMin[2]), bits(h.boxSize[0] / h.dims[0]),
            bits(h.dims[0]), bits(h.dims[1]), bits(h.dims[2]), 0u});
        const auto *values = shape.grid->frame(0);
        for (std::uint64_t i = 0; i < h.cellsPerFrame(); ++i) out.push_back(bits(values[i]));
    });
    return at + 2;
}

void packSdf(const Binding &binding, std::vector<std::uint32_t> &out, std::size_t base, std::uint32_t &grid)
{
    out[base + 1] = bits(binding.sdfStep);
    out[base + 6] = static_cast<std::uint32_t>(binding.sdfForce);
    out[base + 7] = bits(binding.hover);
    for (auto k = 0; k < 3; ++k) out[base + 8 + static_cast<std::size_t>(k)] = bits(binding.sdfDirection[static_cast<std::size_t>(k)]);
    out[base + 11] = bits(binding.sdfScale);
    out[base + 5] = static_cast<std::uint32_t>(out.size());
    for (const auto value : binding.sdfWorldToLocal) out.push_back(bits(value));
    out[base + 4] = static_cast<std::uint32_t>(binding.sdfShapes.size());
    // The fourth word of a shape says where its grid is (packSdfGrids).
    for (const auto &shape : binding.sdfShapes)
    {
        out.insert(out.end(), {bits(static_cast<int>(shape.op)), bits(static_cast<int>(shape.primitive)), bits(shape.smooth), shape.grid ? grid : 0u,
            bits(shape.center[0]), bits(shape.center[1]), bits(shape.center[2]), 0u,
            bits(shape.rotation[0]), bits(shape.rotation[1]), bits(shape.rotation[2]), bits(shape.rotation[3]),
            bits(shape.size[0]), bits(shape.size[1]), bits(shape.size[2]), 0u});
        grid += gridWords(shape);
    }
}
} // namespace liberafx::world_field::detail
