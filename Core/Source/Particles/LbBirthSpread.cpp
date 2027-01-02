#include "../Math/LbFloatPolicy.h"
#include "LbBirthSpread.h"
#include "../Math/LbDeterministicMath.h"
#include "../Vm/LbVfxProgramAccess.h"
#include "LbCpuParticleTables.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace liberafx::birth_spread {
namespace birth_spread_detail {
using Linear = std::array<double, 9>;

inline auto linearOf(const Matrix& matrix) noexcept -> Linear
{
    return {matrix[0], matrix[1], matrix[2], matrix[4], matrix[5], matrix[6], matrix[8], matrix[9], matrix[10]};
}

inline auto multiply(const Linear& a, const Linear& b) noexcept -> Linear
{
    auto out = Linear{};
    for (auto r = 0u; r < 3; ++r)
        for (auto c = 0u; c < 3; ++c) out[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
    return out;
}

inline auto transpose(const Linear& m) noexcept -> Linear
{
    return {m[0], m[3], m[6], m[1], m[4], m[7], m[2], m[5], m[8]};
}

// False for a matrix that is singular or not finite.
inline auto invert(const Linear& m, Linear& out, double& determinant) noexcept -> bool
{
    constexpr auto kLbSingular = 1e-12; // of the largest entry cubed
    const auto c0 = m[4] * m[8] - m[5] * m[7], c1 = m[5] * m[6] - m[3] * m[8], c2 = m[3] * m[7] - m[4] * m[6];
    determinant = m[0] * c0 + m[1] * c1 + m[2] * c2;
    auto largest = 0.0;
    for (const auto value : m) largest = std::max(largest, std::fabs(value));
    if (!std::isfinite(determinant) || std::fabs(determinant) <= kLbSingular * largest * largest * largest) return false;
    const auto scale = 1.0 / determinant;
    out = {c0 * scale, (m[2] * m[7] - m[1] * m[8]) * scale, (m[1] * m[5] - m[2] * m[4]) * scale,
        c1 * scale, (m[0] * m[8] - m[2] * m[6]) * scale, (m[2] * m[3] - m[0] * m[5]) * scale,
        c2 * scale, (m[1] * m[6] - m[0] * m[7]) * scale, (m[0] * m[4] - m[1] * m[3]) * scale};
    return true;
}

// The rotation of the polar decomposition m = rotation x stretch, by Newton steps to the mean with the inverse transpose.
inline auto rotationOf(Linear m, Linear& rotation) noexcept -> bool
{
    constexpr auto kLbSteps = 24;
    constexpr auto kLbSettled = 1e-13;
    for (auto step = 0; step < kLbSteps; ++step)
    {
        auto inverse = Linear{};
        auto determinant = 0.0;
        if (!invert(m, inverse, determinant) || determinant <= 0) return false; // mirrored
        const auto other = transpose(inverse);
        auto change = 0.0;
        for (auto index = 0u; index < 9; ++index)
        {
            const auto next = 0.5 * (m[index] + other[index]);
            change = std::max(change, std::fabs(next - m[index]));
            m[index] = next;
        }
        if (change < kLbSettled) break;
    }
    rotation = m;
    return true;
}

// The axis and angle (0 .. pi) of a rotation, by way of its quaternion.
inline void axisAngle(const Linear& r, std::array<double, 3>& axis, double& angle) noexcept
{
    const auto trace = r[0] + r[4] + r[8];
    // Four times each component's square; the largest decides, so that nothing small is divided by.
    const std::array<double, 4> squares{1 + trace, 1 + r[0] - r[4] - r[8], 1 - r[0] + r[4] - r[8], 1 - r[0] - r[4] + r[8]};
    const auto largest = static_cast<std::size_t>(std::max_element(squares.begin(), squares.end()) - squares.begin());
    auto q = std::array<double, 4>{}; // w, x, y, z times four times the largest component
    switch (largest)
    {
    case 0: q = {squares[0], r[7] - r[5], r[2] - r[6], r[3] - r[1]}; break;
    case 1: q = {r[7] - r[5], squares[1], r[1] + r[3], r[2] + r[6]}; break;
    case 2: q = {r[2] - r[6], r[1] + r[3], squares[2], r[5] + r[7]}; break;
    default: q = {r[3] - r[1], r[2] + r[6], r[5] + r[7], squares[3]}; break;
    }
    if (q[0] < 0)
        for (auto& value : q) value = -value;
    const auto length = std::sqrt(q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(length > 0)) return;
    axis = {q[1] / length, q[2] / length, q[3] / length};
    angle = 2 * math::deterministic::atan2Radians(length, q[0]);
}

// Rows with their three columns turned about the axis; the place stays.
inline auto turned(const Rows& rows, const std::array<double, 3>& axis, double sine, double cosine) noexcept -> Rows
{
    auto out = rows;
    for (auto c = 0u; c < 3; ++c)
    {
        const std::array<double, 3> v{rows[c], rows[4 + c], rows[8 + c]};
        const auto along = (axis[0] * v[0] + axis[1] * v[1] + axis[2] * v[2]) * (1 - cosine);
        out[c] = v[0] * cosine + (axis[1] * v[2] - axis[2] * v[1]) * sine + axis[0] * along;
        out[4 + c] = v[1] * cosine + (axis[2] * v[0] - axis[0] * v[2]) * sine + axis[1] * along;
        out[8 + c] = v[2] * cosine + (axis[0] * v[1] - axis[1] * v[0]) * sine + axis[2] * along;
    }
    return out;
}

inline auto cosine(double radians) noexcept -> double
{
    constexpr auto kLbQuarter = 1.5707963267948966;
    return math::deterministic::sinRadians(radians + kLbQuarter);
}
} // namespace birth_spread_detail
using namespace birth_spread_detail;

auto Rates::read(Instance& scope, const std::vector<std::array<std::uint8_t, 16>>& nodes, double& total, double& whole) noexcept -> bool
{
    using namespace vfx_runtime_detail;
    if (indices.size() != nodes.size())
    {
        const auto* program = InstanceAccess::program(scope);
        if (!program) return false;
        const auto view = ProgramAccess::view(*program);
        const auto rate = cpu_particle_detail::typeId(0x40);
        try
        {
            indices.clear();
            for (const auto& node : nodes)
            {
                auto index = 0u;
                while (index < view.nodeCount && std::memcmp(view.nodeId(index), node.data(), 16) != 0) ++index;
                if (index == view.nodeCount || !view.bindings || !view.bindings[index].descriptor ||
                    std::memcmp(view.bindings[index].descriptor->typeId, rate.data(), 16) != 0) return false;
                indices.push_back(index);
            }
        }
        catch (const std::bad_alloc&) { return false; }
    }
    total = whole = 0;
    for (const auto index : indices)
    {
        const auto& state = *static_cast<const EmitterState*>(InstanceAccess::state(scope, index));
        total += state.total;
        whole += std::floor(state.total);
    }
    return true;
}

auto makeWay(const Matrix& previous, const Matrix& current) noexcept -> Way
{
    auto way = Way{};
    std::copy_n(previous.begin(), 12, way.from.begin());
    std::copy_n(current.begin(), 12, way.end.begin());
    way.to = way.end;
    const auto before = linearOf(previous), after = linearOf(current);
    if (before == after) return way;
    auto inverse = Linear{}, rotation = Linear{};
    auto determinant = 0.0;
    if (!invert(before, inverse, determinant) || !rotationOf(multiply(after, inverse), rotation)) return way;
    axisAngle(rotation, way.axis, way.angle);
    way.to = turned(way.end, way.axis, -math::deterministic::sinRadians(way.angle), cosine(way.angle));
    return way;
}

auto Way::at(double part) const noexcept -> Rows
{
    if (part >= 1) return end;
    auto rows = from;
    for (auto index = 0u; index < 12; ++index) rows[index] += (to[index] - from[index]) * part;
    const auto turn = angle * part;
    return angle == 0 ? rows : turned(rows, axis, math::deterministic::sinRadians(turn), cosine(turn));
}

auto Way::rest(double part) const noexcept -> Matrix
{
    const auto start = at(part);
    const auto linear = [](const Rows& m) noexcept { return Linear{m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]}; };
    auto inverse = Linear{};
    auto determinant = 0.0;
    if (!invert(linear(start), inverse, determinant)) return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const auto left = multiply(linear(end), inverse);
    auto out = Matrix{};
    for (auto r = 0u; r < 3; ++r)
    {
        std::copy_n(left.begin() + r * 3, 3, out.begin() + r * 4);
        out[r * 4 + 3] = end[r * 4 + 3] - (left[r * 3] * start[3] + left[r * 3 + 1] * start[7] + left[r * 3 + 2] * start[11]);
    }
    out[15] = 1;
    return out;
}

auto lastPart(const Matrix& previous, const Matrix& current, double share) noexcept -> Delta
{
    auto delta = Delta{};
    if (!(share > 0)) return delta;
    const auto way = makeWay(previous, current);
    const auto part = std::max(1 - share, 0.0);
    const auto start = way.at(part);
    delta.matrix = way.rest(part);
    for (auto lane = 0u; lane < 3; ++lane) delta.position[lane] = current[lane * 4 + 3] - start[lane * 4 + 3];
    return delta;
}

auto Births::part(std::uint64_t index) const noexcept -> double
{
    if (index >= count || !(amount > 0)) return 1;
    return std::max(0.0, std::min((static_cast<double>(index) + 1 - fraction) / amount, 1.0));
}

auto Track::advance(const Matrix& current, double nextTotal, double nextWhole, bool jumped, Births& births, Matrix& previous) noexcept -> bool
{
    const auto moves = current != matrix;
    const auto spread = started && !jumped && nextTotal > total && nextWhole - whole >= (moves ? 1 : 2);
    if (spread)
    {
        births.count = static_cast<std::uint32_t>(std::min(nextWhole - whole, 4294967295.0));
        births.fraction = total - std::floor(total);
        births.amount = nextTotal - total;
        births.moves = moves;
        previous = matrix;
    }
    matrix = current;
    total = nextTotal;
    whole = nextWhole;
    started = true;
    return spread;
}

auto pack(const Way& way, const Births& births) noexcept -> GpuRows
{
    auto rows = GpuRows{static_cast<float>(births.count), static_cast<float>(births.fraction),
        static_cast<float>(1.0 / births.amount), static_cast<float>(way.angle)};
    for (auto index = 0u; index < 12; ++index)
    {
        rows[4 + index] = static_cast<float>(way.from[index]);
        rows[16 + index] = static_cast<float>(way.to[index]);
    }
    for (auto lane = 0u; lane < 3; ++lane) rows[28 + lane] = static_cast<float>(way.axis[lane]);
    rows[31] = births.moves ? 0.0f : 1.0f;
    return rows;
}
} // namespace liberafx::birth_spread
