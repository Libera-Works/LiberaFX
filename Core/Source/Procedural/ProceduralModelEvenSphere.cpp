#include "ProceduralModelInternal.h"
#include "../Math/LbDeterministicMath.h"

// #479 Even Sphere and Even Hemisphere: an icosahedron with a corner on top, every face divided into triangles, all points on the
// ball. Its points lie in rings: ring r has 5 * w points, r of them on each of the 5 sectors near the top, n in the middle and
// fewer again below (n: the divisions of an edge). Between two rings are only triangles, so the edges are nearly equally long.
// With an even n a ring lies on the equator, where the half ball ends.
namespace liberafx::procedural_model {

static constexpr auto kLbSectors = 5u;
static constexpr auto kLbRingStride = 2048u; // a sample's patch is ring * kLbRingStride + point; a ring has at most 1280 points

auto evenSphere(std::uint32_t shape) -> bool
{
    return shape == LIBERA_SHAPE_EVEN_SPHERE || shape == LIBERA_SHAPE_EVEN_HEMISPHERE;
}

static auto divisions(const LiberaProceduralModelDescriptor& d) -> std::uint32_t
{
    return d.shape == LIBERA_SHAPE_EVEN_HEMISPHERE ? d.segmentsU + d.segmentsU % 2 : d.segmentsU;
}

static auto rings(const LiberaProceduralModelDescriptor& d) -> std::uint32_t
{
    const auto n = divisions(d);
    return d.shape == LIBERA_SHAPE_EVEN_HEMISPHERE ? n + n / 2 : 3 * n;
}

// The edges of a ring in one sector.
static auto ringWidth(std::uint32_t n, std::uint32_t ring) -> std::uint32_t
{
    return ring < n ? ring : ring <= 2 * n ? n : 3 * n - ring;
}

auto evenSphereCounts(const LiberaProceduralModelDescriptor& d) -> MeshCounts
{
    const auto n = static_cast<std::uint64_t>(divisions(d));
    const auto half = d.shape == LIBERA_SHAPE_EVEN_HEMISPHERE;
    auto out = MeshCounts{};
    out.places = half ? kLbSectors * n * n + kLbSectors * n / 2 + 1 : 2 * kLbSectors * n * n + 2;
    out.vertices = out.places; // no place is there twice
    out.triangles = half ? 2 * kLbSectors * n * n : 4 * kLbSectors * n * n;
    out.edges = out.vertices + out.triangles - (half ? 1 : 2);
    out.boundary = half ? kLbSectors * n : 0;
    if (half && (d.flags & LIBERA_PROCEDURAL_CAPPED) != 0)
    {
        const auto round = kLbSectors * n;
        out.vertices += round + 2;
        out.triangles += round;
        out.edges += 2 * round + 1;
        out.boundary += round + 2;
        out.places += 1;
    }
    return out;
}

// Corner `sector` of the upper (row 1) or lower (row 2) five, the top (row 0) or the bottom (row 3).
static auto corner(std::uint32_t row, std::uint32_t sector) -> Vec3
{
    constexpr auto kLbHeight = .447213595f, kLbRadius = .894427191f; // 1 and 2, over the square root of 5
    if (row == 0 || row == 3) return {0, row == 0 ? 1.0f : -1.0f, 0};
    const auto angle = 2 * kLbPi / kLbSectors * (static_cast<float>(sector % kLbSectors) + (row == 2 ? .5f : 0.0f));
    return {kLbRadius * math::deterministic::cos(angle), row == 1 ? kLbHeight : -kLbHeight, kLbRadius * math::deterministic::sin(angle)};
}

// The place `share` of the way from a to b, along the great circle through both.
static auto between(Vec3 a, Vec3 b, float share) -> Vec3
{
    if (share <= 0) return a;
    if (share >= 1) return b;
    const auto x = b.x - a.x, y = b.y - a.y, z = b.z - a.z;
    const auto angle = 2 * math::deterministic::asin(std::min(1.0f, .5f * std::sqrt(x * x + y * y + z * z)));
    return normalized(a * math::deterministic::sin(angle * (1 - share)) + b * math::deterministic::sin(angle * share));
}

// A point of the unit ball. The points of an edge are equally far apart, and those of a ring between two edges too. So the longest
// distance to a neighbour is less than 1.24 times the shortest, however many points there are, and the middle ring lies on the equator.
static auto onBall(std::uint32_t n, std::uint32_t ring, std::uint32_t point) -> Vec3
{
    if (ring == 0 || ring >= 3 * n) return corner(ring == 0 ? 0 : 3, 0);
    const auto width = ringWidth(n, ring);
    const auto sector = point / width % kLbSectors, x = point % width;
    const auto part = [](std::uint32_t a, std::uint32_t b) { return static_cast<float>(a) / static_cast<float>(b); };
    auto out = Vec3{};
    if (ring <= n || ring >= 2 * n)
    {
        const auto row = ring <= n ? 1u : 2u, pole = ring <= n ? 0u : 3u;
        const auto side = [&](std::uint32_t at) { return between(corner(pole, 0), corner(row, at), part(width, n)); };
        out = between(side(sector), side(sector + 1), part(x, width));
    }
    else
    {
        const auto down = ring - n, up = n - down;
        const auto middle = between(corner(1, sector + 1), corner(2, sector), part(down, n));
        out = x <= up ? between(between(corner(1, sector), corner(2, sector), part(down, n)), middle, part(x, up))
            : between(middle, between(corner(1, sector + 1), corner(2, sector + 1), part(down, n)), part(x - up, down));
    }
    if (2 * ring == 3 * n) out.y = 0; // the equator, without the rounding
    return out;
}

// As Sphere and Hemisphere: one unit wide, and one unit high also when it is a half.
auto evenSpherePosition(const LiberaProceduralModelDescriptor& d, std::uint32_t code) -> Vec3
{
    const auto p = onBall(divisions(d), code / kLbRingStride, code % kLbRingStride);
    return {.5f * p.x, (d.shape == LIBERA_SHAPE_EVEN_HEMISPHERE ? 1.0f : .5f) * p.y, .5f * p.z};
}

// The picture seen from above, +X to the right and +Z up: the distance from its middle is the angle from the top. So a point needs
// no copy at a seam, and a particle on each point is one on each place. (Around the lower end of a whole ball the picture is wide.)
static auto ballUv(const LiberaProceduralModelDescriptor& d, Vec3 p) -> std::array<float, 2>
{
    const auto across = std::sqrt(p.x * p.x + p.z * p.z);
    if (across <= 0) return {.5f, p.y > 0 ? .5f : 0.0f};
    const auto angle = math::deterministic::atan2(across, p.y) / (d.shape == LIBERA_SHAPE_EVEN_HEMISPHERE ? kLbPi : 2 * kLbPi);
    return {.5f + angle * p.x / across, .5f + angle * p.z / across};
}

void buildEvenSphere(const LiberaProceduralModelDescriptor& d, const AddVertex& vertex, const AddTriangle& triangle)
{
    const auto n = divisions(d), last = rings(d);
    auto above = 0u, aboveWidth = 0u; // the first vertex of the ring above, and its edges in a sector
    for (auto ring = 0u; ring <= last; ++ring)
    {
        const auto width = ringWidth(n, ring);
        const auto points = std::max(1u, kLbSectors * width);
        auto first = 0u;
        for (auto point = 0u; point < points; ++point)
        {
            const auto code = ring * kLbRingStride + point;
            const auto uv = ballUv(d, onBall(n, ring, point));
            const auto index = vertex({uv[0], uv[1], code}, code, 0);
            if (point == 0) first = index;
        }
        const auto shift = ring <= n ? 1u : 0u; // a wider ring starts further left
        for (auto sector = 0u; ring != 0 && sector < kLbSectors; ++sector)
        {
            const auto up = [&](std::uint32_t x) { return above + (aboveWidth == 0 ? 0 : (sector * aboveWidth + x) % (kLbSectors * aboveWidth)); };
            const auto here = [&](std::uint32_t x) { return first + (width == 0 ? 0 : (sector * width + x) % points); };
            for (auto x = 0u; x < aboveWidth; ++x) triangle(up(x), up(x + 1), here(x + shift));
            for (auto x = 0u; x < width; ++x) triangle(up(x + 1 - shift), here(x + 1), here(x));
        }
        above = first;
        aboveWidth = width;
    }
    if (d.shape != LIBERA_SHAPE_EVEN_HEMISPHERE || (d.flags & LIBERA_PROCEDURAL_CAPPED) == 0) return;
    constexpr auto kLbCap = 0x10000000u, kLbCapSmoothing = 128u;
    const auto points = kLbSectors * n;
    const auto center = vertex({0, 0, kLbCap}, 1ull << 60, kLbCapSmoothing);
    auto ring = 0u;
    for (auto x = 0u; x <= points; ++x)
    {
        const auto code = last * kLbRingStride + x % points;
        const auto index = vertex({static_cast<float>(x) / static_cast<float>(points), 1, kLbCap | code}, code, kLbCapSmoothing);
        if (x == 0) ring = index;
    }
    for (auto x = 0u; x < points; ++x) triangle(center, ring + x, ring + x + 1);
}

}
