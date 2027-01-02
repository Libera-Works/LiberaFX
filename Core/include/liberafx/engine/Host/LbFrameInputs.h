#pragma once

// #139 the per-frame rules every adapter shared by copy (docs/design/custom-engine-core.md, camera-views.md,
// sort-order.md): camera views (__LFX_CAMERA*), the light of the scene (__LFX_LIGHT_*), the Owner Matrix, owner discontinuities (__LFX_DISCONTINUITY*), the
// QueueRejected retry and the GPU emission window. The adapter samples its engine (cameras, owner transform, parent
// identity) and Core decides what the package sees. One FrameInputs per playing effect, used on its owner thread.
//
// Transforms here are host transforms: row-major 4x4 with column vectors (columns Right, Up, Forward, Position), in
// host axes and host units, unscaled for cameras. Core converts them with the host's CoordinateBasis.

#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Host/LbSceneLight.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Math/LbSharedName.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::host {

using HostTransform = std::array<double, 16>;

inline constexpr const char* kLbGameView = "Game";
inline constexpr auto kLbGameViewId = NameId{kLbGameView}; // LbSharedName.cpp registers it before any other name (#593)
// The Core contract for QueueRejected (LiberaFX.h): drain events and advance again at the same time.
inline constexpr int kLbQueueRejectedRetries = 16;

enum class DiscontinuityKind : std::int32_t { Reattach = -1, Teleport = -2, CameraCut = -3 };

struct CameraSample final {
    bool valid = false;
    HostTransform transform{};
    // mode (0 perspective, 1 orthographic), vertical field of view in radians or orthographic height in host units,
    // aspect (width / height), near plane in host units.
    std::array<double, 4> projection{};
    // The engine itself reported a camera cut this frame. Core adds the distance rule and another camera.
    bool engineCut = false;
    std::uint64_t camera = 0; // which camera of the engine this is: another one than in the last frame is a cut (#647); 0: not known
};

struct FrameInputSettings final {
    double cameraCutDistance = 10; // metres a view's camera may move in one frame before it counts as a cut; 0 off
    double teleportDistance = 0;   // metres the owner may move in one frame before it counts as a teleport; 0 off
    bool detectReattach = true;    // a new parent identity is a discontinuity
    bool cameraCutDiscontinuity = true; // a Game view cut is also an owner discontinuity (-3)
};

// #394: the reserved ports of a package, found once when its host is made: most effects read none of them, and the
// others need no look at every name in every frame. The names are those of the host's package.
struct FrameInputPorts final {
    static constexpr std::uint32_t kLbNoPort = 0xffffffffu; // else the index in the package's gameIoPorts (#593)
    enum class CameraValue : std::uint8_t { Matrix, Projection, Valid, Cut };
    struct CameraPort final {
        std::uint32_t port = kLbNoPort;
        std::uint32_t view = 0; // in views
        CameraValue value = CameraValue::Matrix;
    };
    Result camerasResult = Result::Ok; // InvalidBinary: a reserved port has the wrong kind or width
    Result result = Result::Ok;        // the same with the discontinuity ports
    std::vector<std::string> views;    // Game first
    std::vector<NameId> viewIds;       // the shared names of views (#593)
    std::vector<CameraPort> cameras;
    std::uint32_t flag = kLbNoPort;
    std::uint32_t kind = kLbNoPort;
    std::uint32_t previous = kLbNoPort;
    std::uint32_t next = kLbNoPort;
    std::uint32_t lightDirection = kLbNoPort; // #529, 3 wide
    std::uint32_t lightColor = kLbNoPort;     // #529, 3 wide
    bool owner = false; // an Owner Matrix port, or post process values measured from the owner

    LIBERA_RUNTIME_CORE_API static auto of(const SpawnablePackage& package) -> FrameInputPorts;
};

class LIBERA_RUNTIME_CORE_API FrameInputs final {
public:
    // The views whose cameras the package reads (Game first when read), from its __LFX_CAMERA* ports. Empty: the
    // adapter need not sample cameras. InvalidBinary when a reserved port has the wrong kind or width.
    static auto cameraViews(const SpawnableHost& host, std::vector<std::string>& views) -> Result;
    // The Game view's camera changes something: the package reads it, or its cuts through an owner discontinuity. False: the
    // adapter need not look for the camera (#394).
    static auto needsGameCamera(const SpawnableHost& host) -> bool;
    // The package reads the owner transform (an Owner Matrix port, or post process values measured from it).
    static auto needsOwner(const SpawnableHost& host) -> bool;
    // #529: the package reads the light of the scene. False: the adapter need not look for it.
    static auto needsLight(const SpawnableHost& host) -> bool;

    FrameInputSettings settings;

    // Forget everything (a new playback): the next frame only primes the detection.
    void reset();
    // Start a new frame. Publishing twice in one frame (for example after a shared queue refused it) writes the same
    // values both times, cuts and discontinuities included.
    void beginFrame();
    // Give the Game view in every frame in which needsGameCamera says so, even when cameraViews does not list it: its cuts are
    // owner discontinuities. A view not set this frame reads as no camera.
    // #593: `view` is a shared name (LbSharedName.h); the call by text registers it, with a lock.
    void setCamera(NameId view, const CameraSample& sample);
    void setCamera(const char* view, const CameraSample& sample);
    // The owner's world transform (scale kept) and the identity of what it is attached to, which changes too when that one is
    // attached to something else (#647): a weapon that goes from the hand to the back takes its effect along.
    void setOwner(const HostTransform& transform, std::uint64_t parentIdentity);
    // #529: the scene's main light, `towards` in host axes, in every frame in which needsLight says so. Without it, and when the scene has
    // none or it is not known: Color 0 0 0 and Direction 0 1 0 (straight up), the same in every engine.
    void setLight(const SceneLight& light);
    // The game reported a discontinuity (kind >= 0; negative values are clamped to 0): the owner jumped from where
    // it was last frame to where setOwner puts it this frame.
    void reportDiscontinuity(std::int32_t kind);
    // The same with the transforms given (host transforms, as setOwner).
    void reportDiscontinuity(const HostTransform& previous, const HostTransform& next, std::int32_t kind);
    // Merging: several reports before one publish keep the first previous transform and the latest next transform
    // and kind, in the order game reports, then reattach or teleport, then the Game view's camera cut.

    // Writes the camera views, the Owner Matrix (when the package reads it) and the discontinuity ports. Call after
    // the setters and before advance.
    auto publish(SpawnableHost& host) -> Result;

    // What this frame decided (for adapters that mirror it, and tests).
    auto cut(NameId view) const noexcept -> bool;
    auto discontinuityPublished() const noexcept -> bool { return frameDiscontinuity_; }
    auto discontinuityKind() const noexcept -> std::int32_t { return report_.kind; }
    // #573: the game put the owner somewhere else in this frame: it said so, or the distance is one that it calls a teleport. Nothing that is
    // drawn has moved then. Not when the owner only got another parent. The kind does not say it: a camera's cut in the same frame is the later one.
    auto putElsewhere() const noexcept -> bool { return putElsewhere_; }

private:
    struct View final {
        NameId name;
        CameraSample sample;
        bool sampled = false;     // set this frame
        bool hasLast = false;
        HostTransform last{};
        std::uint64_t lastCamera = 0;
        bool cut = false;
    };
    struct Report final {
        bool pending = false;
        std::int32_t kind = 0;
        HostTransform previous{}, next{};
    };
    void decide(double unitsPerMetre);
    void queue(const HostTransform& previous, const HostTransform& next, std::int32_t kind);
    auto view(NameId name) -> View&;

    std::vector<View> views_;
    SceneLight light_{};
    HostTransform owner_{};
    std::uint64_t parent_ = 0;
    bool hasOwner_ = false;
    bool primed_ = false;
    HostTransform lastOwner_{};
    std::uint64_t lastParent_ = 0;
    Report report_;
    bool gameReported_ = false;
    std::int32_t gameKind_ = 0;
    bool decided_ = false;
    bool frameDiscontinuity_ = false;
    bool putElsewhere_ = false;
    bool ownerJumped_ = false; // #165: the discontinuity of this frame is one of the owner
};

// QueueRejected (the event queue is full): drain() the events, then advance again at the same time, at most
// kLbQueueRejectedRetries times. result is the first advance's answer (a shared frame already advanced). drain() returns
// false to stop retrying (for example when the playback went away while handling events).
template <typename Drain>
auto retryQueueRejected(SpawnableHost& host, double time, double delta, Result result, Drain&& drain) -> Result
{
    for (auto attempt = 0; result == Result::QueueRejected && attempt < kLbQueueRejectedRetries; ++attempt)
    {
        if (!drain()) return result;
        result = host.advance(time, delta);
    }
    return result;
}
// Advances once, with the QueueRejected retry.
template <typename Drain>
auto advanceRetrying(SpawnableHost& host, double time, double delta, Drain&& drain) -> Result
{
    return retryQueueRejected(host, time, delta, host.advance(time, delta), drain);
}

// One frame in the order every adapter needs (#139): the inputs set since beginFrame are published, the host advances
// (with the QueueRejected retry), and drain() hands the frame's events to the engine. drain() is called after every
// QueueRejected and once after the advance; it returns false to stop (the playback went away). A failed publish does
// not advance.
template <typename Drain>
auto advanceFrame(SpawnableHost& host, FrameInputs& inputs, double time, double delta, Drain&& drain) -> Result
{
    if (const auto published = inputs.publish(host); published != Result::Ok) return published;
    const auto result = advanceRetrying(host, time, delta, drain);
    if (result == Result::Ok) drain();
    return result;
}

// The GPU emission window of one scope for the step that ends at now (#128 emission end, the rule every adapter
// shared): births are limited to the part of [max(stepStart, scopeStart), now] before end. open is false once the
// step starts at or after end; then the scope samples no emission inputs and its pending bursts are dropped.
struct EmissionWindow final {
    bool open = false;
    double seconds = 0;
};
LIBERA_RUNTIME_CORE_API auto emissionWindow(double stepStart, double scopeStart, double now, double end) noexcept
    -> EmissionWindow;
// Reads scope's emission end from the host: a released child (InvalidHandle) has already ended.
LIBERA_RUNTIME_CORE_API auto scopeEmissionWindow(const SpawnableHost& host, const SpawnableScope& scope,
    double stepStart, double scopeStart, double now, EmissionWindow& out) -> Result;

} // namespace liberafx::host
