// #175 CPU scene-depth collision: the GPU Scene Depth steps on a CPU depth image (a floor and a wall seen from a
// camera), the particle-space transform (a scaled Draw Matrix), and EffectWorld::setSceneDepth's checks and host
// basis conversion (the same floor given in Unity and Unreal coordinates collides alike).
#include "../../Source/Collision/LbSceneDepthCollide.h"
#include "../TestCheck.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace liberafx::scene_depth_tests
{
using scene_depth::Image;
using scene_depth::Matrix;
constexpr Matrix kLbTestIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

auto near(double a, double b, double tolerance = 1e-4) -> bool { return std::fabs(a - b) < tolerance; }

// A camera 10 m above the origin looking straight down (Right +X, Up +Z, Forward -Y), 90 degrees, 64 x 64 texels,
// every texel the floor at y = 0 (depth 10) except a wall (depth 6, i.e. y = 4) on the texels with x > 2 m.
auto floorImage() -> Image
{
    auto image = Image{};
    image.viewToWorld = {1, 0, 0, 0, 0, 0, -1, 10, 0, 1, 0, 0, 0, 0, 0, 1};
    image.worldToView = {1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 10, 0, 0, 0, 1};
    image.p00 = image.p11 = 1;
    image.width = image.height = 64;
    image.depth.assign(64 * 64, 10.0f);
    for (auto row = 0u; row < 64; ++row)
        for (auto column = 0u; column < 64; ++column)
        {
            // Texel centre x at depth 6 (the wall's top) is (u * 2 - 1) * 6.
            const auto x = ((column + 0.5) / 64.0 * 2 - 1) * 6.0;
            if (x > 2.0) image.depth[row * 64 + column] = 6.0f;
        }
    return image;
}

void runFloor()
{
    const auto image = floorImage();
    // Falling through the floor: put back at radius 0.05, bounce 0.5 up, friction 0.2 on the slide.
    const double position[3] = {0.3, -0.02, 0.4}, velocity[3] = {1, -2, 0};
    const auto response = scene_depth::collide(&image, kLbTestIdentity, kLbTestIdentity, position, velocity, 0.05, 0.5, 0.2, 0.5, 0);
    LIBERAFX_CHECK(response.hit == 1);
    LIBERAFX_CHECK(near(response.position[1], 0.05));
    LIBERAFX_CHECK(near(response.velocity[0], 0.8) && near(response.velocity[1], 1.0) && near(response.velocity[2], 0));
    // The surface point is on the particle's view ray, so x and z move toward the camera's axis.
    LIBERAFX_CHECK(near(response.position[0], 0.3 * 10 / 10.02, 1e-3) && near(response.position[2], 0.4 * 10 / 10.02, 1e-3));
    // Above the floor, behind the thickness, outside the view: no contact, nothing changes.
    const double above[3] = {0, 0.5, 0}, deep[3] = {0, -0.8, 0}, outside[3] = {30, 0, 0};
    for (const auto* point : {above, deep, outside})
    {
        const auto none = scene_depth::collide(&image, kLbTestIdentity, kLbTestIdentity, point, velocity, 0.05, 0.5, 0.2, 0.5, 0);
        LIBERAFX_CHECK(none.hit == 0 && none.position[0] == point[0] && none.velocity[1] == velocity[1]);
    }
    // No image: never a contact.
    LIBERAFX_CHECK(scene_depth::collide(nullptr, kLbTestIdentity, kLbTestIdentity, position, velocity, 0.05, 0.5, 0.2, 0.5, 0).hit == 0);
    // Moving away from the surface while touching: pushed out, velocity kept.
    const double rising[3] = {0, 3, 0};
    const auto leaving = scene_depth::collide(&image, kLbTestIdentity, kLbTestIdentity, position, rising, 0.05, 0.5, 0.2, 0.5, 0);
    LIBERAFX_CHECK(leaving.hit == 1 && leaving.velocity[1] == 3);
}

void runWallTop()
{
    // The wall's top at y = 4 (x > 2): a particle sinking into it lands on top, normal up.
    const auto image = floorImage();
    const double position[3] = {3.5, 3.99, 0}, velocity[3] = {0, -1, 0};
    const auto response = scene_depth::collide(&image, kLbTestIdentity, kLbTestIdentity, position, velocity, 0.05, 0, 1, 0.5, 0);
    LIBERAFX_CHECK(response.hit == 1 && near(response.position[1], 4.05, 1e-3));
    LIBERAFX_CHECK(near(response.velocity[0], 0) && near(response.velocity[1], 0) && near(response.velocity[2], 0));
}

// #496: Collide looks once in a step, after the particle has moved.
void runLongStep()
{
    const auto image = floorImage();
    const auto at = [&image](double height, double speed, double stepTime) {
        const double position[3] = {0.3, height, 0.4}, velocity[3] = {0, speed, 0};
        return scene_depth::collide(&image, kLbTestIdentity, kLbTestIdentity, position, velocity, 0.05, 0.5, 0.2, 0.25, stepTime);
    };
    // 6 m/s for 150 ms: 0.9 m in one step. It was in front of the floor, so it is on the floor now.
    const auto fast = at(-0.8, -6, 0.15);
    LIBERAFX_CHECK(fast.hit == 1 && near(fast.position[1], 0.05) && near(fast.velocity[1], 3));
    LIBERAFX_CHECK(at(-0.8, -6, 0).hit == 0);
    // It was behind the floor one step ago already: it stays there.
    LIBERAFX_CHECK(at(-1, -6, 0.15).hit == 0);
    // Behind the floor and on its way to the camera: only Thickness counts, however fast it is.
    LIBERAFX_CHECK(at(-0.8, 6, 0.15).hit == 0 && at(-0.3, 60, 0.15).hit == 0);
    // Along the floor is not into it.
    const double below[3] = {0.3, -0.8, 0.4}, along[3] = {60, 0, 0};
    LIBERAFX_CHECK(scene_depth::collide(&image, kLbTestIdentity, kLbTestIdentity, below, along, 0.05, 0.5, 0.2, 0.25, 0.15).hit == 0);

    // A step shorter than Thickness gives the same bits as the look without the step.
    auto hits = 0;
    for (auto index = 0; index < 20000; ++index)
    {
        const auto part = [index](int factor) { return (index * factor % 1009) / 1009.0; };
        const double position[3] = {part(17) * 12 - 6, part(101) * 5 - 0.6, part(733) * 12 - 6};
        const double velocity[3] = {part(311) * 16 - 8, part(557) * 16 - 8, part(877) * 16 - 8};
        // At most 13.9 m/s for 1/60 s: 0.24 m, below the 0.25 m of Thickness.
        const auto step = scene_depth::collide(&image, kLbTestIdentity, kLbTestIdentity, position, velocity, 0.05, 0.5, 0.2, 0.25, 1.0 / 60);
        const auto look = scene_depth::collide(&image, kLbTestIdentity, kLbTestIdentity, position, velocity, 0.05, 0.5, 0.2, 0.25, 0);
        LIBERAFX_CHECK(std::memcmp(&step, &look, sizeof step) == 0);
        hits += look.hit != 0;
    }
    LIBERAFX_CHECK(hits > 500);
}

void runParticleSpace()
{
    // A Draw Matrix that halves and lifts the system (world = 0.5 * local + (0, 1, 0)): the floor y = 0 is local
    // y = -2, and the radius and the push-out are in local units.
    const auto image = floorImage();
    const Matrix toWorld{0.5, 0, 0, 0, 0, 0.5, 0, 1, 0, 0, 0.5, 0, 0, 0, 0, 1};
    const Matrix toLocal{2, 0, 0, 0, 0, 2, 0, -2, 0, 0, 2, 0, 0, 0, 0, 1};
    const double position[3] = {0, -2.04, 0}, velocity[3] = {0, -1, 0};
    const auto response = scene_depth::collide(&image, toWorld, toLocal, position, velocity, 0.1, 0, 0, 0.5, 0);
    LIBERAFX_CHECK(response.hit == 1 && near(response.position[1], -1.9, 1e-3));
}

// #627: a view without perspective, 16 m wide, from 10 m above (3, -2): a ramp whose height is x / 4. The particle is at the centre of
// a texel, where the picture is exact.
void runOrthographic()
{
    auto image = floorImage();
    image.viewToWorld[3] = 3, image.viewToWorld[11] = -2;
    image.worldToView[3] = -3, image.worldToView[7] = 2;
    image.p00 = image.p11 = -1 / 8.0;
    LIBERAFX_CHECK(image.valid() && image.orthographic());
    for (auto row = 0u; row < 64; ++row)
        for (auto column = 0u; column < 64; ++column) image.depth[row * 64 + column] = static_cast<float>(10 - (3 + (column + 0.5) / 4 - 8) / 4);
    const auto up = 4 / std::sqrt(17.0), aside = -1 / std::sqrt(17.0);
    for (const auto x : {-4.625, 0.125, 5.125, 10.625})
        for (const auto z : {-9.625, 2.375, 5.625})
        {
            const double position[3] = {x, x / 4 - 0.1, z}, velocity[3] = {0, -1, 0};
            const auto hit = scene_depth::sample(image, kLbTestIdentity, kLbTestIdentity, position);
            LIBERAFX_CHECK(hit.valid && near(hit.distance, -0.1) && near(hit.surface[0], x) && near(hit.surface[1], x / 4) && near(hit.surface[2], z));
            LIBERAFX_CHECK(near(hit.normal[0], aside) && near(hit.normal[1], up) && near(hit.normal[2], 0));
            const auto response = scene_depth::collide(&image, kLbTestIdentity, kLbTestIdentity, position, velocity, 0.05, 0, 0, 0.5, 0);
            const auto push = 0.05 + 0.1 * up;
            LIBERAFX_CHECK(response.hit == 1 && near(response.position[0], x + aside * push) && near(response.position[1], x / 4 - 0.1 + up * push));
        }
    // Beside the picture there is nothing.
    for (const auto x : {-5.1, 11.1})
    {
        const double position[3] = {x, x / 4 - 0.1, 0};
        LIBERAFX_CHECK(!scene_depth::sample(image, kLbTestIdentity, kLbTestIdentity, position).valid);
    }
    image.p11 = 1 / 8.0;
    LIBERAFX_CHECK(!image.valid());
}

void runEffectWorld()
{
    auto world = std::unique_ptr<EffectWorld>{};
    LIBERAFX_CHECK(EffectWorld::create({}, world) == Result::Ok);
    std::vector<float> depth(16 * 8, 10.0f);
    auto image = SceneDepthImage{};
    image.p00 = image.p11 = 1;
    image.width = 16;
    image.height = 8;
    image.depth = depth.data();
    const auto unity = CoordinateBasis{{1, 2, 3}, 1};
    LIBERAFX_CHECK(world->setSceneDepth(image, unity) == Result::Ok);
    // Bad input is refused: no pixels, a zero projection, a negative or non-finite depth, too large.
    auto bad = image;
    bad.depth = nullptr;
    LIBERAFX_CHECK(world->setSceneDepth(bad, unity) == Result::InvalidArgument);
    bad = image;
    bad.p00 = 0;
    LIBERAFX_CHECK(world->setSceneDepth(bad, unity) == Result::InvalidArgument);
    // Both numbers negated: no perspective (#627). One alone is a mistake.
    bad.p00 = -1;
    LIBERAFX_CHECK(world->setSceneDepth(bad, unity) == Result::InvalidArgument);
    bad.p11 = -1;
    LIBERAFX_CHECK(world->setSceneDepth(bad, unity) == Result::Ok);
    depth[3] = -1;
    LIBERAFX_CHECK(world->setSceneDepth(image, unity) == Result::InvalidArgument);
    depth[3] = std::nanf("");
    LIBERAFX_CHECK(world->setSceneDepth(image, unity) == Result::InvalidArgument);
    depth[3] = 10;
    bad = image;
    bad.width = kLbMaxSceneDepthSide + 1;
    LIBERAFX_CHECK(world->setSceneDepth(bad, unity) == Result::InvalidArgument);
    // Clearing needs no pixels.
    bad = SceneDepthImage{};
    LIBERAFX_CHECK(world->setSceneDepth(bad, unity) == Result::Ok);
    // A degenerate camera is refused.
    bad = image;
    for (auto& value : bad.cameraTransform) value = 0;
    LIBERAFX_CHECK(world->setSceneDepth(bad, unity) == Result::InvalidArgument);
    // The same camera in Unreal coordinates (Z up, X forward, centimetres) and depth in centimetres is accepted.
    auto unreal = image;
    std::vector<float> centimetres(depth.size(), 1000.0f);
    unreal.depth = centimetres.data();
    LIBERAFX_CHECK(world->setSceneDepth(unreal, CoordinateBasis{{2, 3, 1}, 100}) == Result::Ok);
}
} // namespace liberafx::scene_depth_tests

int main()
{
    using namespace liberafx::scene_depth_tests;
    runFloor();
    runWallTop();
    runLongStep();
    runParticleSpace();
    runOrthographic();
    runEffectWorld();
    std::puts("scene depth collide tests passed");
    return 0;
}
