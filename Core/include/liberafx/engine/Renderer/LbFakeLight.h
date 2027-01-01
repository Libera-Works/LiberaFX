#pragma once

// #150, #574 the arithmetic of the fake lights of one camera (docs/design/light-renderer.md section 7): how large their sum is, which
// lights are in the buffer, and the constants of the passes (Core/Shared/Shaders/FakeLight). Every engine draws the passes itself.

#include "liberafx/Numbers.h"
#include "liberafx/engine/Renderer/LbLights.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::draw {

inline constexpr std::uint32_t kLbFakeLightSmallest = 4; // the sum has at least 1/4 of the width and height

// n: the sum has 1/n of the width and height of the picture, 1 to kLbFakeLightSmallest; 0: the resolution is refused.
// resolution: the wanted ratio; the nearest whole step is taken, of two equally near ones the larger sum. 0 is automatic:
// about 540 lines, from the pixels that the camera really renders. previous: the n that this camera has now, or 0; an
// automatic n only changes when the size is clearly past the limit, so a render size that moves does not switch it to and fro.
LIBERA_RUNTIME_CORE_API auto fakeLightStep(double resolution, std::uint32_t width, std::uint32_t height, std::uint32_t previous) noexcept
    -> std::uint32_t;

inline constexpr std::uint32_t kLbFakeLightVertices = 240;  // of one light's ball (FakeLight.lsl, LightVertexMain)
// Nearer than this, in metres, a light is not brighter. Each light brings its own in host units: effects may differ in their units.
inline constexpr double kLbFakeLightNearest = 0.2;
inline constexpr std::uint32_t kLbFakeLightRowFloats = 8;   // of one light (FakeLight.shader.json, Lights)
inline constexpr std::uint32_t kLbMaxCameraLights = 65536;  // of all cards that one camera sees: 2 MB

// One light in camera space. False: its ball does not reach in front of the camera's plane.
LIBERA_RUNTIME_CORE_API auto fakeLightRow(const Light& light, const std::array<double, 12>& toCamera, double unitsPerMetre,
    std::array<float, kLbFakeLightRowFloats>& row) noexcept -> bool;

// Adds the lights of a card behind the rows of a camera. A light whose ball does not reach in front of the camera's plane is left out,
// for a perspective and an orthographic camera alike (as the GPU does with its rows, FakeLightRows.lsl), and so is what is more than
// kLbMaxCameraLights. toCamera: host world to camera space, x right, y up, z forward; three rows, the place in the fourth column.
// limit: becomes true when the limit left something out.
LIBERA_RUNTIME_CORE_API void addFakeLights(const Light* lights, std::size_t count, const std::array<double, 12>& toCamera,
    double unitsPerMetre, std::vector<float>& rows, bool& limit);

// How many lights the buffer of a camera holds: those from the CPU, and room for the particles of its GPU cards, not more than
// kLbMaxCameraLights together.
LIBERA_RUNTIME_CORE_API auto fakeLightRoom(std::uint32_t cpuLights, std::uint64_t gpuParticles, bool& limit) noexcept -> std::uint32_t;

// The line for the log when a camera first reached the limit: once in a process, else null.
LIBERA_RUNTIME_CORE_API auto fakeLightNotice(bool limit) noexcept -> const char*;

struct FakeLightView final {
    std::uint32_t width = 0, height = 0; // the picture
    std::uint32_t step = 1;              // fakeLightStep
    bool orthographic = false;
    // Place in the picture, -1 to 1: scale * xy / distance + shift; orthographic: without the distance.
    std::array<double, 2> scale{}, shift{};
    bool flipped = false;                // the picture's rows count against that y
    // Depth as it is stored: x + y / distance; orthographic: x + y * distance.
    std::array<double, 2> depth{};
    std::array<std::uint32_t, 2> first{}; // the first pixel of the view in the depth
    bool engineNormals = false;
    float pictureLight = 1;              // what the picture stores for 1.0 of light
    float clipUp = 1;                    // -1: clip y points up while uv y points down
};

struct FakeLightConstants final { // FakeLight.shader.json, constants
    std::array<float, 4> screen{}, sum{}, unproject{}, depthRead{}, options{};
};
static_assert(sizeof(FakeLightConstants) == 20 * sizeof(float));

// Pixels of the sum along one side.
constexpr auto fakeLightSide(std::uint32_t pixels, std::uint32_t step) noexcept -> std::uint32_t { return (pixels + step - 1) / step; }
LIBERA_RUNTIME_CORE_API auto fakeLightConstants(const FakeLightView& view) noexcept -> FakeLightConstants;

// scale, shift, depth and orthographic from the camera's projection: camera space (x right, y up, z forward) to clip space with the depth as it is
// stored (0 to 1), row-major, for column vectors.
LIBERA_RUNTIME_CORE_API void setProjection(FakeLightView& view, const std::array<double, 16>& projection) noexcept;

// What stays of a camera from one picture to the next: how large its sum is. A camera is a number of the engine's, not 0. The drawing thread calls
// next, any thread reads used: a lock.
class FakeLightCameras final
{
public:
    static constexpr auto kLbForgetFrames = std::uint64_t{LIBERA_FAKE_LIGHT_IDLE_FRAMES};

    // Once a picture that has a size. Sets view.step from its width and height. seen: whether the camera sees a light. False: there is nothing to
    // draw. frame counts up; a camera that has not come for 120 frames is forgotten.
    auto next(std::uint64_t camera, std::uint64_t frame, double resolution, bool seen, FakeLightView& view) -> bool
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        cameras_.erase(std::remove_if(cameras_.begin(), cameras_.end(), [&](const auto& item) {
            return (!seen && item.camera == camera) || (frame > item.frame && frame - item.frame > kLbForgetFrames);
        }), cameras_.end());
        if (!seen) return false;
        auto known = std::find_if(cameras_.begin(), cameras_.end(), [&](const auto& item) { return item.camera == camera; });
        if (known == cameras_.end()) known = cameras_.insert(cameras_.end(), Known{camera, frame, 0});
        known->frame = frame;
        known->step = std::max(fakeLightStep(resolution, view.width, view.height, known->step), 1u);
        view.step = known->step;
        return true;
    }

    // The part of the width and height that its last picture used; 0: it saw no light.
    [[nodiscard]] auto used(std::uint64_t camera) const -> double
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        for (const auto& item : cameras_)
            if (item.camera == camera) return 1.0 / item.step;
        return 0;
    }

private:
    struct Known final
    {
        std::uint64_t camera = 0, frame = 0;
        std::uint32_t step = 0;
    };
    mutable std::mutex lock_;
    std::vector<Known> cameras_;
};

} // namespace liberafx::draw
