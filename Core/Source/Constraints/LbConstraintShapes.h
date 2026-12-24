// How a point meets the Constraint Shapes (#193, #461; docs/design/constraint-domain.md §12). A shape with a Matrix has a place
// for the start and the end of every substep. One without is where its settings say, and costs what it did before.
#pragma once
#include "../Particles/LbCpuParticlesInternal.h"
#include <cmath>
#include <cstddef>

namespace liberafx::cpu_particle_detail::constraint_shapes_detail {
using Vector = collide_node_detail::CollideVector3<double>;

// A point this near to a shape's surface (metres) rests on it, so friction holds it.
inline constexpr double kLbContactSkin = 1e-4;

struct Frame final {
    Vector middle;
    Vector axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; // unit length, at right angles to each other
};
// A shape at the end of a substep. The contact is tested at `center` with `size`; for a turned box in its own frame, where
// its center is zero.
struct PosedShape final {
    collide_node_detail::CollideShape shape = collide_node_detail::CollideShape::Plane;
    bool inside = false, turned = false, moves = false;
    Vector center, size;
    Frame now, last; // only with `moves`
};

inline auto dot(const Vector& a, const Vector& b) noexcept -> double { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline auto along(const Frame& frame, const Vector& local) noexcept -> Vector
{
    const auto& a = frame.axes;
    return {a[0].x * local.x + a[1].x * local.y + a[2].x * local.z, a[0].y * local.x + a[1].y * local.y + a[2].y * local.z,
        a[0].z * local.x + a[1].z * local.y + a[2].z * local.z};
}
inline auto into(const Frame& frame, const Vector& point) noexcept -> Vector
{
    const auto d = Vector{point.x - frame.middle.x, point.y - frame.middle.y, point.z - frame.middle.z};
    return {dot(frame.axes[0], d), dot(frame.axes[1], d), dot(frame.axes[2], d)};
}

// The unit axes of a matrix's columns, made at right angles from the first one on. A column with no length (a scale of 0) or
// one that lies in the others gives way to a free direction.
inline void setAxes(const Vector (&columns)[3], Vector (&axes)[3]) noexcept
{
    const auto rest = [&axes](Vector v, int count) noexcept {
        for (auto k = 0; k < count; ++k)
        {
            const auto part = dot(v, axes[k]);
            v = {v.x - axes[k].x * part, v.y - axes[k].y * part, v.z - axes[k].z * part};
        }
        return v;
    };
    constexpr Vector kLbUnits[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (auto axis = 0; axis < 3; ++axis)
    {
        auto v = rest(columns[axis], axis);
        auto length = std::sqrt(dot(v, v));
        if (!(length > 1e-9 * std::sqrt(dot(columns[axis], columns[axis]))))
        {
            length = 0;
            for (const auto& unit : kLbUnits)
            {
                const auto other = rest(unit, axis);
                const auto size = std::sqrt(dot(other, other));
                if (size > length) v = other, length = size;
            }
        }
        axes[axis] = {v.x / length, v.y / length, v.z / length};
    }
}

// Puts `out` where the shape is at `share` (0 .. 1) of the way from its last place to the new one. The first call for a step
// is with 0.
inline void pose(const ConstraintShape& shape, double share, PosedShape& out) noexcept
{
    out.shape = shape.shape;
    out.inside = shape.inside;
    out.center = shape.center;
    out.size = shape.size;
    if (!shape.matrix) return;
    auto m = world_field::Matrix{};
    for (auto lane = std::size_t{}; lane < m.size(); ++lane) m[lane] = shape.from[lane] + (shape.to[lane] - shape.from[lane]) * share;
    const Vector columns[3] = {{m[0], m[4], m[8]}, {m[1], m[5], m[9]}, {m[2], m[6], m[10]}};
    const auto& c = shape.center;
    out.moves = true;
    out.last = out.now;
    setAxes(columns, out.now.axes);
    out.now.middle = {m[0] * c.x + m[1] * c.y + m[2] * c.z + m[3], m[4] * c.x + m[5] * c.y + m[6] * c.z + m[7],
        m[8] * c.x + m[9] * c.y + m[10] * c.z + m[11]};
    out.center = out.now.middle;
    const Vector scale = {std::sqrt(dot(columns[0], columns[0])), std::sqrt(dot(columns[1], columns[1])), std::sqrt(dot(columns[2], columns[2]))};
    if (shape.shape == collide_node_detail::CollideShape::Plane) out.size = along(out.now, shape.size);
    // A sphere stays one: its largest scale counts.
    else if (shape.shape == collide_node_detail::CollideShape::Sphere) out.size.x = shape.size.x * std::fmax(scale.x, std::fmax(scale.y, scale.z));
    else
    {
        out.turned = true;
        out.center = {};
        out.size = {shape.size.x * scale.x, shape.size.y * scale.y, shape.size.z * scale.z};
    }
}

// How far a point that was at `start` when the substep began goes when the shape takes it along.
inline auto carried(const PosedShape& shape, const Vector& start) noexcept -> Vector
{
    if (!shape.moves) return {};
    const auto turned = along(shape.now, into(shape.last, start));
    return {shape.now.middle.x + turned.x - start.x, shape.now.middle.y + turned.y - start.y, shape.now.middle.z + turned.z - start.z};
}

// True when `x` is surely further than `radius` from a Sphere or Box it is kept out of: no need for the contact, which costs
// a square root and divisions. The margin is far above rounding, so the result is the contact's.
inline bool farFrom(const PosedShape& shape, double radius, const Vector& x) noexcept
{
    if (shape.inside || shape.shape == collide_node_detail::CollideShape::Plane) return false;
    const double d[3] = {std::abs(x.x - shape.center.x), std::abs(x.y - shape.center.y), std::abs(x.z - shape.center.z)};
    const auto reach = [radius](double size) { return (std::fmax(size, 0.0) + radius) * 1.000001 + 1e-9; };
    if (shape.shape == collide_node_detail::CollideShape::Box)
        return d[0] > reach(shape.size.x) || d[1] > reach(shape.size.y) || d[2] > reach(shape.size.z);
    const auto sphere = reach(shape.size.x);
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > sphere * sphere;
}

// Where `x` meets the shape. False when it is surely further than `radius` and `test` allows to skip the rest.
inline bool meet(const PosedShape& shape, double radius, bool test, const double (&x)[3], collide_node_detail::CollideContact<double>& contact) noexcept
{
    const auto point = shape.turned ? into(shape.now, {x[0], x[1], x[2]}) : Vector{x[0], x[1], x[2]};
    if (test && farFrom(shape, radius, point)) return false;
    contact = collide_node_detail::collideContact<double>(shape.shape, shape.inside, point, shape.center, shape.size);
    if (shape.turned) contact.normal = along(shape.now, contact.normal);
    return true;
}

// Pushes `x` out of every shape, in their order (the last one wins where two disagree).
inline void pushOut(const PosedShape* shapes, std::size_t count, double radius, double (&x)[3]) noexcept
{
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto contact = collide_node_detail::CollideContact<double>{};
        if (!meet(shapes[index], radius, true, x, contact) || !(contact.distance < radius)) continue;
        const auto push = radius - contact.distance;
        x[0] += contact.normal.x * push;
        x[1] += contact.normal.y * push;
        x[2] += contact.normal.z * push;
    }
}

// Takes `share` of the sliding part of the motion start -> x from a point that rests on a shape (the last one it touches).
// Sliding is against the shape's surface, so a shape that moves carries the point along.
inline void rub(const PosedShape* shapes, std::size_t count, double radius, double share, const double (&start)[3], double (&x)[3]) noexcept
{
    const PosedShape* under = nullptr;
    auto normal = Vector{};
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto contact = collide_node_detail::CollideContact<double>{};
        meet(shapes[index], radius, false, x, contact);
        if (!(contact.distance < radius + kLbContactSkin)) continue;
        under = &shapes[index];
        normal = contact.normal;
    }
    if (!under) return;
    const auto own = carried(*under, {start[0], start[1], start[2]});
    const double slide[3] = {x[0] - start[0] - own.x, x[1] - start[1] - own.y, x[2] - start[2] - own.z};
    const double n[3] = {normal.x, normal.y, normal.z};
    const auto part = slide[0] * n[0] + slide[1] * n[1] + slide[2] * n[2];
    for (auto axis = 0u; axis < 3; ++axis) x[axis] -= (slide[axis] - n[axis] * part) * share;
    pushOut(shapes, count, radius, x);
}
}
