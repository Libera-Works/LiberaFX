// #489: metaballs that are boxes, capsules and rings (docs/design/metaball-shapes.md). The distances here are written a second time, in double, so that
// the shared text of the shader is measured against something else than itself.
#include "liberafx/engine/Renderer/LbMetaballMemory.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

#include "../../TestCheck.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <numeric>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
using namespace liberafx::metaball;
enum Kind { Ball, Box, Capsule, Ring };

// a about X, then b about Z; each axis as long as scale says.
Shape Turned(Kind kind, const float (&size)[3], float melt, double a = 0, double b = 0, const float (&scale)[3] = {1, 1, 1}) {
    const double sx = std::sin(a), cx = std::cos(a), sz = std::sin(b), cz = std::cos(b);
    const double axes[3][3] = {{cz, sz, 0}, {-sz * cx, cz * cx, sx}, {sz * sx, -cz * sx, cx}};
    Shape out;
    out.shape = static_cast<float>(kind);
    out.melt = melt;
    for (int k = 0; k < 3; ++k) {
        out.size[k] = size[k];
        out.xAxis[k] = static_cast<float>(axes[0][k]) * scale[0];
        out.yAxis[k] = static_cast<float>(axes[1][k]) * scale[1];
        out.zAxis[k] = static_cast<float>(axes[2][k]) * scale[2];
    }
    return out;
}

// The distance from p to the face of a shape at 0 whose whole box is size.
double Distance(const Shape& shape, const double (&size)[3], const double (&p)[3]) {
    double at[3];
    const float* axes[3] = {shape.xAxis, shape.yAxis, shape.zAxis};
    for (int k = 0; k < 3; ++k) {
        const double length = std::sqrt(double(axes[k][0]) * axes[k][0] + double(axes[k][1]) * axes[k][1] + double(axes[k][2]) * axes[k][2]);
        at[k] = (p[0] * axes[k][0] + p[1] * axes[k][1] + p[2] * axes[k][2]) / length;
    }
    if (shape.shape == Box) {
        double outside = 0, inside = -1e9;
        for (int k = 0; k < 3; ++k) {
            const double q = std::abs(at[k]) - size[k] / 2;
            outside += q > 0 ? q * q : 0;
            inside = std::max(inside, q);
        }
        return std::sqrt(outside) + std::min(inside, 0.0);
    }
    if (shape.shape == Capsule) {
        const double r = std::min(size[0], size[1]) / 2, half = size[1] / 2 - r, y = at[1] - std::clamp(at[1], -half, half);
        return std::sqrt(at[0] * at[0] + y * y + at[2] * at[2]) - r;
    }
    const double tube = std::min(size[1] / 2, size[0] / 6), line = std::hypot(at[0], at[2]) - (size[0] / 2 - tube);
    return std::hypot(line, at[1]) - tube;
}

// How many pieces a mesh has, and that it is closed: each edge belongs to two triangles that go along it in opposite directions.
std::size_t Pieces(const Mesh& mesh) {
    std::vector<std::size_t> of(mesh.vertices.size());
    std::iota(of.begin(), of.end(), std::size_t{0});
    const auto root = [&](std::size_t i) { while (of[i] != i) i = of[i] = of[of[i]]; return i; };
    std::set<std::pair<std::uint32_t, std::uint32_t>> edges;
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
        const auto next = i % 3 == 2 ? i - 2 : i + 1;
        LIBERAFX_CHECK(edges.insert({mesh.indices[i], mesh.indices[next]}).second);
        of[root(mesh.indices[i])] = root(mesh.indices[next]);
    }
    for (const auto& edge : edges) LIBERAFX_CHECK(edges.count({edge.second, edge.first}) == 1);
    std::size_t pieces = 0;
    for (std::size_t i = 0; i < of.size(); ++i) pieces += root(i) == i;
    return pieces;
}

bool Same(const Mesh& a, const Mesh& b) {
    return a.indices == b.indices && a.vertices.size() == b.vertices.size() &&
        (a.vertices.empty() || std::memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(Vertex)) == 0);
}

// A shape alone shows its own face: Size is what one sees, for every Iso Level, turned and scaled by its axes.
void TestTheFaceIsWhereSizeSays() {
    const struct { Kind kind; float size[3]; std::ptrdiff_t holes; } shapes[] = {
        {Box, {0.8f, 1.1f, 0.6f}, 0}, {Capsule, {0.5f, 1.2f, 9.0f}, 0}, {Capsule, {1.0f, 0.5f, 9.0f}, 0}, {Ring, {1.2f, 0.36f, 9.0f}, 1}, {Ring, {1.2f, 1.2f, 9.0f}, 1}};
    const float voxel = 0.04f;
    for (const auto& given : shapes)
        for (const float iso : {0.2f, 0.5f, 0.8f})
            for (const auto& turn : {std::pair{0.0, 0.0}, std::pair{0.87, 0.35}})
                for (const bool scaled : {false, true}) {
                    const float scale[3]{scaled ? 0.8f : 1.0f, scaled ? 1.2f : 1.0f, scaled ? 1.1f : 1.0f};
                    const auto shape = Turned(given.kind, given.size, 0.2f, turn.first, turn.second, scale);
                    const double size[3]{double(given.size[0]) * scale[0], double(given.size[1]) * scale[1], double(given.size[2]) * scale[2]};
                    const Sphere at{{0.3f, -0.2f, 0.1f}, 0.01f, 1.0f, {1, 1, 1, 1}}; // its radius is that of a ball only
                    const auto mesh = BuildMesh(&at, 1, {iso, voxel, 96}, {}, &shape);
                    LIBERAFX_CHECK(mesh.vertices.size() > 300 && Pieces(mesh) == 1);
                    // Euler: a closed surface has half as many vertices as triangles, and 2 more without a hole.
                    LIBERAFX_CHECK(static_cast<std::ptrdiff_t>(mesh.vertices.size()) - static_cast<std::ptrdiff_t>(mesh.indices.size() / 6) == 2 - 2 * given.holes);
                    double sum = 0;
                    for (const auto& v : mesh.vertices) {
                        double p[3], on[3];
                        for (int k = 0; k < 3; ++k) {
                            p[k] = double(v.position[k]) - at.position[k];
                            on[k] = p[k] + 0.05 * v.normal[k];
                        }
                        const double away = Distance(shape, size, p);
                        LIBERAFX_CHECK(std::abs(away) < 0.4 * voxel);
                        LIBERAFX_CHECK(Distance(shape, size, on) > away + 0.02); // the normal looks out
                        sum += std::abs(away);
                    }
                    LIBERAFX_CHECK(sum / static_cast<double>(mesh.vertices.size()) < 0.05 * voxel);
                }
}

// Two shapes with a gap between their faces are one body when they melt far enough, of every kind with every kind, and two when not.
void TestTheyMeltIntoEachOther() {
    const float cube[3]{0.6f, 0.6f, 0.6f}, ring[3]{0.9f, 0.3f, 0.9f};
    const auto made = [&](Kind kind, float melt) { return kind == Ring ? Turned(kind, ring, melt) : Turned(kind, cube, melt); };
    const auto half = [](Kind kind) { return kind == Ring ? 0.45f : 0.3f; }; // a ball of radius .3 / core has its face there
    const float ball = 0.3f / SurfaceCore(0.5f);
    for (const auto left : {Ball, Box, Capsule, Ring})
        for (const auto right : {Ball, Box, Capsule, Ring})
            for (const float gap : {0.06f, 0.6f}) {
                const Shape shapes[2]{made(left, 0.3f), made(right, 0.3f)};
                const Sphere at[2]{{{0, 0, 0}, ball, 1.0f, {1, 0, 0, 1}}, {{half(left) + gap + half(right), 0, 0}, ball, 1.0f, {0, 0, 1, 1}}};
                const auto mesh = BuildMesh(at, 2, {0.5f, 0.04f, 96}, {}, shapes);
                LIBERAFX_CHECK(Pieces(mesh) == (gap < 0.1f ? 1u : 2u));
                const auto mixed = std::count_if(mesh.vertices.begin(), mesh.vertices.end(), [](const Vertex& v) { return v.color[0] > 0.3f && v.color[2] > 0.3f; });
                LIBERAFX_CHECK((mixed > 0) == (gap < 0.1f)); // and the colours go over into each other there
            }
}

// A Sphere of a card with shapes is the ball of one without, to the last bit.
void TestABallIsTheBallOfToday() {
    std::mt19937 random(489);
    const auto pick = [&](float low, float high) { return low + (high - low) * static_cast<float>(random() % 65536u) / 65535.0f; };
    for (int round = 0; round < 20; ++round) {
        std::vector<Sphere> balls(1 + random() % 30);
        for (auto& ball : balls) {
            for (auto& p : ball.position) p = pick(-1.5f, 1.5f);
            ball.radius = pick(0.1f, 0.8f);
            ball.weight = pick(0.3f, 1.5f);
            for (auto& c : ball.color) c = pick(0, 1);
        }
        const std::vector<Shape> shapes(balls.size());
        const Settings settings{0.5f, 0.06f, 64};
        const auto today = BuildMesh(balls.data(), balls.size(), settings);
        LIBERAFX_CHECK(!today.vertices.empty() && Same(today, BuildMesh(balls.data(), balls.size(), settings, {}, shapes.data())));
    }
}

// A shape without a size or with a value that is no number is not there, and takes nothing from the others.
void TestWhatIsNoShape() {
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    const float cube[3]{0.5f, 0.5f, 0.5f};
    const Settings settings{0.5f, 0.05f, 64};
    const Sphere at[2]{{{0, 0, 0}, 0.3f, 1.0f, {1, 1, 1, 1}}, {{0.4f, 0, 0}, 0.3f, 1.0f, {1, 1, 1, 1}}};
    Shape shapes[2]{Turned(Box, cube, 0.2f), {}};
    const auto alone = BuildMesh(at, 1, settings, {}, shapes);
    LIBERAFX_CHECK(!alone.vertices.empty());
    const auto missing = [&](const Shape& shape) {
        shapes[1] = shape;
        LIBERAFX_CHECK(Same(alone, BuildMesh(at, 2, settings, {}, shapes)));
    };
    for (const auto kind : {Box, Capsule, Ring}) {
        for (const float bad : {nan, inf}) {
            auto shape = Turned(kind, cube, 0.2f);
            shape.size[1] = bad;
            missing(shape);
            shape = Turned(kind, cube, bad);
            missing(shape);
            shape = Turned(kind, cube, 0.2f);
            shape.yAxis[2] = bad;
            missing(shape);
        }
        missing(Turned(kind, {0, 0.5f, 0.5f}, 0.2f));
        missing(Turned(kind, {0.5f, 0, 0.5f}, 0.2f));
        missing(Turned(kind, {0.5f, -0.5f, 0.5f}, 0.2f));
        missing(Turned(kind, cube, 0.2f, 0, 0, {1, 0, 1}));
    }
    auto shape = Turned(Box, cube, 0.2f);
    shape.shape = nan;
    missing(shape);
    // A Melt Width of less than a cell is one cell: the surface is still there, and where it was.
    for (const float melt : {0.0f, -1.0f}) {
        const auto sharp = Turned(Box, cube, melt), cell = Turned(Box, cube, settings.voxelSize);
        LIBERAFX_CHECK(Same(BuildMesh(at, 1, settings, {}, &sharp), BuildMesh(at, 1, settings, {}, &cell)));
    }
}

void TestTheSameMeshWithAnyThreads() {
    std::mt19937 random(3);
    const auto pick = [&](float low, float high) { return low + (high - low) * static_cast<float>(random() % 65536u) / 65535.0f; };
    std::unique_ptr<liberafx::WorkerThreads> pool;
    LIBERAFX_CHECK(liberafx::WorkerThreads::create(3, pool) == liberafx::Result::Ok);
    std::vector<std::thread> own;
    for (std::uint32_t i = 0; i < 3; ++i) own.emplace_back([&pool, i] { pool->workerMain(i); });
    for (int round = 0; round < 10; ++round) {
        std::vector<Sphere> at(200);
        std::vector<Shape> shapes;
        for (auto& one : at) {
            for (auto& p : one.position) p = pick(-1.5f, 1.5f);
            shapes.push_back(Turned(static_cast<Kind>(random() % 4u), {pick(0.1f, 0.6f), pick(0.1f, 0.6f), pick(0.1f, 0.6f)}, pick(0, 0.2f), pick(0, 3), pick(0, 3)));
        }
        const Settings settings{0.5f, 0.05f, 64};
        const auto alone = BuildMesh(at.data(), at.size(), settings, {}, shapes.data());
        LIBERAFX_CHECK(!alone.indices.empty() && Same(alone, BuildMesh(at.data(), at.size(), settings, pool->threads(), shapes.data())));
    }
    pool->stop();
    for (auto& thread : own) thread.join();
}

// A surface is built again when only a shape has changed, and two with other shapes are not the same.
void TestTheMemoryKnowsTheShapes() {
    const Sphere at{{0, 0, 0}, 0.3f, 1.0f, {1, 1, 1, 1}};
    const float cube[3]{0.5f, 0.5f, 0.5f};
    auto shape = Turned(Box, cube, 0.2f);
    SurfaceMemory one, other;
    const auto ask = [&](SurfaceMemory& memory, const Shape* shapes) { return memory.mustBuild(&at, 1, {}, nullptr, 0, shapes); };
    LIBERAFX_CHECK(ask(one, &shape));
    one.built();
    LIBERAFX_CHECK(!ask(one, &shape) && one.shapes() && one.shapes()->shape == Box);
    LIBERAFX_CHECK(ask(other, &shape) && other.sameAs(one));
    shape.yAxis[0] = 0.01f;
    LIBERAFX_CHECK(ask(other, &shape) && !other.sameAs(one));
    LIBERAFX_CHECK(ask(other, nullptr) && !other.sameAs(one) && !other.shapes());
    LIBERAFX_CHECK(ask(one, &shape));
}

// A row has all of a shape or none of it, in one order. The CPU and the GPU read packages with this rule.
void TestTheRowOfAShape() {
    struct Output { std::string id; std::uint32_t offset, width; };
    const std::vector<Output> row{{"position", 0, 3}, {"radius", 3, 1}, {"weight", 4, 1}, {"color", 5, 4}, {"shape", 9, 1}, {"size", 10, 3}, {"melt", 13, 1},
        {"xAxis", 14, 3}, {"yAxis", 17, 3}, {"zAxis", 20, 3}};
    std::int32_t start = 7;
    const auto problem = [&](const std::vector<Output>& outputs) {
        return FindShape([&](const char* id, std::uint32_t& offset, std::uint32_t& width) {
            for (const auto& output : outputs)
                if (output.id == id) {
                    offset = output.offset;
                    width = output.width;
                    return true;
                }
            return false;
        }, start);
    };
    LIBERAFX_CHECK(!problem(row) && start == 9);
    LIBERAFX_CHECK(!problem({row.begin(), row.begin() + 4}) && start == -1);
    for (std::size_t i = 4; i < row.size(); ++i) {
        auto broken = row;
        broken.erase(broken.begin() + static_cast<std::ptrdiff_t>(i));
        LIBERAFX_CHECK(problem(broken));
        broken = row;
        broken[i].width += 1;
        LIBERAFX_CHECK(problem(broken));
        broken = row;
        broken[i].offset += 1;
        LIBERAFX_CHECK(problem(broken));
    }
    double values[14];
    for (int i = 0; i < 14; ++i) values[i] = i + 1;
    const auto shape = ShapeAt(values);
    float floats[14];
    std::memcpy(floats, &shape, sizeof shape);
    for (int i = 0; i < 14; ++i) LIBERAFX_CHECK(floats[i] == static_cast<float>(i + 1));
}
} // namespace

int main() {
    TestTheRowOfAShape();
    TestABallIsTheBallOfToday();
    TestTheFaceIsWhereSizeSays();
    TestTheyMeltIntoEachOther();
    TestWhatIsNoShape();
    TestTheMemoryKnowsTheShapes();
    TestTheSameMeshWithAnyThreads();
    std::printf("MetaballShapeTests passed.\n");
    return 0;
}
