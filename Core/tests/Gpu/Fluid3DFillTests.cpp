// #528: smoke with the shape of a Field (docs/design/fluid-fill.md), the shader's own text as C++ (LbFluid3DReference.h): the density is that of the
// Field, and the noise only takes from its edge.

#include "../TestCheck.h"
#include "../../Source/Gpu/LbFluid3DReference.h"

#include <cmath>
#include <cstdio>

namespace fluid3d_fill_tests
{
using namespace liberafx;
using namespace liberafx::gpu_reference;
using fluid3d_simulation::Cells;
using fluid3d_simulation::Simulation;

constexpr auto kLbCells = 32;

// A ball of 0.5 m in a box of 2 m, with a soft edge of 0.3 m, as an SDF Field gives it. It stands in the middle of the box, which begins at 0.
auto ball(const float3& at) -> float
{
    const auto x = at.x - 1, y = at.y - 1, z = at.z - 1;
    return std::clamp(1 - (std::sqrt(x * x + y * y + z * z) - 0.5f) / 0.3f, 0.0f, 1.0f);
}

auto settings() -> gpu::Fluid3DSettings
{
    auto s = gpu::Fluid3DSettings{};
    s.width = s.height = s.depth = kLbCells;
    s.domainWidth = s.domainHeight = s.domainDepth = 2;
    s.filledBy = 2;
    s.fillAmount = 3;
    s.still = 1;
    return s;
}

auto filled(const gpu::Fluid3DSettings& s) -> Cells
{
    LIBERAFX_CHECK(gpu::validFluid3DSettings(s));
    auto run = Simulation(s, 4);
    run.fill(ball);
    return run.fields[std::size_t(gpu::Fluid3DField::State)];
}

auto shape() -> void
{
    const auto cells = filled(settings());
    auto inside = 0, outside = 0, edge = 0;
    for (auto index = std::size_t{0}; index < cells.size(); ++index)
    {
        const auto cell = int3(int(index % kLbCells), int(index / kLbCells % kLbCells), int(index / kLbCells / kLbCells));
        const auto want = ball(fluid3d_simulation::LiberaFluid3DCentre(cell));
        LIBERAFX_CHECK(std::fabs(cells[index].x - 3 * want) < 1e-5f && cells[index].y == 0 && cells[index].z == 0 && cells[index].w == 0);
        (want == 1 ? inside : want == 0 ? outside : edge) += 1;
    }
    std::printf("%d cells inside, %d in the edge, %d outside\n", inside, edge, outside);
    LIBERAFX_CHECK(inside > 1000 && edge > 1000 && outside > 10000);

    auto other = settings();
    other.filledBy = -1;
    for (const auto& cell : filled(other)) LIBERAFX_CHECK(cell.x == 0);
}

auto edges() -> void
{
    const auto smooth = filled(settings());
    auto s = settings();
    auto before = smooth;
    for (const auto erosion : {0.3f, 0.6f, 1.0f})
    {
        s.fillErosion = erosion;
        const auto eaten = filled(s);
        auto less = 0, edge = 0;
        for (auto index = std::size_t{0}; index < eaten.size(); ++index)
        {
            if (smooth[index].x == 3) LIBERAFX_CHECK(eaten[index].x == 3);
            if (smooth[index].x == 0) LIBERAFX_CHECK(eaten[index].x == 0);
            LIBERAFX_CHECK(eaten[index].x >= 0 && eaten[index].x <= before[index].x + 1e-5f); // more noise never gives more smoke
            if (smooth[index].x == 3 || smooth[index].x == 0) continue;
            ++edge;
            less += eaten[index].x < 0.9f * smooth[index].x ? 1 : 0;
        }
        std::printf("noise %.1f: %d of %d cells of the edge lost more than a tenth\n", erosion, less, edge);
        LIBERAFX_CHECK(less > edge / 4);
        before = eaten;
    }
    // The size of the noise is in metres: a fine one differs more from cell to cell.
    const auto rough = [&](float size)
    {
        s.fillErosionSize = size;
        const auto cells = filled(s);
        auto sum = 0.0;
        for (auto index = std::size_t{1}; index < cells.size(); ++index)
            if (index % kLbCells != 0) sum += std::fabs(cells[index].x - cells[index - 1].x);
        return sum;
    };
    const auto fine = rough(0.15f), coarse = rough(1.5f);
    std::printf("change from cell to cell: %.0f with fine noise, %.0f with coarse noise\n", fine, coarse);
    LIBERAFX_CHECK(fine > 1.1 * coarse);
}
} // namespace fluid3d_fill_tests

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a check that fails ends the program: its numbers must be out before
    fluid3d_fill_tests::shape();
    fluid3d_fill_tests::edges();
    return 0;
}
