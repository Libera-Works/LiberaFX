// #139 per-frame rules (liberafx/engine/Host/LbFrameInputs.h). The rules alone, and (with a package that reads the camera
// and owner discontinuities, e.g. samples/CameraSnowFollow.lfxp) publishing them into a real host.
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Host/LbNamedIo.h"
#include "liberafx/engine/Renderer/LbDrawPlacement.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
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
    const auto axes = axesOf(basis);
    require(sortOffset(3, basis) == 3 * kLbSortStackMetres);
    auto bounds = draw::Bounds{};
    bounds.padding = 1;
    // Auto: the measured box grown by 1 m along each axis of an instance scaled by 2 (0.5 in instance units).
    auto instance = HostTransform{2, 0, 0, 10, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1};
    auto out = Box{};
    require(resolveBounds(bounds, axes, at(0, 0, 0), {}, instance, Box{{-1, -1, -1}, {1, 1, 1}}, out));
    require(out.min[0] == -1.5 && out.max[2] == 1.5);
    // Fixed: a 1 m box around the owner at x = 10, seen from the instance (x = 10, scale 2): ±0.5, no padding.
    bounds.mode = draw::BoundsMode::Fixed;
    bounds.padding = 0;
    bounds.extent = {1, 1, 1};
    require(resolveBounds(bounds, axes, at(10, 0, 0), {}, instance, Box{}, out));
    require(out.min[0] == -0.5 && out.max[0] == 0.5 && out.max[1] == 0.5);
    // Camera: the same box around the camera.
    bounds.mode = draw::BoundsMode::Camera;
    using Place = std::array<double, 3>;
    const auto views = std::array<Place, 3>{Place{14, 0, 0}, Place{std::numeric_limits<double>::quiet_NaN(), 0, 0}, Place{-10, 6, 0}};
    require(resolveBounds(bounds, axes, at(10, 0, 0), {&views[0], 1}, instance, Box{}, out));
    require(out.min[0] == 1.5 && out.max[0] == 2.5);
    // #571 one draw for several views: the box holds the one at each camera; one without a place does not count.
    require(resolveBounds(bounds, axes, at(10, 0, 0), {views.data(), views.size()}, instance, Box{}, out));
    require(out.min[0] == -10.5 && out.max[0] == 2.5 && out.min[1] == -0.5 && out.max[1] == 3.5);
    require(!resolveBounds(bounds, axes, at(10, 0, 0), {}, instance, Box{}, out));
    require(!resolveBounds(bounds, axes, at(10, 0, 0), {&views[1], 1}, instance, Box{}, out));
    // In centimetres the box and the padding are a hundred times as large, the camera's place is the host's.
    bounds.padding = 0.5;
    require(resolveBounds(bounds, axesOf(CoordinateBasis::unreal()), at(0, 0, 0), {&views[0], 1}, at(0, 0, 0), Box{}, out));
    require(out.min[0] == 14 - 150 && out.max[0] == 14 + 150);
    bounds.padding = 0;
    // A singular instance has no box.
    instance[0] = 0;
    require(!resolveBounds(bounds, axes, at(0, 0, 0), {}, instance, Box{}, out));
}

void rules(SpawnableHost& host)
{
    auto inputs = FrameInputs{};
    inputs.settings.teleportDistance = 5;
    auto frame = [&](double cameraX, double ownerX, std::uint64_t parent, bool engineCut = false, std::uint64_t which = 0) {
        inputs.beginFrame();
        auto sample = camera(cameraX);
        sample.engineCut = engineCut;
        sample.camera = which;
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
    require(!inputs.putElsewhere()); // #573: the owner stood still
    // Publishing the same frame again (a refused shared queue) keeps the cut and the discontinuity.
    require(inputs.publish(host) == Result::Ok && inputs.cut(kLbGameView) && inputs.discontinuityPublished());
    // The engine's own cut flag counts without a jump.
    frame(21, 1, 7, true);
    require(inputs.cut(kLbGameView));
    // Another camera at the same place is a cut too (#647), the same one and one that is not known are none.
    for (const auto& [which, cut] : {std::pair{1, false}, std::pair{1, false}, std::pair{2, true}, std::pair{2, false}, std::pair{0, false}})
    {
        frame(21, 1, 7, false, static_cast<std::uint64_t>(which));
        require(inputs.cut(kLbGameView) == cut && inputs.discontinuityPublished() == cut);
    }
    // The owner moves 6 m (> 5 m): a teleport.
    frame(21, 7, 7);
    require(!inputs.cut(kLbGameView) && inputs.discontinuityKind() == static_cast<std::int32_t>(DiscontinuityKind::Teleport));
    require(inputs.putElsewhere());
    // Another parent alone: a discontinuity, but what is drawn stays where it was.
    frame(21, 7, 6);
    require(inputs.discontinuityPublished() && !inputs.putElsewhere());
    // A new parent and a teleport in one frame: the reattach wins.
    frame(21, 20, 8);
    require(inputs.discontinuityPublished() &&
        inputs.discontinuityKind() == static_cast<std::int32_t>(DiscontinuityKind::Reattach));
    require(inputs.putElsewhere());
    // A game report; negative kinds are clamped to 0.
    inputs.reportDiscontinuity(-4);
    frame(21, 20, 8);
    require(inputs.discontinuityPublished() && inputs.discontinuityKind() == 0 && inputs.putElsewhere());
    frame(21, 20, 8);
    require(!inputs.discontinuityPublished() && !inputs.putElsewhere());
    // A game report with transforms and a camera cut in one frame: the camera cut is the latest.
    inputs.reportDiscontinuity(at(0, 0, 0), at(1, 0, 0), 3);
    frame(90, 20, 8);
    require(inputs.discontinuityKind() == static_cast<std::int32_t>(DiscontinuityKind::CameraCut) && inputs.putElsewhere());
    // No camera this frame: no cut, and the next valid sample primes again.
    inputs.beginFrame();
    inputs.setOwner(at(20, 0, 0), 8);
    require(inputs.publish(host) == Result::Ok && !inputs.cut(kLbGameView));
    frame(500, 20, 8);
    require(!inputs.cut(kLbGameView));
    require(FrameInputs::needsGameCamera(host));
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

// #394: every value that a run of frames writes into the reserved ports, bit for bit, and the owner's origin. The names of the
// ports are left out.
struct Playing final {
    std::shared_ptr<const SpawnablePackage> package;
    std::unique_ptr<SpawnableHost> host;

    void load()
    {
        host.reset();
        require(SpawnableHost::create(package, SpawnableHostOptions{}, nullptr, 0, host) == Result::Ok);
    }
};

auto values(const SpawnableHost& host) -> std::string
{
    auto text = std::string{};
    for (const auto& port : host.package().gameIoPorts)
    {
        if (port.name.rfind("__LFX_CAMERA", 0) != 0 && port.name.rfind("__LFX_DISCONTINUITY", 0) != 0) continue;
        auto lanes = std::array<double, 16>{};
        auto width = std::uint8_t{};
        require(host.gameProperty(port.name.c_str(), lanes.data(), width) == Result::Ok);
        for (auto lane = 0u; lane < width; ++lane)
        {
            auto bits = std::uint64_t{};
            std::memcpy(&bits, &lanes[lane], sizeof bits);
            char hex[20];
            std::snprintf(hex, sizeof hex, "%s%llx", lane ? " " : "", static_cast<unsigned long long>(bits));
            text += hex;
        }
        text += '\n';
    }
    double origin[3]{};
    require(host.origin(origin) == Result::Ok);
    char place[96];
    std::snprintf(place, sizeof place, "origin %.6f %.6f %.6f\n", origin[0], origin[1], origin[2]);
    return text + place;
}

auto record(Playing playing) -> std::string
{
    playing.load();
    auto inputs = FrameInputs{};
    inputs.settings.teleportDistance = 5;
    auto text = std::string{};
    auto step = 0;
    auto frame = [&](const char* name, const CameraSample* sample, const HostTransform& owner, std::uint64_t parent) {
        inputs.beginFrame();
        if (sample) inputs.setCamera(kLbGameView, *sample);
        inputs.setOwner(owner, parent);
        require(advanceFrame(*playing.host, inputs, step / 60.0, step ? 1.0 / 60 : 0, [] { return true; }) == Result::Ok);
        ++step;
        text += std::string(name) + '\n' + values(*playing.host);
    };
    auto sample = camera(0.3);
    auto owner = HostTransform{0.6, -0.8, 0, 1.1, 0.8, 0.6, 0, 2.3, 0, 0, 1, -0.7, 0, 0, 0, 1};
    frame("first", &sample, owner, 7);
    frame("still", &sample, owner, 7);
    owner[3] = 1.4;
    sample.transform[3] = 0.9;
    frame("moved", &sample, owner, 7);
    owner[3] = 40.7;
    frame("jump of the owner", &sample, owner, 7);
    frame("after the jump", &sample, owner, 7);
    sample.transform[3] = 70.1;
    frame("cut", &sample, owner, 7);
    sample.projection = {1, 6.5, 1.25, 0.2};
    frame("orthographic", &sample, owner, 7);
    frame("no camera", nullptr, owner, 7);
    frame("other parent", &sample, owner, 9);
    inputs.reportDiscontinuity(4);
    frame("the game's report", &sample, owner, 9);
    // A hot reload: a new host of the same package, whose first frame only primes.
    playing.load();
    inputs.reset();
    step = 0;
    frame("first after a reload", &sample, owner, 9);
    frame("second after a reload", &sample, owner, 9);
    return text;
}

void recorded(const SpawnablePackage& package)
{
    const auto text = record({std::make_shared<const SpawnablePackage>(package), nullptr});
    auto file = std::ifstream(LIBERAFX_FRAME_INPUTS_EXPECTED, std::ios::binary);
    auto expected = std::string{std::istreambuf_iterator<char>(file), {}};
    expected.erase(std::remove(expected.begin(), expected.end(), '\r'), expected.end());
    if (text != expected) std::fprintf(stderr, "the frames wrote:\n%s", text.c_str());
    require(text == expected);
}

// What a package's reserved ports are, also after a reload in which a view has another name: the views, Game first, and for
// each camera port its view and its value.
void ports()
{
    using Value = FrameInputPorts::CameraValue;
    constexpr auto none = FrameInputPorts::kLbNoPort;
    auto package = SpawnablePackage{};
    auto add = [&](const char* name, std::uint32_t width, NamedIoKind kind = NamedIoKind::InputProperty) {
        auto port = SpawnablePackageGameIoPort{};
        port.name = name;
        port.kind = static_cast<std::uint8_t>(kind);
        port.width = width;
        package.gameIoPorts.push_back(port);
    };
    auto found = FrameInputPorts::of(package);
    require(found.result == Result::Ok && found.views.empty() && found.cameras.empty() && !found.owner && found.flag == none);
    add("Speed", 1);
    add("__LFX_CAMERA_CUT.Minimap", 1);
    add("__LFX_CAMERA", 16);
    add("__LFX_CAMERA_PROJECTION.Minimap", 4);
    add("__LFX_CAMERA_VALID", 1);
    add("__LFX_DISCONTINUITY", 1);
    add("__LFX_DISCONTINUITY_NEXT", 16);
    require(!FrameInputPorts::of(package).owner);
    add("Owner", 16, NamedIoKind::OwnerMatrix);
    auto check = [&](const std::string& second) {
        found = FrameInputPorts::of(package);
        require(found.result == Result::Ok && found.camerasResult == Result::Ok && found.owner);
        require((found.views == std::vector<std::string>{kLbGameView, second}));
        require(found.cameras.size() == 4);
        require(found.cameras[0].view == 1 && found.cameras[0].value == Value::Cut);
        require(found.cameras[1].view == 0 && found.cameras[1].value == Value::Matrix);
        require(found.cameras[2].view == 1 && found.cameras[2].value == Value::Projection);
        require(found.cameras[3].view == 0 && found.cameras[3].value == Value::Valid);
        require(found.cameras[0].port == 1 && found.cameras[1].port == 2 && found.cameras[2].port == 3 && found.cameras[3].port == 4);
        require(found.flag == 5 && found.next == 6 && found.kind == none && found.previous == none);
    };
    check("Minimap");
    for (auto& port : package.gameIoPorts)
        if (const auto dot = port.name.find('.'); dot != std::string::npos) port.name.replace(dot + 1, std::string::npos, "Map2");
    check("Map2");
    // #529: the light of the scene; one port alone will do.
    require(found.lightDirection == none && found.lightColor == none);
    add("__LFX_LIGHT_COLOR", 3);
    found = FrameInputPorts::of(package);
    require(found.result == Result::Ok && found.lightDirection == none && found.lightColor == package.gameIoPorts.size() - 1);
    {
        auto wrong = package;
        wrong.gameIoPorts.back().width = 4;
        require(FrameInputPorts::of(wrong).result == Result::InvalidBinary && FrameInputPorts::of(wrong).camerasResult == Result::Ok);
    }
    // A reserved name of the wrong width is refused; one of the discontinuity leaves the views readable.
    add("__LFX_DISCONTINUITY_KIND", 3);
    found = FrameInputPorts::of(package);
    require(found.result == Result::InvalidBinary && found.camerasResult == Result::Ok);
    add("__LFX_CAMERA_ODD", 1);
    require(FrameInputPorts::of(package).camerasResult == Result::InvalidBinary);
}

// #529: what the Scene Light card of a package shows.
void lights(const char* path)
{
    auto file = std::ifstream(path, std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    auto host = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(std::move(package), SpawnableHostOptions{}, host) == Result::Ok);
    require(host->setCoordinateBasis(CoordinateBasis::unreal()) == Result::Ok);
    require(FrameInputs::needsLight(*host) && !FrameInputs::needsGameCamera(*host));
    auto inputs = FrameInputs{};
    auto shows = [&](std::array<double, 3> direction, std::array<double, 3> color) {
        require(inputs.publish(*host) == Result::Ok);
        auto lanes = std::array<double, 16>{};
        auto width = std::uint8_t{};
        require(host->gameProperty("__LFX_LIGHT_DIRECTION", lanes.data(), width) == Result::Ok && width == 3);
        for (auto k = 0; k < 3; ++k) require(std::abs(lanes[k] - direction[k]) < 1e-6);
        require(host->gameProperty("__LFX_LIGHT_COLOR", lanes.data(), width) == Result::Ok && width == 3);
        for (auto k = 0; k < 3; ++k) require(std::abs(lanes[k] - color[k]) < 1e-6);
    };
    inputs.beginFrame();
    shows({0, 1, 0}, {0, 0, 0}); // nobody gave one
    // Towards (3, 1, 2) in an engine with X forward, Y right, Z up is right 1, up 2, forward 3 in LIBERA's axes; length 1, whatever the units are.
    auto light = liberafx::SceneLight{};
    light.known = liberafx::kLbSceneSunKnown;
    light.towards[0] = 3; light.towards[1] = 1; light.towards[2] = 2;
    light.sun[0] = 2; light.sun[1] = .5f; light.sun[2] = .25f;
    inputs.beginFrame();
    inputs.setLight(light);
    const auto length = std::sqrt(14.0);
    shows({1 / length, 2 / length, 3 / length}, {2, .5, .25});
    shows({1 / length, 2 / length, 3 / length}, {2, .5, .25}); // twice in one frame: the same
    inputs.beginFrame();
    shows({0, 1, 0}, {0, 0, 0}); // gone in the next frame: no value of before stays
    for (auto fault = 0; fault < 4; ++fault)
    {
        auto none = light;
        if (fault == 0) none.known = 0;
        else if (fault == 1) none.sun[0] = none.sun[1] = none.sun[2] = 0;
        else if (fault == 2) none.towards[0] = none.towards[1] = none.towards[2] = 0;
        else none.sun[1] = std::numeric_limits<float>::quiet_NaN();
        inputs.beginFrame();
        inputs.setLight(none);
        shows({0, 1, 0}, {0, 0, 0});
    }
}

// A package that reads its owner: the first owner before the start gives the origin, and a second host of the package too.
void owners(const char* path)
{
    auto file = std::ifstream(path, std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    for (const auto x : {12.5, -3.0})
    {
        auto host = std::unique_ptr<SpawnableHost>{};
        require(SpawnableHost::create(SpawnablePackage{package}, SpawnableHostOptions{}, host) == Result::Ok);
        require(FrameInputs::needsOwner(*host) && !FrameInputs::needsGameCamera(*host));
        auto inputs = FrameInputs{};
        inputs.beginFrame();
        inputs.setOwner(at(x, 2, 0), 1);
        double origin[3]{};
        require(inputs.publish(*host) == Result::Ok && host->origin(origin) == Result::Ok);
        require(origin[0] == x && origin[1] == 2 && origin[2] == 0);
    }
}
} // namespace

int main(int argc, char** argv)
{
    emission();
    placement();
    ports();
    if (argc < 2) return 0;
    if (argc > 2) owners(argv[2]);
    if (argc > 3) lights(argv[3]);
    auto file = std::ifstream(argv[1], std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    recorded(package);
    auto host = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(std::move(package), SpawnableHostOptions{}, host) == Result::Ok);
    auto views = std::vector<std::string>{};
    require(FrameInputs::cameraViews(*host, views) == Result::Ok && !views.empty() && views.front() == kLbGameView);
    rules(*host);
    std::printf("frame inputs: %zu camera view(s), owner %s\n", views.size(), FrameInputs::needsOwner(*host) ? "read" : "unread");
    return 0;
}
