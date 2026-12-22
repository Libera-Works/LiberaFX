// #139 per-frame rules (liberafx/engine/Host/LbFrameInputs.h). The rules alone, and (with a package that reads the camera
// and owner discontinuities, e.g. samples/CameraSnowFollow.lfxp) publishing them into a real host.
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbDrawPlacement.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {
using namespace liberafx;
using namespace liberafx::host;

auto at(double x, double y, double z) -> HostTransform
{
    return {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1};
}
auto camera(double x) -> CameraSample
{
    auto sample = CameraSample{};
    sample.valid = true;
    sample.transform = at(x, 0, 0);
    sample.projection = {0, 1, 1.5, 0.1};
    return sample;
}

void emission()
{
    // The step [1, 2] of a scope that started at 0 and ends at 1.5: half a second of births.
    auto window = emissionWindow(1, 0, 2, 1.5);
    require(window.open && window.seconds == 0.5);
    // A scope that started inside the step only counts from its start.
    window = emissionWindow(1, 1.25, 2, 10);
    require(window.open && window.seconds == 0.75);
    // A step that starts at or after the end neither samples nor emits.
    window = emissionWindow(1.5, 0, 2, 1.5);
    require(!window.open && window.seconds == 0);
    window = emissionWindow(1, 0, 2, -std::numeric_limits<double>::infinity());
    require(!window.open);
}

void placement()
{
    auto basis = CoordinateBasis{}; // metres, Y up
    require(sortOffset(3, basis) == 3 * kLbSortStackMetres);
    auto bounds = draw::Bounds{};
    bounds.padding = 1;
    // Auto: the measured box grown by 1 m along each axis of an instance scaled by 2 (0.5 in instance units).
    auto instance = HostTransform{2, 0, 0, 10, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1};
    auto out = Box{};
    require(resolveBounds(bounds, basis, at(0, 0, 0), {}, instance, Box{{-1, -1, -1}, {1, 1, 1}}, out));
    require(out.min[0] == -1.5 && out.max[2] == 1.5);
    // Fixed: a 1 m box around the owner at x = 10, seen from the instance (x = 10, scale 2): ±0.5, no padding.
    bounds.mode = draw::BoundsMode::Fixed;
    bounds.padding = 0;
    bounds.extent = {1, 1, 1};
    require(resolveBounds(bounds, basis, at(10, 0, 0), {}, instance, Box{}, out));
    require(out.min[0] == -0.5 && out.max[0] == 0.5 && out.max[1] == 0.5);
    // Camera: the same box around the camera.
    bounds.mode = draw::BoundsMode::Camera;
    require(resolveBounds(bounds, basis, at(10, 0, 0), {14, 0, 0}, instance, Box{}, out));
    require(out.min[0] == 1.5 && out.max[0] == 2.5);
    // A singular instance has no box.
    instance[0] = 0;
    require(!resolveBounds(bounds, basis, at(0, 0, 0), {}, instance, Box{}, out));
}

void rules(SpawnableHost& host)
{
    auto inputs = FrameInputs{};
    inputs.settings.teleportDistance = 5;
    auto frame = [&](double cameraX, double ownerX, std::uint64_t parent, bool engineCut = false) {
        inputs.beginFrame();
        auto sample = camera(cameraX);
        sample.engineCut = engineCut;
        inputs.setCamera(kLbGameView, sample);
        inputs.setOwner(at(ownerX, 0, 0), parent);
        require(inputs.publish(host) == Result::Ok);
    };
    // The first frame only primes.
    frame(0, 0, 7);
    require(!inputs.cut(kLbGameView) && !inputs.discontinuityPublished());
    frame(1, 1, 7);
    require(!inputs.cut(kLbGameView) && !inputs.discontinuityPublished());
    // The camera jumps 20 m (> 10 m): a cut, and a -3 owner discontinuity.
    frame(21, 1, 7);
    require(inputs.cut(kLbGameView) && inputs.discontinuityPublished() &&
        inputs.discontinuityKind() == static_cast<std::int32_t>(DiscontinuityKind::CameraCut));
    // Publishing the same frame again (a refused shared queue) keeps the cut and the discontinuity.
    require(inputs.publish(host) == Result::Ok && inputs.cut(kLbGameView) && inputs.discontinuityPublished());
    // The engine's own cut flag counts without a jump.
    frame(21, 1, 7, true);
    require(inputs.cut(kLbGameView));
    // The owner moves 6 m (> 5 m): a teleport.
    frame(21, 7, 7);
    require(!inputs.cut(kLbGameView) && inputs.discontinuityKind() == static_cast<std::int32_t>(DiscontinuityKind::Teleport));
    // A new parent and a teleport in one frame: the reattach wins.
    frame(21, 20, 8);
    require(inputs.discontinuityPublished() &&
        inputs.discontinuityKind() == static_cast<std::int32_t>(DiscontinuityKind::Reattach));
    // A game report; negative kinds are clamped to 0.
    inputs.reportDiscontinuity(-4);
    frame(21, 20, 8);
    require(inputs.discontinuityPublished() && inputs.discontinuityKind() == 0);
    frame(21, 20, 8);
    require(!inputs.discontinuityPublished());
    // A game report with transforms and a camera cut in one frame: the camera cut is the latest.
    inputs.reportDiscontinuity(at(0, 0, 0), at(1, 0, 0), 3);
    frame(90, 20, 8);
    require(inputs.discontinuityKind() == static_cast<std::int32_t>(DiscontinuityKind::CameraCut));
    // No camera this frame: no cut, and the next valid sample primes again.
    inputs.beginFrame();
    inputs.setOwner(at(20, 0, 0), 8);
    require(inputs.publish(host) == Result::Ok && !inputs.cut(kLbGameView));
    frame(500, 20, 8);
    require(!inputs.cut(kLbGameView));
    // reset() forgets the last frame.
    inputs.reset();
    require(inputs.settings.teleportDistance == 5);
    frame(0, 1000, 1);
    require(!inputs.discontinuityPublished());

    // QueueRejected retry: an ordinary advance does not need the drain.
    auto drains = 0;
    require(advanceRetrying(host, 0, 0, [&] { ++drains; return true; }) == Result::Ok && drains == 0);
    // One frame: publish, advance, then one drain for the frame's events.
    require(advanceFrame(host, inputs, 1.0 / 60, 1.0 / 60, [&] { ++drains; return true; }) == Result::Ok && drains == 1);
}
} // namespace

int main(int argc, char** argv)
{
    emission();
    placement();
    if (argc < 2) return 0;
    auto file = std::ifstream(argv[1], std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    auto host = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(std::move(package), SpawnableHostOptions{}, host) == Result::Ok);
    auto views = std::vector<std::string>{};
    require(FrameInputs::cameraViews(*host, views) == Result::Ok && !views.empty() && views.front() == kLbGameView);
    rules(*host);
    std::printf("frame inputs: %zu camera view(s), owner %s\n", views.size(), FrameInputs::needsOwner(*host) ? "read" : "unread");
    return 0;
}
