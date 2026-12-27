// #574: what the engines share for the strips of a CPU ribbon (LbRibbonStrip.h): the camera in the ribbon's space, whether a strip is
// built and for how many groups of views, its finished vertices, and the value of a material input.
#include "liberafx/engine/Renderer/LbRibbonStrip.h"
#include "../../TestCheck.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <new>
#include <vector>

namespace {
std::atomic<int> allocations{};
}
void* operator new(std::size_t size)
{
    ++allocations;
    if (auto* memory = std::malloc(size ? size : 1)) return memory;
    throw std::bad_alloc();
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

using namespace liberafx;
using namespace liberafx::ribbon_adapter;

namespace {

constexpr auto nan = std::numeric_limits<double>::quiet_NaN();

auto near(double a, double b, double by = 1e-6) -> bool { return std::abs(a - b) <= by; }

auto perspective() -> HostCamera
{
    auto camera = HostCamera{};
    camera.present = true;
    camera.forward[2] = 1;
    for (auto lane = 0; lane < 4; ++lane) camera.projection[lane] = kLbDefaultRenderProjection[lane];
    return camera;
}

void cameras()
{
    const auto basis = CoordinateBasis{};
    auto out = Camera{};
    // Turned a quarter about Y, scaled 2, 3 and 4, and mirrored; far from zero, where a float has steps of 0.5.
    auto space = HostSpace{};
    const double axes[3][3] = {{0, 0, -2}, {0, 3, 0}, {-4, 0, 0}};
    for (auto row = 0; row < 3; ++row)
        for (auto lane = 0; lane < 3; ++lane) space.axes[row][lane] = axes[row][lane];
    space.origin[0] = 8e6;
    space.origin[1] = -8e6;
    auto camera = perspective();
    const double local[3] = {1.25, -2.5, 0.125}, look[3] = {1, 2, -0.5};
    camera.forward[2] = 0;
    for (auto lane = 0; lane < 3; ++lane)
    {
        camera.position[lane] = space.origin[lane];
        for (auto axis = 0; axis < 3; ++axis)
        {
            camera.position[lane] += local[axis] * axes[axis][lane];
            camera.forward[lane] += look[axis] * axes[axis][lane];
        }
    }
    LIBERAFX_CHECK(cameraFromHost(camera, space, basis, true, out) == CameraError::None);
    const auto length = std::sqrt(look[0] * look[0] + look[1] * look[1] + look[2] * look[2]);
    for (auto lane = 0; lane < 3; ++lane)
    {
        LIBERAFX_CHECK(near(out.position[lane], local[lane]));
        LIBERAFX_CHECK(near(out.back[lane], -look[lane] / length));
    }
    LIBERAFX_CHECK(Geometry::valid(out));

    // No camera: the default one, whatever the rest holds.
    auto absent = HostCamera{};
    absent.position[0] = nan;
    LIBERAFX_CHECK(cameraFromHost(absent, space, basis, true, out) == CameraError::None);
    LIBERAFX_CHECK(out.position[0] == 0 && out.back[0] == 0 && out.back[2] == 1 && out.projection[1] == kLbDefaultRenderProjection[1]);

    // A space without volume: refused where the ribbon faces the camera, else the default place with the camera's projection.
    auto flat = space;
    for (auto& lane : flat.axes[1]) lane = 0;
    LIBERAFX_CHECK(cameraFromHost(camera, flat, basis, true, out) == CameraError::Singular);
    LIBERAFX_CHECK(cameraFromHost(camera, flat, basis, false, out) == CameraError::None);
    LIBERAFX_CHECK(out.position[0] == 0 && out.back[2] == 1);
    flat.axes[1][1] = nan;
    LIBERAFX_CHECK(cameraFromHost(camera, flat, basis, true, out) == CameraError::Singular);

    // A camera without a direction keeps +Z; one that is not a number is refused, as is a projection of no use.
    auto blind = perspective();
    blind.forward[2] = 0;
    LIBERAFX_CHECK(cameraFromHost(blind, {}, basis, true, out) == CameraError::None && out.back[2] == 1);
    blind.forward[1] = nan;
    LIBERAFX_CHECK(cameraFromHost(blind, {}, basis, false, out) == CameraError::NotFinite);
    auto lens = perspective();
    lens.projection[1] = nan;
    LIBERAFX_CHECK(cameraFromHost(lens, {}, basis, false, out) == CameraError::Projection);
    for (const auto error : {CameraError::Singular, CameraError::NotFinite, CameraError::Projection})
        LIBERAFX_CHECK(cameraErrorText(error)[0] != 0);
}

void builds()
{
    auto facing = Definition{}, fixed = Definition{};
    facing.options.facing = 1;
    LIBERAFX_CHECK(stripBuild(fixed, {}) == StripBuild::Build && stripBuild(facing, {}) == StripBuild::Build);
    LIBERAFX_CHECK(stripBuild(facing, {false, true, true}) == StripBuild::KeepLast);
    LIBERAFX_CHECK(stripBuild(fixed, {false, false, true}) == StripBuild::KeepLast);
    LIBERAFX_CHECK(stripBuild(fixed, {false, false, false}) == StripBuild::Build);
    // Nothing is stronger than the last strip: a ribbon without a camera must not show an old one.
    LIBERAFX_CHECK(stripBuild(facing, {false, false, true}) == StripBuild::Nothing);
    LIBERAFX_CHECK(stripBuild(fixed, {true, true, true}) == StripBuild::Nothing);

    const auto is = [](StripGroups groups, std::uint32_t count, bool perView) { return groups.count == count && groups.perView == perView; };
    LIBERAFX_CHECK(is(stripGroups(StripBuild::Build, 0, false, 3), 1, false));
    LIBERAFX_CHECK(is(stripGroups(StripBuild::Build, 1, true, 3), 3, false));
    LIBERAFX_CHECK(is(stripGroups(StripBuild::Build, 1, true, 0), 1, false));
    LIBERAFX_CHECK(is(stripGroups(StripBuild::Build, 4, true, 3), 4, true));
    LIBERAFX_CHECK(is(stripGroups(StripBuild::KeepLast, 4, true, 3), 1, false));
    LIBERAFX_CHECK(is(stripGroups(StripBuild::Nothing, 4, true, 3), 1, false));
}

void vertices()
{
    auto mesh = Geometry::Mesh{};
    auto add = [&mesh](float x, float y, float z, float nx, float ny, float nz, float red) {
        auto vertex = LiberaSpriteVertex{};
        vertex.x = x;
        vertex.y = y;
        vertex.z = z;
        vertex.u = x * 0.5f;
        vertex.v = 0.25f;
        vertex.r = red;
        vertex.g = -1;
        vertex.b = 0.5f;
        vertex.a = 1;
        mesh.vertices.push_back(vertex);
        mesh.normals.insert(mesh.normals.end(), {nx, ny, nz});
    };
    add(-1, 0, 5, 0, 1, 0, 3); // left, right
    add(1, 0, 5, 0, 1, 0, 3);
    add(2, 4, 0, 0, 0, 0, 1); // no normal
    add(2, 6, 0, 0, 0, 0, 1);
    add(3, 3, 3, 0, 0, 1, 1); // no width, normal along Z and along X
    add(3, 3, 3, 0, 0, 1, 1);
    add(3, 3, -3, 1, 0, 0, 1);
    add(3, 3, -3, 1, 0, 0, 1);
    mesh.counts.vertices = static_cast<std::uint32_t>(mesh.vertices.size());
    auto read = std::vector<StripVertex>(mesh.vertices.size());
    auto box = StripBox{};
    const auto write = [&read](std::uint32_t index, const StripVertex& vertex) { read[index] = vertex; };
    const auto before = allocations.load();
    LIBERAFX_CHECK(readStrip(stripOf(mesh), 7, box, write) == StripError::None);
    LIBERAFX_CHECK(allocations.load() == before);
    LIBERAFX_CHECK(box.minimum[0] == -1 && box.minimum[1] == 0 && box.minimum[2] == -3);
    LIBERAFX_CHECK(box.maximum[0] == 3 && box.maximum[1] == 6 && box.maximum[2] == 5);
    for (auto index = std::size_t{}; index < read.size(); ++index)
    {
        const auto& vertex = read[index];
        const auto dot = [](const float (&a)[3], const float (&b)[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        LIBERAFX_CHECK(near(dot(vertex.normal, vertex.normal), 1) && near(dot(vertex.tangent, vertex.tangent), 1));
        LIBERAFX_CHECK(near(dot(vertex.normal, vertex.tangent), 0));
        LIBERAFX_CHECK(vertex.position[0] == mesh.vertices[index].x && vertex.uv[0] == mesh.vertices[index].u);
        LIBERAFX_CHECK(vertex.color[1] == -1 && vertex.clamped[1] == 0 && vertex.clamped[2] == 0.5f);
        LIBERAFX_CHECK(vertex.segment[0] == 0 && vertex.segment[1] == 0); // no values: no row, whatever the first one is
    }
    LIBERAFX_CHECK(read[0].color[0] == 3 && read[0].clamped[0] == 1);
    LIBERAFX_CHECK(read[0].tangent[2] == -1 && read[1].tangent[2] == -1); // Y x X
    LIBERAFX_CHECK(read[2].normal[2] == 1 && read[2].tangent[0] == -1);   // Z x Y
    LIBERAFX_CHECK(read[4].tangent[0] == 1 && read[6].tangent[2] == 1);

    for (auto index = 0u; index < mesh.counts.vertices; ++index)
        mesh.material.rows.insert(mesh.material.rows.end(), {static_cast<float>(index / 4), index % 4 < 2 ? 0.0f : 1.0f});
    LIBERAFX_CHECK(readStrip(stripOf(mesh), 7, box, write) == StripError::None);
    LIBERAFX_CHECK(read[3].segment[0] == 7 && read[3].segment[1] == 1 && read[5].segment[0] == 8 && read[5].segment[1] == 0);

    mesh.vertices[5].g = std::numeric_limits<float>::infinity();
    LIBERAFX_CHECK(readStrip(stripOf(mesh), 0, box, write) == StripError::Colors);
    mesh.normals.pop_back();
    LIBERAFX_CHECK(readStrip(stripOf(mesh), 0, box, write) == StripError::Normals);
    mesh.counts = {};
    LIBERAFX_CHECK(readStrip(stripOf(mesh), 0, box, write) == StripError::None && box.maximum[1] == 0);
}

// An engine that draws without normals gets the same vertices without frames.
void unframed()
{
    const LiberaSpriteVertex vertices[2] = {{1, 2, 3, 0, 0, 1, 1, 1, 1}, {1, 5, 3, 0, 1, 1, 1, 1, 1}};
    auto strip = Strip{};
    strip.vertices = vertices;
    strip.counts.vertices = 2;
    auto box = StripBox{};
    auto seen = 0u;
    LIBERAFX_CHECK(readStrip(strip, 0, box, [&](std::uint32_t, const StripVertex& vertex) {
        seen += vertex.normal[2] == 1 && vertex.tangent[0] == 1 && vertex.tangent[1] == 0 && vertex.position[0] == 1 ? 1 : 0;
    }) == StripError::None);
    LIBERAFX_CHECK(seen == 2 && box.minimum[1] == 2 && box.maximum[1] == 5);
}

void valueRows()
{
    auto rows = ribbon_adapter::MaterialRows{};
    LIBERAFX_CHECK(ribbon_adapter::valueRowTexels(rows) == 6);
    rows.extraCount = 5;
    rows.values.resize(2);
    rows.values[1].standard[2] = 7;
    for (auto index = 0; index < 10; ++index) rows.extra.push_back(static_cast<float>(index));
    LIBERAFX_CHECK(ribbon_adapter::valueRowTexels(rows) == 8);
    auto table = std::vector<float>(2 * 8 * 4, -1.0f);
    ribbon_adapter::packValueRows(rows, table.data());
    LIBERAFX_CHECK(table[24] == 0 && table[28] == 4 && table[29] == 0 && table[31] == 0);
    LIBERAFX_CHECK(table[32 + 2] == 7 && table[32 + 24] == 5 && table[32 + 28] == 9 && table[32 + 31] == 0);
}

void inputs()
{
    const std::uint8_t source[16] = {1};
    auto given = std::uint8_t{4};
    double values[4] = {1, 2, 3, 4};
    auto answer = LiberaResult{LIBERA_OK};
    const auto read = [&](const std::uint8_t*, double* out, std::uint8_t& width) {
        std::copy_n(values, 4, out);
        width = given;
        return answer;
    };
    const auto start = std::array<double, 4>{9, 8, 7, 6};
    auto out = start;
    LIBERAFX_CHECK(readInputValue(nullptr, 3, 4, read, out) == LIBERA_OK && out == start);
    LIBERAFX_CHECK(readInputValue(source, 1, 2, read, out) == LIBERA_OK);
    LIBERAFX_CHECK((out == std::array<double, 4>{2, 3, 7, 6}));
    given = 2;
    LIBERAFX_CHECK(readInputValue(source, 1, 2, read, out) == LIBERA_INVALID_BINARY); // too narrow
    LIBERAFX_CHECK(readInputValue(source, 0xffffffffu, 1, read, out) == LIBERA_INVALID_BINARY);
    LIBERAFX_CHECK(readInputValue(source, 1, 1, read, out) == LIBERA_OK && out[0] == 2);
    for (const auto bad : {nan, 1e300})
    {
        values[0] = bad;
        LIBERAFX_CHECK(readInputValue(source, 0, 1, read, out) == LIBERA_NON_FINITE);
    }
    answer = LIBERA_NOT_READY;
    LIBERAFX_CHECK(readInputValue(source, 0, 1, read, out) == LIBERA_NOT_READY);
}

} // namespace

int main()
{
    cameras();
    builds();
    vertices();
    unframed();
    valueRows();
    inputs();
    return 0;
}
