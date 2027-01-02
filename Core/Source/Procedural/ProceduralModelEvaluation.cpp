#include "ProceduralModelKernels.h"
#include "../Math/LbDeterministicMath.h"
#include "LbProceduralNoise.h"

namespace liberafx::procedural_model {

static auto rotateAxis(Vec3 p, std::uint32_t axis, float sine, float cosine) -> Vec3
{
    const auto b = (axis + 1) % 3, c = (axis + 2) % 3;
    const auto x = p[b], y = p[c];
    p[b] = x * cosine - y * sine;
    p[c] = x * sine + y * cosine;
    return p;
}

static auto rotateAxis(Vec3 p, std::uint32_t axis, float angle) -> Vec3
{
    return rotateAxis(p, axis, liberafx::math::deterministic::sin(angle), liberafx::math::deterministic::cos(angle));
}

static auto rotateEuler(Vec3 p, Vec3 angles) -> Vec3
{
    for (auto axis = 0u; axis < 3; ++axis)
    {
        p = rotateAxis(p, axis, angles[axis] * kLbDegrees);
    }
    return p;
}

auto copyTransform(const LiberaProceduralModelModifier& m, std::uint32_t copy, Vec3 pivot) -> Affine
{
    const auto factor = static_cast<float>(copy);
    const auto angles = Vec3{m.values[3], m.values[4], m.values[5]} * factor;
    const auto scale = Vec3{liberafx::math::deterministic::pow(m.values[6], factor), liberafx::math::deterministic::pow(m.values[7], factor), liberafx::math::deterministic::pow(m.values[8], factor)};
    auto out = Affine{};
    out.x = rotateEuler({scale.x, 0, 0}, angles);
    out.y = rotateEuler({0, scale.y, 0}, angles);
    out.z = rotateEuler({0, 0, scale.z}, angles);
    auto offset = Vec3{m.values[0], m.values[1], m.values[2]} * factor;
    if ((m.flags & LIBERA_MOD_RADIAL_ARRAY) != 0)
    {
        const auto divisor = m.count > 1 && std::abs(m.values[10]) < 359.999f ? m.count - 1 : m.count;
        const auto angle = m.values[10] * kLbDegrees * factor / static_cast<float>(divisor);
        out.x = rotateAxis(out.x, m.axis, angle);
        out.y = rotateAxis(out.y, m.axis, angle);
        out.z = rotateAxis(out.z, m.axis, angle);
        auto radius = Vec3{};
        radius[(m.axis + 1) % 3] = m.values[9];
        offset = offset + rotateAxis(radius, m.axis, angle);
    }
    out.translation = pivot + offset - out.x * pivot.x - out.y * pivot.y - out.z * pivot.z;
    return out;
}

auto placeTransform(Vec3 point, Vec3 up, Vec3 degrees, float scale, Vec3 pivot) -> Affine
{
    auto out = Affine{};
    for (auto axis = 0u; axis < 3; ++axis)
    {
        if (degrees[axis] == 0)
        {
            continue;
        }
        const auto angle = degrees[axis] * kLbDegrees;
        const auto sine = liberafx::math::deterministic::sin(angle), cosine = liberafx::math::deterministic::cos(angle);
        out.x = rotateAxis(out.x, axis, sine, cosine);
        out.y = rotateAxis(out.y, axis, sine, cosine);
        out.z = rotateAxis(out.z, axis, sine, cosine);
    }
    const auto around = Vec3{up.z, 0, -up.x}; // +Y x up
    const auto turned = [&](Vec3 v)
    {
        // Straight down every axis is as short; this one is X.
        return up.y < -.999999f ? Vec3{v.x, -v.y, -v.z} :
            v * up.y + cross(around, v) + around * (dot(around, v) / (1 + up.y));
    };
    out.x = turned(out.x) * scale;
    out.y = turned(out.y) * scale;
    out.z = turned(out.z) * scale;
    out.translation = point - out.x * pivot.x - out.y * pivot.y - out.z * pivot.z;
    return out;
}

// The angles of a Transform, worked out once for all its points.
struct Turn {
    Vec3 sine, cosine;
};

static auto turnOf(const LiberaProceduralModelModifier& m) -> Turn
{
    auto out = Turn{};
    for (auto axis = 0u; m.kind == LIBERA_MOD_TRANSFORM && axis < 3; ++axis)
    {
        const auto angle = m.values[3 + axis] * kLbDegrees;
        out.sine[axis] = liberafx::math::deterministic::sin(angle);
        out.cosine[axis] = liberafx::math::deterministic::cos(angle);
    }
    return out;
}

static auto deformPoint(const LiberaProceduralModelModifier& m, const Turn& turn, Vec3 p, float u,
    const Bounds& bounds, Vec3 pivot, double time) -> Vec3
{
    auto relative = p - pivot;
    const auto extent = std::max(bounds.maximum[m.axis] - bounds.minimum[m.axis], 1.e-6f);
    switch (m.kind)
    {
    case LIBERA_MOD_TWIST:
    {
        // Speed turns every place alike, so the twist travels along the axis and is never wound up tighter.
        const auto turned = static_cast<float>(std::fmod(time * m.values[1], 360.0));
        return pivot + rotateAxis(relative, m.axis, m.values[0] * kLbDegrees * relative[m.axis] / extent + turned * kLbDegrees);
    }
    case LIBERA_MOD_BEND:
    {
        const auto curvature = m.values[0] * kLbDegrees / extent;
        if (std::abs(curvature) <= 1.e-7f)
        {
            return p;
        }
        const auto side = (m.axis + 2) % 3;
        const auto angle = relative[m.axis] * curvature;
        const auto sine = liberafx::math::deterministic::sin(angle), cosine = liberafx::math::deterministic::cos(angle);
        const auto across = relative[side];
        relative[side] = (1 - cosine) / curvature + across * cosine;
        relative[m.axis] = sine / curvature - across * sine;
        return pivot + relative;
    }
    case LIBERA_MOD_TAPER:
    {
        const auto t = std::clamp((p[m.axis] - bounds.minimum[m.axis]) / extent, 0.0f, 1.0f);
        const auto scale = 1 + (m.values[0] - 1) * t;
        relative[(m.axis + 1) % 3] *= scale;
        relative[(m.axis + 2) % 3] *= scale;
        return pivot + relative;
    }
    case LIBERA_MOD_WAVE:
    {
        const auto phase = std::fmod(static_cast<double>(m.values[2]) + time * m.values[3], 1.0);
        p[m.axis] += m.values[0] * liberafx::math::deterministic::sin(2 * kLbPi * (m.values[1] * u + static_cast<float>(phase)));
        return p;
    }
    case LIBERA_MOD_SWIRL:
    {
        const auto b = (m.axis + 1) % 3, c = (m.axis + 2) % 3;
        const auto radius = m.values[1] > 0 ? m.values[1] :
            .5f * std::max(bounds.maximum[b] - bounds.minimum[b], bounds.maximum[c] - bounds.minimum[c]);
        const auto distance = std::sqrt(relative[b] * relative[b] + relative[c] * relative[c]);
        const auto weight = std::clamp(1 - distance / std::max(radius, 1.e-6f), 0.0f, 1.0f);
        return pivot + rotateAxis(relative, m.axis, m.values[0] * kLbDegrees * weight * weight);
    }
    case LIBERA_MOD_NOISE:
    {
        const auto phase = static_cast<float>(std::fmod(static_cast<double>(m.values[2]) + time * m.values[3], 4096.0));
        const auto coordinate = relative * m.values[1] + Vec3{phase, phase * .73f, phase * .37f};
        for (auto axis = 0u; axis < 3; ++axis)
        {
            p[axis] += m.values[0] * (procedural_noise::fractal3(coordinate.x, coordinate.y, coordinate.z,
                m.seed + axis * 0x68bc21ebu, m.count, m.values[4]) * 2 - 1);
        }
        return p;
    }
    case LIBERA_MOD_ROUND:
    {
        const auto radius = m.values[1] > 0 ? m.values[1] : .5f *
            std::max({bounds.maximum.x - bounds.minimum.x, bounds.maximum.y - bounds.minimum.y, bounds.maximum.z - bounds.minimum.z});
        const auto target = dot(relative, relative) > 1.e-20f ? normalized(relative) * radius : Vec3{};
        return pivot + relative * (1 - m.values[0]) + target * m.values[0];
    }
    case LIBERA_MOD_TRANSFORM:
        relative = {relative.x * m.values[6], relative.y * m.values[7], relative.z * m.values[8]};
        for (auto axis = 0u; axis < 3; ++axis)
        {
            relative = rotateAxis(relative, axis, turn.sine[axis], turn.cosine[axis]);
        }
        return pivot + relative + Vec3{m.values[0], m.values[1], m.values[2]};
    case LIBERA_MOD_MIRROR:
        p[m.axis] = 2 * pivot[m.axis] - p[m.axis];
        return p;
    default:
        return p;
    }
}

void deformPositions(const LiberaProceduralModelModifier& modifier, const Vec3* positions, const Uv* uvs,
    const std::uint8_t* selected, std::uint32_t count, const Bounds& bounds, Vec3 pivot, double time, Vec3* out)
{
    const auto m = modifier; // a copy cannot overlap `out`
    const auto extent = bounds;
    const auto turn = turnOf(m);
    for (auto i = 0u; i < count; ++i)
    {
        out[i] = selected == nullptr || selected[i] != 0 ?
            deformPoint(m, turn, positions[i], uvs[i][0], extent, pivot, time) : positions[i];
    }
}

}
