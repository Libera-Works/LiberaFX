// #556 (docs/design/post-process.md §10.2): the places that a host gives for its Radial Blur Renderers, in the root and in an instance of a group.
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <vector>

namespace radial_blur_card_tests
{
using namespace liberafx;
using Points = std::vector<post_process::RadialBlurPoint>;

bool near(double a, double b) { return std::abs(a - b) < 1e-4; }

auto load(const std::filesystem::path& path) -> SpawnablePackage
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    return package;
}

// Three places at x = -2, -1 and 0 m from the owner; strength 0.5, reach 2 m, length 0.4, spin 30 degrees.
void played(const std::filesystem::path& path, double unitsPerMetre)
{
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(load(path), {}, host) == Result::Ok);
    auto basis = CoordinateBasis{};
    basis.unitsPerMetre = unitsPerMetre;
    LIBERAFX_CHECK(host->setCoordinateBasis(basis) == Result::Ok && host->hasRadialBlurCards());
    const double owner[12]{1, 0, 0, 5, 0, 1, 0, 6, 0, 0, 1, 7};
    LIBERAFX_CHECK(host->setOwnerMatrix(owner, 12) == Result::Ok);
    for (auto step = 0; step <= 5; ++step) LIBERAFX_CHECK(host->advance(step * 0.1, step ? 0.1 : 0) == Result::Ok);

    // 10 m in front of the owner along -Z, looking along +Z with 90 degrees, twice as wide as high: the view is 20 m high there.
    auto camera = std::vector<double>{1, 0, 0, 5, 0, 1, 0, 6, 0, 0, 1, 7 - 10 * unitsPerMetre, 0, 0, 0, 1};
    const double projection[4]{0, 1.5707963267948966, 2, .1 * unitsPerMetre};
    auto points = Points{};
    LIBERAFX_CHECK(host->radialBlurPoints(camera.data(), projection, points) == Result::Ok && points.size() == 3);
    std::sort(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.u < b.u; });
    for (auto index = std::size_t{}; index < points.size(); ++index)
    {
        const auto& point = points[index];
        LIBERAFX_CHECK(near(point.u, .5 + (static_cast<double>(index) - 2) / 40) && near(point.v, .5) && near(point.strength, .5));
        LIBERAFX_CHECK(near(point.reach, .1) && near(point.length, .4) && near(point.spin, .5235988) && near(point.depth, 10) && near(point.falloff, 1));
    }
    // It adds to what is there, as many times as cameras ask, and each camera has its own view of them.
    LIBERAFX_CHECK(host->radialBlurPoints(camera.data(), projection, points) == Result::Ok && points.size() == 6);
    camera[11] = 7 - 20 * unitsPerMetre;
    points.clear();
    LIBERAFX_CHECK(host->radialBlurPoints(camera.data(), projection, points) == Result::Ok && points.size() == 3 && near(points[0].reach, .05) && near(points[0].depth, 20));
    // Behind the camera, and hidden by the game: nothing.
    camera[11] = 7 + 10 * unitsPerMetre;
    points.clear();
    LIBERAFX_CHECK(host->radialBlurPoints(camera.data(), projection, points) == Result::Ok && points.empty());
    camera[11] = 7 - 10 * unitsPerMetre;
    LIBERAFX_CHECK(host->setHidden(true) == Result::Ok && host->radialBlurPoints(camera.data(), projection, points) == Result::Ok && points.empty());
    LIBERAFX_CHECK(host->setHidden(false) == Result::Ok && host->radialBlurPoints(camera.data(), projection, points) == Result::Ok && points.size() == 3);
}

// An effect without such a card gives nothing and says so.
void without(const std::filesystem::path& path)
{
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(load(path), {}, host) == Result::Ok && !host->hasRadialBlurCards());
}
} // namespace radial_blur_card_tests

int main(int argc, char** argv)
{
    using namespace radial_blur_card_tests;
    if (argc >= 2)
    {
        const auto folder = std::filesystem::path(argv[1]);
        for (const auto unitsPerMetre : {1.0, 100.0})
        {
            played(folder / "radial-blur-cards.lfxp", unitsPerMetre);
            played(folder / "radial-blur-cards-group.lfxp", unitsPerMetre);
        }
        without(folder / "radial-blur.lfxp");
    }
    std::puts("radial blur cards: ok");
    return 0;
}
