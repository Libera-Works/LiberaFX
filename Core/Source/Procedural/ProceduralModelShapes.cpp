#include "ProceduralModelInternal.h"
#include "../Math/LbDeterministicMath.h"

namespace liberafx::procedural_model {

static auto pathCenter(const LiberaProceduralModelDescriptor& d, float u, std::uint32_t patch) -> Vec3
{
    const auto angle = 2 * kLbPi * d.turns * u + (patch == 1 ? kLbPi : 0);
    if (d.shape == LIBERA_SHAPE_KNOT)
    {
        const auto t = 2 * kLbPi * u;
        const auto radius = (2 + liberafx::math::deterministic::cos(3 * t)) / 6;
        return {radius * liberafx::math::deterministic::cos(2 * t), liberafx::math::deterministic::sin(3 * t) / 3, radius * liberafx::math::deterministic::sin(2 * t)};
    }
    return {.35f * liberafx::math::deterministic::cos(angle), u - .5f, .35f * liberafx::math::deterministic::sin(angle)};
}

static auto tubePosition(const LiberaProceduralModelDescriptor& d, float u, float v, std::uint32_t patch) -> Vec3
{
    const auto center = pathCenter(d, u, patch);
    const auto tangent = normalized(pathCenter(d, u + .0001f, patch) - pathCenter(d, u - .0001f, patch));
    const auto angleAlongPath = d.shape == LIBERA_SHAPE_KNOT ? 4 * kLbPi * u :
        2 * kLbPi * d.turns * u + (patch == 1 ? kLbPi : 0);
    const auto radial = Vec3{liberafx::math::deterministic::cos(angleAlongPath), 0, liberafx::math::deterministic::sin(angleAlongPath)};
    const auto side = normalized(radial - tangent * dot(radial, tangent), {1, 0, 0});
    const auto up = normalized(cross(side, tangent));
    const auto angle = 2 * kLbPi * v;
    return center + (side * liberafx::math::deterministic::cos(angle) + up * liberafx::math::deterministic::sin(angle)) * d.tubeRadius;
}

// One axis of a grid of a Rounded Box at `along`, 0 to 1 from side to side: where the flat part ends or is (`inner`, in units), and
// the offset from there to the outer side in radii. The offsets are tangents of even angles, so the rows of an edge are even.
struct RoundedAxis { float inner, offset; };

static auto roundedRadius(const LiberaProceduralModelDescriptor& d) -> float
{
    // At 0 a whole row would lie on the edge, and at 0.5 the flat part would be one point: triangles without a size have no normal.
    return std::min({d.size[0], d.size[1], d.size[2]}) * std::clamp(d.tubeRadius, .001f, .49f);
}

static auto roundedAxis(const LiberaProceduralModelDescriptor& d, float along, float size) -> RoundedAxis
{
    const auto corner = static_cast<float>(d.segmentsV), flat = static_cast<float>(d.segmentsU);
    const auto row = along * (flat + 2 * corner);
    const auto half = .5f * size - roundedRadius(d);
    const auto offset = [&](float part)
    {
        if (part >= 1) return 1.0f; // the same number on all sides that meet there
        const auto angle = .25f * kLbPi * part;
        return liberafx::math::deterministic::sin(angle) / liberafx::math::deterministic::cos(angle);
    };
    if (row < corner) return {-half, -offset((corner - row) / corner)};
    if (row > flat + corner) return {half, offset((row - flat - corner) / corner)};
    return {half * (2 * (row - corner) / flat - 1), 0};
}

static auto roundedPosition(const LiberaProceduralModelDescriptor& d, const SourceSample& sample) -> Vec3
{
    const auto axis = sample.patch / 2;
    const auto end = [&](std::uint32_t lane) { return roundedAxis(d, sample.patch % 2 == 0 ? 1.0f : 0.0f, d.size[lane]); };
    const auto x = axis == 0 ? end(0) : roundedAxis(d, sample.u, d.size[0]);
    const auto y = axis == 1 ? end(1) : roundedAxis(d, sample.v, d.size[1]);
    const auto z = axis == 2 ? end(2) : roundedAxis(d, axis == 0 ? sample.u : sample.v, d.size[2]);
    return Vec3{x.inner, y.inner, z.inner} + normalized({x.offset, y.offset, z.offset}) * roundedRadius(d);
}

static auto unscaledPosition(const LiberaProceduralModelDescriptor& d, float u, float v, std::uint32_t patch) -> Vec3
{
    const auto t = 2 * kLbPi * u;
    const auto radial = [&](float radius, float height) -> Vec3
    {
        return {radius * liberafx::math::deterministic::cos(t), height, radius * liberafx::math::deterministic::sin(t)};
    };
    switch (d.shape)
    {
    case LIBERA_SHAPE_RIBBON:
        return {v - .5f, u - .5f, 0};
    case LIBERA_SHAPE_SLASH:
    {
        const auto profile = u <= 0 || u >= 1 ? 0.0f : liberafx::math::deterministic::pow(liberafx::math::deterministic::sin(kLbPi * u), .65f);
        return {(v - .5f) * profile + .25f * liberafx::math::deterministic::sin(kLbPi * u), u - .5f, 0};
    }
    case LIBERA_SHAPE_SPIRAL:
    {
        const auto angle = t * d.turns;
        const auto radius = .35f + (v - .5f) * .25f;
        return {radius * liberafx::math::deterministic::cos(angle), u - .5f, radius * liberafx::math::deterministic::sin(angle)};
    }
    case LIBERA_SHAPE_WAVE:
        return {v - .5f, u - .5f, .1f * liberafx::math::deterministic::sin(t)};
    case LIBERA_SHAPE_RING:
    case LIBERA_SHAPE_ARC:
    case LIBERA_SHAPE_DISK:
    case LIBERA_SHAPE_FLAME_RING:
    {
        const auto inner = d.shape == LIBERA_SHAPE_DISK ? 0 : d.innerRadius;
        const auto radius = .5f * (inner + (1 - inner) * v);
        const auto angle = d.shape == LIBERA_SHAPE_ARC ? d.sweepDegrees * kLbDegrees * u : t;
        const auto flame = d.shape == LIBERA_SHAPE_FLAME_RING ? .12f * v * liberafx::math::deterministic::pow(.5f + .5f * liberafx::math::deterministic::sin(9 * t), 3.0f) : 0;
        return {(radius + flame) * liberafx::math::deterministic::cos(angle), 0, (radius + flame) * liberafx::math::deterministic::sin(angle)};
    }
    case LIBERA_SHAPE_TORUS:
    {
        const auto tube = std::min(d.tubeRadius, .49f);
        const auto radius = .5f - tube + tube * liberafx::math::deterministic::cos(2 * kLbPi * v);
        return radial(radius, tube * liberafx::math::deterministic::sin(2 * kLbPi * v));
    }
    case LIBERA_SHAPE_CYLINDER:
        return radial(.5f, v - .5f);
    case LIBERA_SHAPE_CONE:
        return radial(.5f * (1 - v), v - .5f);
    case LIBERA_SHAPE_FLARE:
        return radial(.15f + .35f * v * v, v - .5f);
    case LIBERA_SHAPE_SPHERE:
    {
        const auto latitude = kLbPi * v;
        return radial(.5f * liberafx::math::deterministic::sin(latitude), -.5f * liberafx::math::deterministic::cos(latitude));
    }
    case LIBERA_SHAPE_HEMISPHERE:
    {
        const auto latitude = .5f * kLbPi * v;
        return radial(.5f * liberafx::math::deterministic::cos(latitude), liberafx::math::deterministic::sin(latitude));
    }
    case LIBERA_SHAPE_CAPSULE:
    {
        const auto height = std::max(d.size[1], .000001f);
        const auto radiusY = std::min(.5f, .5f * std::min(d.size[0], d.size[2]) / height);
        const auto halfBody = .5f - radiusY;
        if (v < .25f)
        {
            const auto angle = (v * 4 - 1) * .5f * kLbPi;
            return radial(.5f * liberafx::math::deterministic::cos(angle), -halfBody + radiusY * liberafx::math::deterministic::sin(angle));
        }
        if (v > .75f)
        {
            const auto angle = (v - .75f) * 2 * kLbPi;
            return radial(.5f * liberafx::math::deterministic::cos(angle), halfBody + radiusY * liberafx::math::deterministic::sin(angle));
        }
        return radial(.5f, halfBody * (4 * v - 2));
    }
    case LIBERA_SHAPE_PLANE:
        return {u - .5f, v - .5f, 0};
    case LIBERA_SHAPE_BOX:
        switch (patch)
        {
        case 0: return {.5f, v - .5f, u - .5f};
        case 1: return {-.5f, v - .5f, u - .5f};
        case 2: return {u - .5f, .5f, v - .5f};
        case 3: return {u - .5f, -.5f, v - .5f};
        case 4: return {u - .5f, v - .5f, .5f};
        default: return {u - .5f, v - .5f, -.5f};
        }
    case LIBERA_SHAPE_CROSS:
        return patch == 0 ? Vec3{v - .5f, u - .5f, 0} : Vec3{0, u - .5f, v - .5f};
    case LIBERA_SHAPE_SPIKE:
    {
        auto p = radial(.5f * (1 - v), v - .5f);
        const auto divisor = std::max(std::abs(liberafx::math::deterministic::cos(t)), std::abs(liberafx::math::deterministic::sin(t)));
        p.x /= divisor;
        p.z /= divisor;
        return p;
    }
    case LIBERA_SHAPE_LEAF:
    {
        const auto profile = u <= 0 || u >= 1 ? 0.0f : liberafx::math::deterministic::sin(kLbPi * u);
        return {(v - .5f) * profile, u - .5f, .08f * profile * (1 - 4 * (v - .5f) * (v - .5f))};
    }
    case LIBERA_SHAPE_SWIRL:
    {
        const auto width = u <= 0 || u >= 1 ? 0.0f : .15f * liberafx::math::deterministic::sin(kLbPi * u);
        const auto radius = .5f * u + (v - .5f) * width;
        return {radius * liberafx::math::deterministic::cos(t * d.turns), radius * liberafx::math::deterministic::sin(t * d.turns), 0};
    }
    case LIBERA_SHAPE_DOUBLE_HELIX:
    case LIBERA_SHAPE_COIL:
    case LIBERA_SHAPE_KNOT:
        return tubePosition(d, u, v, patch);
    default:
        return {};
    }
}

auto basePosition(const LiberaProceduralModelDescriptor& d, const SourceSample& sample) -> Vec3
{
    constexpr auto capFlag = 0x10000000u;
    constexpr auto endFlag = 0x20000000u;
    if (d.shape == LIBERA_SHAPE_ROUNDED_BOX) return roundedPosition(d, sample);
    auto p = Vec3{};
    if (evenSphere(d.shape))
    {
        p = evenSpherePosition(d, sample.patch & ~capFlag) * ((sample.patch & capFlag) != 0 ? sample.v : 1.0f);
    }
    else if ((sample.patch & capFlag) != 0)
    {
        const auto end = (sample.patch & endFlag) != 0;
        const auto patch = sample.patch & 0xffffu;
        if (d.shape == LIBERA_SHAPE_COIL || d.shape == LIBERA_SHAPE_DOUBLE_HELIX)
        {
            const auto center = pathCenter(d, end ? 1.0f : 0.0f, patch);
            p = center + (tubePosition(d, end ? 1.0f : 0.0f, sample.u, patch) - center) * sample.v;
        }
        else
        {
            const auto rim = unscaledPosition(d, sample.u, end ? 1.0f : 0.0f, patch);
            p = {rim.x * sample.v, rim.y, rim.z * sample.v};
        }
    }
    else
    {
        p = unscaledPosition(d, sample.u, sample.v, sample.patch);
    }
    return {p.x * d.size[0], p.y * d.size[1], p.z * d.size[2]};
}

auto baseUv(const LiberaProceduralModelDescriptor& d, const SourceSample& sample) -> std::array<float, 2>
{
    if (d.shape == LIBERA_SHAPE_ROUNDED_BOX)
    {
        // Each side has the whole picture, as on a Box: a row lies where it was before the edge was rounded.
        const auto at = [&](float along, float size)
        {
            const auto place = roundedAxis(d, along, size);
            return size > 0 ? .5f + (place.inner + place.offset * roundedRadius(d)) / size : along;
        };
        const auto axis = sample.patch / 2;
        return {at(sample.u, d.size[axis == 0 ? 2 : 0]), at(sample.v, d.size[axis == 1 ? 2 : 1])};
    }
    if ((sample.patch & 0x10000000u) != 0)
    {
        return {.5f + .5f * sample.v * liberafx::math::deterministic::cos(2 * kLbPi * sample.u),
            .5f + .5f * sample.v * liberafx::math::deterministic::sin(2 * kLbPi * sample.u)};
    }
    return {sample.u, sample.v};
}

auto resolvePivot(const LiberaProceduralModelDescriptor& d, const Vec3* chosen,
    const Bounds& bounds, Vec3& pivot) -> LiberaResult
{
    pivot = bounds.center();
    switch (d.pivotMode)
    {
    case LIBERA_PIVOT_CENTER: break;
    case LIBERA_PIVOT_BASE: pivot.y = bounds.minimum.y; break;
    case LIBERA_PIVOT_TIP: pivot.y = bounds.maximum.y; break;
    case LIBERA_PIVOT_ORIGIN: pivot = {}; break;
    case LIBERA_PIVOT_CUSTOM: pivot = {d.pivot[0], d.pivot[1], d.pivot[2]}; break;
    case LIBERA_PIVOT_START:
    case LIBERA_PIVOT_END:
    {
        auto plain = d; // an even ball has no rows and columns: its ends are those of the plain one
        if (evenSphere(d.shape)) plain.shape = d.shape == LIBERA_SHAPE_EVEN_SPHERE ? LIBERA_SHAPE_SPHERE : LIBERA_SHAPE_HEMISPHERE;
        pivot = basePosition(plain, {d.pivotMode == LIBERA_PIVOT_END ? 1.0f : 0.0f, .5f, 0});
        break;
    }
    case LIBERA_PIVOT_VERTEX:
        if (chosen == nullptr)
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        pivot = *chosen;
        break;
    default: return LIBERA_INVALID_ARGUMENT;
    }
    return finite(pivot) ? LIBERA_OK : LIBERA_NON_FINITE;
}

}
