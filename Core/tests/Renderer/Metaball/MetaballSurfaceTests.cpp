// #499: the mesher of bricks and shared vertices gives the surface of the plain way: the field summed at every point of
// the grid, and every cell looked at.
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

#include "../../TestCheck.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <set>
#include <thread>
#include <utility>
#include <vector>

namespace {
using namespace liberafx::metaball;

constexpr int kCorner[8][3] = {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}, {0, 1, 0}, {1, 1, 0}, {1, 1, 1}, {0, 1, 1}};
constexpr int kEdge[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};

// Triangle corners in their order, each with a vertex of its own.
std::vector<Vertex> PlainSurface(const std::vector<Sphere>& balls, const Settings& settings) {
    const int most = std::clamp(settings.maxGridResolution, 8, 96);
    float low[3], high[3], voxel = settings.voxelSize;
    for (int a = 0; a < 3; ++a) {
        low[a] = 1.0e30f;
        high[a] = -1.0e30f;
        for (const auto& ball : balls) {
            low[a] = std::min(low[a], ball.position[a] - ball.radius);
            high[a] = std::max(high[a], ball.position[a] + ball.radius);
        }
        low[a] -= voxel;
        high[a] += voxel;
        voxel = std::max(voxel, (high[a] - low[a]) / static_cast<float>(most - 1));
    }
    int size[3];
    for (int a = 0; a < 3; ++a) size[a] = std::clamp(static_cast<int>(std::ceil((high[a] - low[a]) / voxel)) + 1, 2, most);
    const auto at = [&](int x, int y, int z) { return static_cast<std::size_t>(x + size[0] * (y + size[1] * z)); };
    struct Point { float field = 0.0f, color[4]{}; };
    std::vector<Point> points(at(0, 0, size[2]));
    for (const auto& ball : balls) {
        const float inverse = 1.0f / (ball.radius * ball.radius);
        for (int z = 0; z < size[2]; ++z)
            for (int y = 0; y < size[1]; ++y)
                for (int x = 0; x < size[0]; ++x) {
                    const float dx = low[0] + static_cast<float>(x) * voxel - ball.position[0];
                    const float dy = low[1] + static_cast<float>(y) * voxel - ball.position[1];
                    const float dz = low[2] + static_cast<float>(z) * voxel - ball.position[2];
                    const float q = 1.0f - (dx * dx + dy * dy + dz * dz) * inverse;
                    if (q <= 0.0f) continue;
                    auto& point = points[at(x, y, z)];
                    const float f = ball.weight * q * q * q;
                    point.field += f;
                    for (int c = 0; c < 4; ++c) point.color[c] += f * ball.color[c];
                }
    }
    const auto field = [&](int x, int y, int z) {
        return points[at(std::clamp(x, 0, size[0] - 1), std::clamp(y, 0, size[1] - 1), std::clamp(z, 0, size[2] - 1))].field;
    };
    const auto slope = [&](const int (&p)[3], float (&out)[3]) {
        out[0] = field(p[0] - 1, p[1], p[2]) - field(p[0] + 1, p[1], p[2]);
        out[1] = field(p[0], p[1] - 1, p[2]) - field(p[0], p[1] + 1, p[2]);
        out[2] = field(p[0], p[1], p[2] - 1) - field(p[0], p[1], p[2] + 1);
        const float length = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
        for (int k = 0; k < 3; ++k) out[k] = length > 1.0e-6f ? out[k] / length : k == 1 ? 1.0f : 0.0f;
    };
    std::vector<Vertex> corners;
    for (int z = 0; z + 1 < size[2]; ++z)
        for (int y = 0; y + 1 < size[1]; ++y)
            for (int x = 0; x + 1 < size[0]; ++x) {
                int cube = 0;
                for (int c = 0; c < 8; ++c)
                    if (field(x + kCorner[c][0], y + kCorner[c][1], z + kCorner[c][2]) >= settings.isoLevel) cube |= 1 << c;
                for (const int* edge = TriTable() + cube * 16; *edge != -1; ++edge) {
                    int ends[2][3];
                    const int cell[3]{x, y, z};
                    for (int k = 0; k < 2; ++k)
                        for (int a = 0; a < 3; ++a) ends[k][a] = cell[a] + kCorner[kEdge[*edge][k]][a];
                    const auto& a = points[at(ends[0][0], ends[0][1], ends[0][2])];
                    const auto& b = points[at(ends[1][0], ends[1][1], ends[1][2])];
                    const float t = std::abs(b.field - a.field) > 1.0e-6f
                        ? std::clamp((settings.isoLevel - a.field) / (b.field - a.field), 0.0f, 1.0f) : 0.5f;
                    float na[3], nb[3];
                    slope(ends[0], na);
                    slope(ends[1], nb);
                    Vertex v;
                    float length = 0.0f;
                    for (int k = 0; k < 3; ++k) {
                        v.position[k] = low[k] + (static_cast<float>(ends[0][k]) + t * static_cast<float>(ends[1][k] - ends[0][k])) * voxel;
                        v.normal[k] = na[k] + t * (nb[k] - na[k]);
                        length += v.normal[k] * v.normal[k];
                    }
                    length = std::sqrt(length);
                    for (int k = 0; k < 3; ++k) v.normal[k] = length > 1.0e-6f ? v.normal[k] / length : k == 1 ? 1.0f : 0.0f;
                    for (int c = 0; c < 4; ++c) {
                        const float ca = a.field > 1.0e-6f ? a.color[c] / a.field : b.color[c] / b.field;
                        const float cb = b.field > 1.0e-6f ? b.color[c] / b.field : ca;
                        v.color[c] = std::clamp(ca + t * (cb - ca), 0.0f, 1.0f);
                    }
                    corners.push_back(v);
                }
            }
    return corners;
}

void TestTheSurfaceOfThePlainWay() {
    std::mt19937 random(499);
    const auto pick = [&](float low, float high) { return low + (high - low) * static_cast<float>(random() % 65536u) / 65535.0f; };
    std::size_t triangles = 0;
    for (int round = 0; round < 60; ++round) {
        std::vector<Sphere> balls(1 + random() % 40);
        const float span = pick(0.2f, 5.0f);
        for (auto& ball : balls) {
            for (auto& p : ball.position) p = pick(-span, span);
            ball.radius = pick(0.05f, 0.9f);
            ball.weight = pick(0.2f, 2.0f);
            for (auto& c : ball.color) c = pick(0.0f, 1.0f);
        }
        const Settings settings{pick(0.05f, 1.2f), pick(0.03f, 0.15f), round % 10 == 0 ? 96 : static_cast<std::int32_t>(8 + random() % 50)};
        const auto plain = PlainSurface(balls, settings);
        const auto mesh = BuildMesh(balls.data(), balls.size(), settings);
        LIBERAFX_CHECK(mesh.indices.size() == plain.size());
        triangles += plain.size() / 3;
        std::set<std::uint32_t> used;
        for (std::size_t i = 0; i < plain.size(); ++i) {
            LIBERAFX_CHECK(mesh.indices[i] < mesh.vertices.size());
            used.insert(mesh.indices[i]);
            const auto& v = mesh.vertices[mesh.indices[i]];
            for (int k = 0; k < 3; ++k) {
                LIBERAFX_CHECK(std::abs(v.position[k] - plain[i].position[k]) < 2.0e-6f);
                LIBERAFX_CHECK(std::abs(v.normal[k] - plain[i].normal[k]) < 1.0e-4f);
            }
            for (int c = 0; c < 4; ++c) LIBERAFX_CHECK(std::abs(v.color[c] - plain[i].color[c]) < 1.0e-4f);
        }
        LIBERAFX_CHECK(used.size() == mesh.vertices.size()); // no vertex that nothing draws
    }
    LIBERAFX_CHECK(triangles > 10000);
}

// Each edge of a closed surface belongs to two triangles that go along it in opposite directions: no crack, no fold.
void TestNeighboursShareTheirVertices() {
    const Sphere balls[2]{{{-0.2f, 0.0f, 0.0f}, 0.5f, 1.0f, {1.0f, 0.0f, 0.0f, 1.0f}}, {{0.2f, 0.1f, 0.0f}, 0.5f, 1.0f, {0.0f, 0.0f, 1.0f, 1.0f}}};
    const auto mesh = BuildMesh(balls, 2, Settings{0.5f, 0.04f, 96});
    LIBERAFX_CHECK(!mesh.indices.empty());
    std::set<std::pair<std::uint32_t, std::uint32_t>> edges;
    for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
        const auto next = i % 3 == 2 ? i - 2 : i + 1;
        LIBERAFX_CHECK(edges.insert({mesh.indices[i], mesh.indices[next]}).second);
    }
    for (const auto& edge : edges) LIBERAFX_CHECK(edges.count({edge.second, edge.first}) == 1);
    LIBERAFX_CHECK(mesh.vertices.size() == mesh.indices.size() / 6 + 2); // one closed ball-like surface (Euler)
}

// The threads of the game change the time, not one bit of the mesh.
void TestTheSameMeshWithAnyThreads() {
    std::mt19937 random(7);
    const auto pick = [&](float low, float high) { return low + (high - low) * static_cast<float>(random() % 65536u) / 65535.0f; };
    for (const std::uint32_t workers : {1u, 3u, 7u}) {
        std::unique_ptr<liberafx::WorkerThreads> pool;
        LIBERAFX_CHECK(liberafx::WorkerThreads::create(workers, pool) == liberafx::Result::Ok);
        std::vector<std::thread> own;
        for (std::uint32_t i = 0; i < workers; ++i) own.emplace_back([&pool, i] { pool->workerMain(i); });
        for (int round = 0; round < 25; ++round) {
            std::vector<Sphere> balls(static_cast<std::size_t>(round == 0 ? 2 : 300));
            for (auto& ball : balls) {
                for (auto& p : ball.position) p = pick(-1.5f, 1.5f);
                ball.radius = pick(0.1f, 0.4f);
                for (auto& c : ball.color) c = pick(0.0f, 1.0f);
            }
            const Settings settings{0.5f, 0.05f, 64};
            const auto alone = BuildMesh(balls.data(), balls.size(), settings);
            const auto together = BuildMesh(balls.data(), balls.size(), settings, pool->threads());
            LIBERAFX_CHECK(!alone.indices.empty() && alone.indices == together.indices);
            LIBERAFX_CHECK(alone.vertices.size() == together.vertices.size());
            LIBERAFX_CHECK(std::memcmp(alone.vertices.data(), together.vertices.data(), alone.vertices.size() * sizeof(Vertex)) == 0);
        }
        pool->stop();
        for (auto& thread : own) thread.join();
    }
}

} // namespace

int main() {
    TestTheSameMeshWithAnyThreads();
    TestTheSurfaceOfThePlainWay();
    TestNeighboursShareTheirVertices();
    std::printf("MetaballSurfaceTests passed.\n");
    return 0;
}
