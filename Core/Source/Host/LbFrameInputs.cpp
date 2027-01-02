// #139 per-frame rules shared by every adapter (liberafx/engine/Host/LbFrameInputs.h).
#include "liberafx/engine/Host/LbFrameInputs.h"

#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Host/LbNamedIo.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace liberafx::host {

namespace frame_inputs_detail {
const std::string cameraPrefix = "__LFX_CAMERA";
constexpr const char* flagPort = "__LFX_DISCONTINUITY";
constexpr const char* kindPort = "__LFX_DISCONTINUITY_KIND";
constexpr const char* previousPort = "__LFX_DISCONTINUITY_PREVIOUS";
constexpr const char* nextPort = "__LFX_DISCONTINUITY_NEXT";
constexpr const char* lightDirectionPort = "__LFX_LIGHT_DIRECTION";
constexpr const char* lightColorPort = "__LFX_LIGHT_COLOR";

auto inputProperty(const SpawnablePackageGameIoPort& port, std::uint32_t width) -> bool
{
    return port.kind == static_cast<std::uint8_t>(NamedIoKind::InputProperty) && port.width == width;
}

// A camera port's base name and view ("__LFX_CAMERA_CUT.Minimap" → "__LFX_CAMERA_CUT", "Minimap").
auto splitCameraPort(const std::string& name, std::string& base, std::string& view) -> bool
{
    if (name.compare(0, cameraPrefix.size(), cameraPrefix) != 0) return false;
    const auto dot = name.find('.');
    base = name.substr(0, dot);
    view = dot == std::string::npos ? std::string(kLbGameView) : name.substr(dot + 1);
    return true;
}

auto cameraPortWidth(const std::string& base) -> std::uint32_t
{
    if (base == cameraPrefix) return 16;
    if (base == cameraPrefix + "_PROJECTION") return 4;
    if (base == cameraPrefix + "_VALID" || base == cameraPrefix + "_CUT") return 1;
    return 0;
}

auto unitsPerMetre(const SpawnableHost& host) -> double
{
    const auto units = host.coordinateBasis().unitsPerMetre;
    return units > 0 ? units : 1.0;
}

// What the Scene Light card shows (#529): the way to the light in LIBERA's axes, length 1, and its colour. No light: straight up, and black.
void lightValues(const SpawnableHost& host, const SceneLight& light, std::array<double, 3>& direction, std::array<double, 3>& color)
{
    direction = {0, 1, 0};
    color = {0, 0, 0};
    auto towards = std::array<double, 3>{light.towards[0], light.towards[1], light.towards[2]};
    const auto length = std::sqrt(towards[0] * towards[0] + towards[1] * towards[1] + towards[2] * towards[2]);
    const auto brightest = std::max({light.sun[0], light.sun[1], light.sun[2]});
    if (!(light.known & kLbSceneSunKnown) || !(brightest > 0) || !(length > 0) || !std::isfinite(length + light.sun[0] + light.sun[1] + light.sun[2])) return;
    for (auto& axis : towards) axis /= length;
    if (convertCoordinates(host.coordinateBasis(), SpatialValueKind::Direction, false, towards.data(), towards.size(), towards.data()) != Result::Ok) return;
    direction = towards;
    color = {light.sun[0], light.sun[1], light.sun[2]};
}

auto distance(const HostTransform& a, const HostTransform& b) -> double
{
    const auto x = a[3] - b[3], y = a[7] - b[7], z = a[11] - b[11];
    return std::sqrt(x * x + y * y + z * z);
}

auto effectLanes(const SpawnableHost& host, const HostTransform& transform, std::array<double, 16>& lanes) -> Result
{
    lanes = transform;
    return convertCoordinates(host.coordinateBasis(), SpatialValueKind::Transform, false, lanes.data(), lanes.size(),
        lanes.data());
}
} // namespace frame_inputs_detail
using namespace frame_inputs_detail;

auto FrameInputPorts::of(const SpawnablePackage& package) -> FrameInputPorts
{
    auto found = FrameInputPorts{};
    auto base = std::string{}, view = std::string{};
    auto portViews = std::vector<std::string>{};
    for (auto index = std::uint32_t{}; index < package.gameIoPorts.size(); ++index)
    {
        const auto& port = package.gameIoPorts[index];
        found.owner = found.owner || port.kind == static_cast<std::uint8_t>(NamedIoKind::OwnerMatrix) ||
            post_process::propertyIndex(port.name.c_str()) >= 0;
        const auto single = port.name == flagPort || port.name == kindPort;
        if (single || port.name == previousPort || port.name == nextPort)
        {
            if (!inputProperty(port, single ? 1 : 16)) found.result = Result::InvalidBinary;
            (port.name == flagPort ? found.flag : port.name == kindPort ? found.kind
                : port.name == previousPort ? found.previous : found.next) = index;
            continue;
        }
        if (port.name == lightDirectionPort || port.name == lightColorPort)
        {
            if (!inputProperty(port, 3)) found.result = Result::InvalidBinary;
            (port.name == lightColorPort ? found.lightColor : found.lightDirection) = index;
            continue;
        }
        if (!splitCameraPort(port.name, base, view)) continue;
        const auto width = cameraPortWidth(base);
        if (width == 0 || !inputProperty(port, width))
        {
            found.camerasResult = found.result = Result::InvalidBinary;
            continue;
        }
        if (std::find(found.views.begin(), found.views.end(), view) == found.views.end()) found.views.push_back(view);
        portViews.push_back(view);
        found.cameras.push_back({index, 0, width == 16 ? CameraValue::Matrix : width == 4 ? CameraValue::Projection
            : base == cameraPrefix + "_VALID" ? CameraValue::Valid : CameraValue::Cut});
    }
    const auto game = std::find(found.views.begin(), found.views.end(), kLbGameView);
    if (game != found.views.end()) std::rotate(found.views.begin(), game, game + 1);
    for (auto index = std::size_t{}; index < found.cameras.size(); ++index)
        found.cameras[index].view = static_cast<std::uint32_t>(
            std::find(found.views.begin(), found.views.end(), portViews[index]) - found.views.begin());
    for (const auto& name : found.views) found.viewIds.push_back(sharedName(name));
    return found;
}

auto FrameInputs::cameraViews(const SpawnableHost& host, std::vector<std::string>& views) -> Result
{
    const auto& ports = host.frameInputPorts();
    views.clear();
    if (ports.camerasResult == Result::Ok) views = ports.views;
    return ports.camerasResult;
}

auto FrameInputs::needsGameCamera(const SpawnableHost& host) -> bool
{
    const auto& ports = host.frameInputPorts();
    return (!ports.viewIds.empty() && ports.viewIds.front() == kLbGameViewId) || ports.flag != FrameInputPorts::kLbNoPort || ports.kind != FrameInputPorts::kLbNoPort ||
        ports.previous != FrameInputPorts::kLbNoPort || ports.next != FrameInputPorts::kLbNoPort;
}

auto FrameInputs::needsOwner(const SpawnableHost& host) -> bool { return host.frameInputPorts().owner; }

auto FrameInputs::needsLight(const SpawnableHost& host) -> bool
{
    const auto& ports = host.frameInputPorts();
    return ports.lightDirection != FrameInputPorts::kLbNoPort || ports.lightColor != FrameInputPorts::kLbNoPort;
}

void FrameInputs::setLight(const SceneLight& light) { light_ = light; }

void FrameInputs::reset()
{
    const auto keep = settings;
    *this = FrameInputs{};
    settings = keep;
}

void FrameInputs::beginFrame()
{
    decided_ = false;
    frameDiscontinuity_ = false;
    putElsewhere_ = false;
    ownerJumped_ = false;
    light_ = {};
    for (auto& entry : views_)
    {
        entry.sampled = false;
        entry.cut = false;
    }
}

auto FrameInputs::view(NameId name) -> View&
{
    for (auto& entry : views_)
        if (entry.name == name) return entry;
    views_.push_back(View{name});
    return views_.back();
}

void FrameInputs::setCamera(const char* name, const CameraSample& sample)
{
    if (name) setCamera(sharedName(name), sample);
}

void FrameInputs::setCamera(NameId name, const CameraSample& sample)
{
    if (!name) return; // a refused name is no view
    auto& entry = view(name);
    entry.sample = sample;
    entry.sampled = true;
}

void FrameInputs::setOwner(const HostTransform& transform, std::uint64_t parentIdentity)
{
    owner_ = transform;
    parent_ = parentIdentity;
    hasOwner_ = true;
}

void FrameInputs::reportDiscontinuity(std::int32_t kind)
{
    gameReported_ = true;
    gameKind_ = std::max<std::int32_t>(0, kind);
}

void FrameInputs::reportDiscontinuity(const HostTransform& previous, const HostTransform& next, std::int32_t kind)
{
    queue(previous, next, std::max<std::int32_t>(0, kind));
}

auto FrameInputs::cut(NameId name) const noexcept -> bool
{
    for (const auto& entry : views_)
        if (entry.name == name) return entry.cut;
    return false;
}

// Several reports before one publish keep the first previous transform and the latest next transform and kind.
void FrameInputs::queue(const HostTransform& previous, const HostTransform& next, std::int32_t kind)
{
    if (!report_.pending) report_.previous = previous;
    report_.next = next;
    report_.kind = kind;
    report_.pending = true;
}

// Once per frame: game reports, then owner jumps, then camera cuts, against the last frame. The first frame only
// primes the detection.
void FrameInputs::decide(double unitsPerMetre)
{
    if (decided_) return;
    decided_ = true;
    if (gameReported_)
    {
        const auto& next = hasOwner_ ? owner_ : lastOwner_;
        queue(primed_ ? lastOwner_ : next, next, gameKind_);
        gameReported_ = false;
    }
    putElsewhere_ = report_.pending;
    if (hasOwner_ && primed_)
    {
        const auto teleported = settings.teleportDistance > 0 && distance(owner_, lastOwner_) / unitsPerMetre > settings.teleportDistance;
        putElsewhere_ = putElsewhere_ || teleported;
        // A reattach wins over a teleport found in the same frame.
        if (settings.detectReattach && parent_ != lastParent_)
            queue(lastOwner_, owner_, static_cast<std::int32_t>(DiscontinuityKind::Reattach));
        else if (teleported)
            queue(lastOwner_, owner_, static_cast<std::int32_t>(DiscontinuityKind::Teleport));
    }
    // A cut of the camera is a discontinuity too, but the owner stays where it is.
    ownerJumped_ = report_.pending;
    for (auto& entry : views_)
    {
        const auto valid = entry.sampled && entry.sample.valid;
        entry.cut = valid && (entry.sample.engineCut ||
            (entry.hasLast && entry.sample.camera && entry.lastCamera && entry.sample.camera != entry.lastCamera) ||
            (settings.cameraCutDistance > 0 && entry.hasLast &&
                distance(entry.sample.transform, entry.last) / unitsPerMetre > settings.cameraCutDistance));
        if (entry.cut && entry.hasLast && settings.cameraCutDiscontinuity && entry.name == kLbGameViewId && primed_)
            queue(entry.last, entry.sample.transform, static_cast<std::int32_t>(DiscontinuityKind::CameraCut));
        entry.hasLast = valid;
        if (valid)
        {
            entry.last = entry.sample.transform;
            entry.lastCamera = entry.sample.camera;
        }
    }
    if (hasOwner_)
    {
        primed_ = true;
        lastOwner_ = owner_;
        lastParent_ = parent_;
    }
    frameDiscontinuity_ = report_.pending;
    report_.pending = false;
}

auto FrameInputs::publish(SpawnableHost& host) -> Result
{
    const auto units = unitsPerMetre(host);
    decide(units);
    const auto& ports = host.frameInputPorts();
    if (ports.result != Result::Ok) return ports.result;
    for (const auto& port : ports.cameras)
    {
        const View* entry = nullptr;
        for (const auto& candidate : views_)
            if (candidate.sampled && candidate.name == ports.viewIds[port.view]) entry = &candidate;
        const auto valid = entry && entry->sample.valid;
        auto result = Result::Ok;
        if (port.value == FrameInputPorts::CameraValue::Matrix)
        {
            auto lanes = std::array<double, 16>{};
            if (valid && (result = effectLanes(host, entry->sample.transform, lanes)) != Result::Ok) return result;
            result = host.setGamePropertyAt(port.port, lanes.data(), lanes.size());
        }
        else if (port.value == FrameInputPorts::CameraValue::Projection)
        {
            // #124: lengths in metres; mode 1 (orthographic) carries a height, mode 0 a vertical angle.
            auto values = std::array<double, 4>{};
            if (valid)
            {
                const auto& lens = entry->sample.projection;
                values = {lens[0], lens[0] == 1 ? lens[1] / units : lens[1], lens[2], lens[3] / units};
            }
            result = host.setGamePropertyAt(port.port, values.data(), values.size());
        }
        else
        {
            const auto value = (port.value == FrameInputPorts::CameraValue::Valid ? valid : valid && entry->cut) ? 1.0 : 0.0;
            result = host.setGamePropertyAt(port.port, &value, 1);
        }
        if (result != Result::Ok) return result;
    }

    if (needsLight(host))
    {
        auto direction = std::array<double, 3>{}, color = std::array<double, 3>{};
        lightValues(host, light_, direction, color);
        auto result = ports.lightDirection != FrameInputPorts::kLbNoPort ? host.setGamePropertyAt(ports.lightDirection, direction.data(), 3) : Result::Ok;
        if (result == Result::Ok && ports.lightColor != FrameInputPorts::kLbNoPort) result = host.setGamePropertyAt(ports.lightColor, color.data(), 3);
        if (result != Result::Ok) return result;
    }

    // #165: for the bones that give their velocity. An owner that is no transform moves nobody.
    if (hasOwner_) (void)host.setBoneOwner(owner_.data(), ownerJumped_);
    if (hasOwner_ && ports.owner)
    {
        const auto result = host.setOwnerMatrix(owner_.data(), owner_.size());
        // A forced root no longer reads inputs; without an Owner Matrix port the host still keeps the owner for the
        // Post Process falloffs and answers NodeNotFound.
        if (result != Result::Ok && result != Result::NotReady && result != Result::NodeNotFound) return result;
    }

    if (frameDiscontinuity_)
    {
        auto lanes = std::array<double, 16>{};
        const auto kindValue = static_cast<double>(report_.kind);
        auto result = ports.kind != FrameInputPorts::kLbNoPort ? host.setGamePropertyAt(ports.kind, &kindValue, 1) : Result::Ok;
        if (result == Result::Ok && ports.previous != FrameInputPorts::kLbNoPort && (result = effectLanes(host, report_.previous, lanes)) == Result::Ok)
            result = host.setGamePropertyAt(ports.previous, lanes.data(), lanes.size());
        if (result == Result::Ok && ports.next != FrameInputPorts::kLbNoPort && (result = effectLanes(host, report_.next, lanes)) == Result::Ok)
            result = host.setGamePropertyAt(ports.next, lanes.data(), lanes.size());
        if (result != Result::Ok) return result;
    }
    const auto flagValue = frameDiscontinuity_ ? 1.0 : 0.0;
    return ports.flag != FrameInputPorts::kLbNoPort ? host.setGamePropertyAt(ports.flag, &flagValue, 1) : Result::Ok;
}

auto emissionWindow(double stepStart, double scopeStart, double now, double end) noexcept -> EmissionWindow
{
    const auto previous = std::max(stepStart, scopeStart);
    auto window = EmissionWindow{};
    window.open = previous < end;
    window.seconds = window.open ? std::max(0.0, std::min(now, end) - previous) : 0.0;
    return window;
}

auto scopeEmissionWindow(const SpawnableHost& host, const SpawnableScope& scope, double stepStart, double scopeStart,
    double now, EmissionWindow& out) -> Result
{
    auto end = 0.0;
    auto result = host.scopeEmissionEnd(scope, end);
    // A released child whose Stop is still queued has already ended.
    if (result == Result::InvalidHandle && scope.kind == SpawnableScopeKind::Instance)
    {
        end = -std::numeric_limits<double>::infinity();
        result = Result::Ok;
    }
    if (result != Result::Ok) return result;
    if (std::isnan(end)) return Result::InvalidArgument;
    out = emissionWindow(stepStart, scopeStart, now, end);
    return Result::Ok;
}

} // namespace liberafx::host
