// #651: triangles inside closed lines. The expected sides come from the turns of the lines round a place, worked out without the filler.
#include "Procedural/SurfaceFill.h"
#include "../CountingAllocator.h"
#include "../TestCheck.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <utility>

namespace surface_fill_tests {

using namespace liberafx::surface_fill;
using Line = std::vector<Point>;

struct Lines {
    std::vector<Point> points;
    std::vector<std::uint32_t> first{0};

    Lines(std::initializer_list<Line> lines) { for (const auto& line : lines) add(line); }
    void add(const Line& line)
    {
        points.insert(points.end(), line.begin(), line.end());
        first.push_back(static_cast<std::uint32_t>(points.size()));
    }
    auto count() const { return static_cast<std::uint32_t>(first.size() - 1); }
};

static std::uint64_t gHash = 14695981039346656037ull; // all results of this file, in order
static void hash(const void* data, std::size_t size)
{
    for (auto i = std::size_t{}; i < size; ++i) gHash = (gHash ^ static_cast<const unsigned char*>(data)[i]) * 1099511628211ull;
}

static auto cross(const Point& a, const Point& b, const Point& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

static auto turnsRound(const Lines& lines, const Point& p) -> int
{
    auto turns = 0;
    for (auto l = 0u; l < lines.count(); ++l)
        for (auto i = lines.first[l]; i < lines.first[l + 1]; ++i)
        {
            const auto &a = lines.points[i], &b = lines.points[i + 1 < lines.first[l + 1] ? i + 1 : lines.first[l]];
            if (a.y <= p.y && b.y > p.y && cross(a, b, p) > 0) ++turns;
            if (a.y > p.y && b.y <= p.y && cross(a, b, p) < 0) --turns;
        }
    return turns;
}

static auto distanceTo(const Lines& lines, const Point& p) -> double
{
    auto nearest = std::numeric_limits<double>::max();
    for (auto l = 0u; l < lines.count(); ++l)
        for (auto i = lines.first[l]; i < lines.first[l + 1]; ++i)
        {
            const auto &a = lines.points[i], &b = lines.points[i + 1 < lines.first[l + 1] ? i + 1 : lines.first[l]];
            const auto dx = b.x - a.x, dy = b.y - a.y, square = dx * dx + dy * dy;
            const auto t = square > 0 ? std::fmin(1, std::fmax(0, ((p.x - a.x) * dx + (p.y - a.y) * dy) / square)) : 0;
            const auto x = a.x + t * dx - p.x, y = a.y + t * dy - p.y;
            nearest = std::fmin(nearest, std::sqrt(x * x + y * y));
        }
    return nearest;
}

static auto near(double a, double b, double by = 1e-5) { return std::abs(a - b) < by; }

// Fills and checks what is true for every surface; returns its area.
static auto isInside(const Lines& lines, const Point& p, Holes holes)
{
    const auto turns = turnsRound(lines, p);
    return holes == Holes::EveryInnerLine ? turns % 2 != 0 : turns != 0;
}

static auto fill(Filler& filler, const Lines& lines, double spacing = 0, Holes holes = Holes::ByDirection) -> double
{
    LIBERAFX_CHECK(filler.fill(lines.points.data(), lines.first.data(), lines.count(), spacing, holes) == Outcome::Ok);
    const auto& vertices = filler.vertices();
    auto area = 0.0, size = 0.0;
    for (const auto& p : lines.points) for (const auto& q : {lines.points.front()}) size = std::fmax(size, std::fmax(std::abs(p.x - q.x), std::abs(p.y - q.y)));
    auto sides = std::map<std::pair<std::uint32_t, std::uint32_t>, int>{};
    auto used = std::vector<bool>(vertices.size());
    for (const auto& triangle : filler.triangles())
    {
        const auto &a = vertices[triangle.corners[0]].place, &b = vertices[triangle.corners[1]].place, &c = vertices[triangle.corners[2]].place;
        const auto twice = cross(a, b, c);
        LIBERAFX_CHECK(twice > -size * size * 1e-5);
        area += twice / 2;
        const auto middle = Point{(a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3};
        if (distanceTo(lines, middle) > size * 1e-5) LIBERAFX_CHECK(isInside(lines, middle, holes));
        for (auto i = 0; i < 3; ++i)
        {
            used[triangle.corners[i]] = true;
            LIBERAFX_CHECK(++sides[std::make_pair(triangle.corners[i], triangle.corners[(i + 1) % 3])] == 1); // two triangles never use an edge in one direction
        }
    }
    for (const auto isUsed : used) LIBERAFX_CHECK(isUsed);
    for (const auto& vertex : vertices)
    {
        if (vertex.source != kLbNoSource) LIBERAFX_CHECK(std::memcmp(&vertex.place, &lines.points[vertex.source], sizeof(Point)) == 0);
        LIBERAFX_CHECK(vertex.inner != 0 || distanceTo(lines, vertex.place) < size * 1e-5);
    }
    hash(vertices.data(), vertices.size() * sizeof(Vertex));
    hash(filler.triangles().data(), filler.triangles().size() * sizeof(Triangle));
    return area;
}

// A place is in a triangle exactly when the lines turn round it.
static void checkPlaces(const Filler& filler, const Lines& lines, double low, double high, int steps, Holes holes = Holes::ByDirection)
{
    for (auto row = 0; row < steps; ++row)
        for (auto column = 0; column < steps; ++column)
        {
            const auto p = Point{low + (high - low) * (column + .37) / steps, low + (high - low) * (row + .61) / steps};
            if (distanceTo(lines, p) < (high - low) * 1e-4) continue;
            auto inside = 0;
            for (const auto& t : filler.triangles())
            {
                const auto &a = filler.vertices()[t.corners[0]].place, &b = filler.vertices()[t.corners[1]].place, &c = filler.vertices()[t.corners[2]].place;
                inside += cross(a, b, p) >= 0 && cross(b, c, p) > 0 && cross(c, a, p) > 0 ? 1 : 0;
            }
            LIBERAFX_CHECK((inside != 0) == isInside(lines, p, holes));
            LIBERAFX_CHECK(inside <= 1);
        }
}

static auto box(double x, double y, double size, bool hole = false) -> Line
{
    if (hole) return {{x, y}, {x, y + size}, {x + size, y + size}, {x + size, y}};
    return {{x, y}, {x + size, y}, {x + size, y + size}, {x, y + size}};
}

// Points at whole parts of a square way, without a sine, which differs between compilers.
static auto ring(double x, double y, double radius, int points, bool hole = false) -> Line
{
    auto out = Line{};
    for (auto i = 0; i < points; ++i)
    {
        const auto t = 4.0 * (hole ? points - i : i) / points;
        const auto quarter = static_cast<int>(t) % 4;
        const auto u = t - static_cast<int>(t), c = 1 - u, length = std::sqrt(c * c + u * u);
        const double ways[4][2] = {{c, u}, {-u, c}, {-c, -u}, {u, -c}};
        out.push_back({x + radius * ways[quarter][0] / length, y + radius * ways[quarter][1] / length});
    }
    return out;
}

struct Random {
    std::uint32_t state;
    auto next() -> double { state = state * 1664525u + 1013904223u; return (state >> 8) / 16777216.0; }
};

static void holesAndIslands()
{
    auto filler = Filler{};
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 1)}), 1) && filler.triangles().size() == 2 && filler.vertices().size() == 4);
    const auto& corner = filler.triangles()[0].corners;
    LIBERAFX_CHECK(corner[0] == 0 && filler.crossings() == 0);
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 4), box(1, 1, 1, true)}), 15) && filler.triangles().size() == 8);
    // Two holes, as in a B; the lines in another order.
    LIBERAFX_CHECK(near(fill(filler, {box(1, 1, 1, true), box(0, 0, 8), box(4, 4, 2, true)}), 59));
    // An island in a hole.
    const auto island = Lines{box(0, 0, 8), box(1, 1, 6, true), box(3, 3, 1)};
    LIBERAFX_CHECK(near(fill(filler, island), 29));
    checkPlaces(filler, island, -1, 9, 40);
    // Parts that lie apart.
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 1), box(5, 0, 2), box(0, 9, 1)}), 6));
    // The whole turned the other way is the same surface.
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 4, true), box(1, 1, 1)}), 15));
    // A line inside that runs the same way is no hole.
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 4), box(1, 1, 1)}), 16));
}

static void everyInnerLine()
{
    auto filler = Filler{};
    const auto circles = Lines{ring(0, 0, 2, 64), ring(0, 0, 1, 64)};
    const auto solid = fill(filler, circles);
    LIBERAFX_CHECK(solid > 12 && filler.hiddenLines() == 1); // no hole, and somebody has to say so
    const auto pierced = fill(filler, circles, 0, Holes::EveryInnerLine);
    LIBERAFX_CHECK(near(pierced, solid * .75) && filler.hiddenLines() == 0);
    // The direction changes nothing.
    LIBERAFX_CHECK(near(fill(filler, {ring(0, 0, 2, 64), ring(0, 0, 1, 64, true)}), pierced) && filler.hiddenLines() == 0);
    LIBERAFX_CHECK(near(fill(filler, {ring(0, 0, 2, 64, true), ring(0, 0, 1, 64)}, 0, Holes::EveryInnerLine), pierced));
    // An island in the hole, and two boxes that overlap.
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 8), box(1, 1, 6), box(3, 3, 1)}, 0, Holes::EveryInnerLine), 29));
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 8), box(1, 1, 6), box(3, 3, 1)}), 64) && filler.hiddenLines() == 2);
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 2), box(1, 1, 2)}, 0, Holes::EveryInnerLine), 6));
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 2), box(1, 1, 2)}), 7) && filler.hiddenLines() == 0);
    LIBERAFX_CHECK(fill(filler, {box(0, 0, 2), box(0, 0, 2)}, 0, Holes::EveryInnerLine) == 0 && filler.hiddenLines() == 0);
}

static void crossingAndTouching()
{
    auto filler = Filler{};
    // The bar of a letter over its stem: one surface.
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 2), box(1, 1, 2)}), 7) && filler.crossings() == 2);
    // One drawn against the other: what both cover is empty.
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 2), box(1, 1, 2, true)}), 6));
    // A line that crosses itself: an eight and a star with five points.
    LIBERAFX_CHECK(near(fill(filler, {{{0, 0}, {2, 2}, {2, 0}, {0, 2}}}), 2) && filler.vertices().size() == 5);
    const auto star = Lines{{{0, 10}, {6, -8}, {-9.5, 3}, {9.5, 3}, {-6, -8}}};
    (void)fill(filler, star);
    LIBERAFX_CHECK(filler.crossings() == 5);
    checkPlaces(filler, star, -11, 11, 40);
    // A hole that touches the outline in a point, along an edge, and with a corner on an edge.
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 4), {{0, 2}, {2, 3}, {2, 1}}}), 14));
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 4), box(0, 1, 2, true)}), 12));
    // Two boxes side by side: the edge between them is gone. Two that share a corner.
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 2), box(2, 1, 2)}), 8));
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 2), box(2, 2, 2)}), 8) && filler.vertices().size() == 7);
    // The same line twice, and once against itself.
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 2), box(0, 0, 2)}), 4) && filler.triangles().size() == 2);
    LIBERAFX_CHECK(fill(filler, {box(0, 0, 2), box(0, 0, 2, true)}) == 0 && filler.triangles().empty() && filler.vertices().empty());
}

static void pointsOnOneLineAndTinyEdges()
{
    auto filler = Filler{};
    LIBERAFX_CHECK(near(fill(filler, {{{0, 0}, {1, 0}, {2, 0}, {3, 0}, {3, 3}, {2, 3}, {1, 3}, {0, 3}}}), 9) && filler.vertices().size() == 8);
    LIBERAFX_CHECK(fill(filler, {{{0, 0}, {1, 1}, {3, 3}, {2, 2}}}) == 0);
    LIBERAFX_CHECK(fill(filler, {{{1, 1}, {1, 1}, {1, 1}}, {{1, 1}}, {}}) == 0);
    LIBERAFX_CHECK(fill(filler, {{{0, 0}, {1, 1}}}) == 0);
    LIBERAFX_CHECK(filler.fill(nullptr, nullptr, 0) == Outcome::Ok && filler.triangles().empty());
    // A spike without width, and edges far below a step of the grid.
    LIBERAFX_CHECK(near(fill(filler, {{{0, 0}, {2, 0}, {5, 0}, {2, 0}, {2, 2}, {0, 2}}}), 4));
    LIBERAFX_CHECK(near(fill(filler, {{{0, 0}, {1e-12, 0}, {1, 0}, {1, 1e-9}, {1, 1}, {1 - 1e-10, 1}, {0, 1}}}), 1) && filler.vertices().size() == 4);
    // A slit thinner than a step closes; one of ten steps stays.
    const auto slit = [](double width) { return Lines{box(0, 0, 1), {{.5, .2}, {.5, .8}, {.5 + width, .8}, {.5 + width, .2}}}; };
    LIBERAFX_CHECK(near(fill(filler, slit(1e-8)), 1, 1e-7));
    LIBERAFX_CHECK(near(fill(filler, slit(1e-5)), 1 - .6e-5, 1e-6) && filler.vertices().size() == 8);
    // Far from the origin, very small and very large.
    LIBERAFX_CHECK(near(fill(filler, {box(1e6, -1e6, 1)}), 1, 1e-4));
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 1e-6)}) * 1e12, 1));
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 1e6)}) * 1e-12, 1));
}

static void tangles()
{
    auto filler = Filler{};
    for (auto seed = 1u; seed <= 300; ++seed)
    {
        auto random = Random{seed * 7919u};
        auto lines = Lines{};
        const auto onGrid = seed % 3 == 0; // whole numbers: many points on lines, many edges on each other
        for (auto l = 0u; l <= seed % 4; ++l)
        {
            auto line = Line{};
            for (auto i = 0u; i < 3 + seed % 23; ++i)
            {
                const auto x = random.next() * 10, y = random.next() * 10;
                line.push_back(onGrid ? Point{std::floor(x), std::floor(y)} : Point{x, y});
            }
            lines.add(line);
        }
        (void)fill(filler, lines);
        checkPlaces(filler, lines, 0, 10, 24);
        (void)fill(filler, lines, 0, Holes::EveryInnerLine);
        checkPlaces(filler, lines, 0, 10, 24, Holes::EveryInnerLine);
    }
}

static void innerPoints()
{
    auto filler = Filler{};
    const auto lines = Lines{ring(0, 0, 1, 96), ring(.2, 0, .5, 48, true)};
    const auto plain = fill(filler, lines);
    const auto plainCount = filler.vertices().size();
    LIBERAFX_CHECK(plainCount == 144);
    LIBERAFX_CHECK(near(fill(filler, lines, .1), plain));
    auto inner = 0;
    for (const auto& vertex : filler.vertices())
    {
        if (vertex.inner == 0) continue;
        ++inner;
        LIBERAFX_CHECK(vertex.source == kLbNoSource && turnsRound(lines, vertex.place) != 0 && distanceTo(lines, vertex.place) > .04);
        for (const auto& other : filler.vertices())
            if (&other != &vertex) LIBERAFX_CHECK(std::abs(other.place.x - vertex.place.x) + std::abs(other.place.y - vertex.place.y) > .0599);
    }
    // A surface of 2.35 with one point for .1 * .0866, less the strip beside the edge.
    LIBERAFX_CHECK(inner > 140 && inner < 271);
    for (const auto& t : filler.triangles())
        for (auto i = 0; i < 3; ++i)
        {
            const auto &a = filler.vertices()[t.corners[i]].place, &b = filler.vertices()[t.corners[(i + 1) % 3]].place;
            LIBERAFX_CHECK(std::hypot(a.x - b.x, a.y - b.y) < .21);
        }
    LIBERAFX_CHECK(filler.fill(lines.points.data(), lines.first.data(), lines.count(), 1e-5) == Outcome::TooMany);
}

static void refusals()
{
    auto filler = Filler{};
    auto lines = Lines{box(0, 0, 1)};
    lines.points[2].x = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(filler.fill(lines.points.data(), lines.first.data(), 1) == Outcome::NotFinite);
    lines.points[2].x = std::numeric_limits<double>::infinity();
    LIBERAFX_CHECK(filler.fill(lines.points.data(), lines.first.data(), 1) == Outcome::NotFinite);
    const auto many = Lines{ring(0, 0, 1, kLbMaxPoints + 1)};
    LIBERAFX_CHECK(filler.fill(many.points.data(), many.first.data(), 1) == Outcome::TooMany && filler.vertices().empty());
    LIBERAFX_CHECK(near(fill(filler, {box(0, 0, 1)}), 1)); // and goes on
}

static void memory()
{
    using liberafx::counting_allocator::gAllocations;
    auto filler = Filler{};
    const auto lines = Lines{ring(0, 0, 1, 500), ring(.9, 0, .5, 300), ring(0, 0, .3, 200, true)};
    const auto run = [&] { LIBERAFX_CHECK(filler.fill(lines.points.data(), lines.first.data(), lines.count(), .05) == Outcome::Ok); };
    run();
    const auto before = gAllocations.load();
    run();
    LIBERAFX_CHECK(gAllocations.load() == before);
    auto fresh = Filler{};
    liberafx::counting_allocator::gFailIn = 5;
    LIBERAFX_CHECK(fresh.fill(lines.points.data(), lines.first.data(), lines.count()) == Outcome::NoMemory && fresh.triangles().empty());
    liberafx::counting_allocator::gFailIn = 0;
    (void)fill(fresh, lines);
}

static auto run() -> int
{
    holesAndIslands();
    everyInnerLine();
    crossingAndTouching();
    pointsOnOneLineAndTinyEdges();
    tangles();
    innerPoints();
    refusals();
    memory();
    std::printf("surface fill: %016llx\n", static_cast<unsigned long long>(gHash));
    return 0;
}
}

int main() { return surface_fill_tests::run(); }
