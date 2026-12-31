#pragma once

// #302 (docs/design/project-renderers.md) what a project's own renderer draws in one frame. Core reads the living particles
// of one draw (draw::Kind::Project, #150 Light and #556 RadialBlur) in one scope instance, runs the renderer's Render Graph with the Draw Matrix, the
// camera, the quality and the Finish State, sorts, converts to the host's axes and units and measures the box. Every engine
// and the C ABI use this one builder, so the project's drawing code gets the same numbers everywhere.
//
// LIFETIME: the arrays belong to the frame. They are valid until the next update, clear or the frame's end, and an engine
// hands them to the project's code for the duration of one call only: copy what must live longer.

#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {
class SpawnableHost;
struct SpawnableScope;
}

namespace liberafx::draw {

// Checked before a frame reserves memory. Values: particles x numbers per particle.
inline constexpr std::size_t kLbMaxRendererFrameParticles = 1'000'000; // a CPU Particle system's largest capacity
inline constexpr std::size_t kLbMaxRendererFrameValues = std::size_t{1} << 25;

// Whether count particles of stride numbers may be read (both limits; no overflow).
inline constexpr auto rendererFrameFits(std::size_t count, std::size_t stride) noexcept -> bool
{
    return count <= kLbMaxRendererFrameParticles && (stride == 0 || count <= kLbMaxRendererFrameValues / stride);
}

// The host's side of one frame. All in host axes and units, row-major with column vectors. Null = not known: without a
// camera the Render Graph sees one at the instance's origin that looks along effect Z; without an owner a Fixed box has no
// place and hasBounds is false.
struct RendererFrameView final {
    const double* cameraToWorld = nullptr; // 16: columns Right, Up, Forward, Position (renderViewFromHost)
    const double* projection = nullptr;    // 4: renderProjectionFromHost; given together with cameraToWorld
    const double* ownerToWorld = nullptr;  // 16: the frame of a Fixed box (docs/design/bounds.md)
};

class LIBERA_RUNTIME_CORE_API RendererFrame final {
public:
    // InvalidArgument unless the draw is of kind Project, Light or RadialBlur. The frame keeps what it needs of the draw.
    static Result create(const Draw& draw, std::unique_ptr<RendererFrame>& out) noexcept;
    ~RendererFrame();
    RendererFrame(const RendererFrame&) = delete;
    auto operator=(const RendererFrame&) -> RendererFrame& = delete;

    // Owner thread, between advances. On failure the frame is empty (count 0). InsufficientWork: over the limits above.
    Result update(SpawnableHost& host, const SpawnableScope& scope, const RendererFrameView& view = {}) noexcept;
    // Nothing may be seen this frame (hidden, or its LOD band is off): count 0. Memory is kept.
    void clear() noexcept;

    std::size_t count() const noexcept { return count_; }
    // The instance's origin in the host's world. Positions are relative to it, so a float holds them far from the world's zero.
    const std::array<double, 3>& origin() const noexcept { return origin_; }

    // One column per output of the Render Graph, count x width floats tightly packed: Position relative to origin(), Length
    // and Vector in host units, Direction turned only, every other output as it is. In drawing order when the draw has a
    // Sort Mode, else in the order of the simulation.
    std::size_t columnCount() const noexcept;
    const RenderGraphOutput* columnInfo(std::size_t index) const noexcept;
    const float* columnValues(std::size_t index) const noexcept; // null when count is 0
    std::ptrdiff_t findColumn(std::string_view id) const noexcept; // -1 without it

    // In the same order: the particle's id (to follow it from frame to frame), age and life in seconds.
    const std::uint64_t* ids() const noexcept { return count_ ? ids_.data() : nullptr; }
    const float* ages() const noexcept { return count_ ? ages_.data() : nullptr; }
    const float* lives() const noexcept { return count_ ? lives_.data() : nullptr; }

    // The Draw Matrix in the host's world, origin added; the origin's translation without one. The camera only when the
    // draw depends on it (Draw::viewDependent) and the host gave one.
    const std::array<double, 16>& drawMatrix() const noexcept { return drawMatrix_; }
    bool hasCamera() const noexcept { return hasCamera_; }
    const std::array<double, 16>& camera() const noexcept { return camera_; }
    const std::array<double, 4>& projection() const noexcept { return projection_; }

    // Host units, relative to origin(). Fixed and Camera: the card's box. Auto: the box of the positions grown by the
    // card's padding; it does not know how large the project's code draws. False: nothing to measure.
    bool hasBounds() const noexcept { return hasBounds_; }
    const std::array<double, 3>& boundsMin() const noexcept { return boundsMin_; }
    const std::array<double, 3>& boundsMax() const noexcept { return boundsMax_; }

private:
    struct Source;
    explicit RendererFrame(std::unique_ptr<Source> source) noexcept;
    Result read(SpawnableHost& host, const SpawnableScope& scope, const RendererFrameView& view);
    void measure(SpawnableHost& host, const RendererFrameView& view) noexcept;

    std::unique_ptr<Source> source_;
    std::size_t count_ = 0;
    std::vector<float> values_, ages_, lives_;
    std::vector<std::uint64_t> ids_;
    std::array<double, 3> origin_{}, boundsMin_{}, boundsMax_{};
    std::array<double, 16> drawMatrix_{}, camera_{};
    std::array<double, 4> projection_{};
    bool hasCamera_ = false, hasBounds_ = false;
};

} // namespace liberafx::draw
