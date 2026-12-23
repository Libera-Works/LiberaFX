#pragma once

// #150 (docs/design/light-renderer.md) the lights of one Light Renderer card in one scope instance: which particles are
// lights this frame, and how strong. Every engine, the C ABI and the tests use this one list, so an effect lights its
// surroundings alike everywhere.
// A light that takes the place of a stronger or weaker one fades in; a birth, a death and a particle that is dark for a
// while are not faded, because the particle's own colour does that.
// The rule keeps a state (who was chosen), but it is drawing only: the simulation, signals and replays never see it.

#include "liberafx/engine/Renderer/LbRendererFrame.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace liberafx::draw {

inline constexpr double kLbLightStay = 1.25;           // a chosen light stays until another is this many times stronger
inline constexpr double kLbLightChangeSeconds = 0.1;   // the old light fades out in the first half, the new one in in the second

// One light. The colour is linear and has brightness, alpha and the fade in it: 1 lights a white matte surface that faces
// the light from one metre to white. Radius and place are in host units.
struct Light final {
    std::uint32_t slot = 0; // 0 .. maximum - 1: a light keeps it, so an engine ties its object to it
    std::array<double, 3> position{}; // the host's world
    float radius = 0;
    std::array<float, 3> color{};
    std::uint64_t particle = 0; // its id
};

// What a particle offers. Core's frame gives these arrays (RendererFrame); the tests give their own.
struct LightCandidates final {
    std::size_t count = 0;
    const std::uint64_t* ids = nullptr;
    const float* positions = nullptr;  // 3 each, relative to origin
    const float* colors = nullptr;     // 4 each
    const float* brightness = nullptr; // 1 each
    const float* radii = nullptr;      // 1 each
    std::array<double, 3> origin{};
};

// The light that arrives at distance d, and 0 from radius on: (1 - (d / radius)^4)^2 / max(d, minimum)^2, d in metres.
LIBERA_RUNTIME_CORE_API auto lightFalloff(double d, double radius, double minimum) noexcept -> double;

// Which candidates are lights. Score = luminance x brightness x alpha x radius^2; equal scores: the lower id.
class LIBERA_RUNTIME_CORE_API LightSelection final {
public:
    explicit LightSelection(std::uint32_t maximum); // clamped to 1 .. kLbMaxLights

    // time: the effect's, in seconds. A time that goes back starts again. The same time twice changes nothing.
    void update(const LightCandidates& candidates, double time);
    // Fake lights: every candidate that gives light, without choosing or fading; of more than kLbMaxLights the strongest.
    // A slot is then only the place in the list.
    void takeAll(const LightCandidates& candidates);
    void clear() noexcept;
    auto maximum() const noexcept -> std::uint32_t { return static_cast<std::uint32_t>(slots_.size()); }
    auto lights() const noexcept -> const std::vector<Light>& { return lights_; } // by slot, ascending; no dark ones

private:
    struct Slot final {
        std::uint64_t particle = 0; // 0: free
        double fade = 0;
        bool leaving = false;
    };
    struct Scored final {
        std::uint64_t id = 0;
        double score = 0;     // with the bonus of a light that is on
        std::uint32_t index = 0;
        std::int32_t slot = -1;
    };
    std::vector<Slot> slots_;
    std::vector<Scored> scored_;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> held_; // particle -> slot, sorted
    std::vector<double> spare_;                                 // per slot: seconds left after the old light went out
    std::vector<std::int32_t> ranks_;                           // per slot: its place in scored_, or -1
    std::vector<std::uint64_t> waiting_;                        // bright last time, but without a slot; sorted
    std::vector<Light> lights_;
    double time_ = 0;
    bool started_ = false;
};

// The card's lights, from the living particles of its draw.
class LIBERA_RUNTIME_CORE_API LightFrame final {
public:
    // InvalidArgument unless the draw is of kind Light.
    static Result create(const Draw& draw, std::unique_ptr<LightFrame>& out) noexcept;

    // Owner thread, between advances. On failure there are no lights. all: takeAll, for an engine that draws fake lights.
    Result update(SpawnableHost& host, const SpawnableScope& scope, const RendererFrameView& view = {}, bool all = false) noexcept;
    // Nothing may be seen this frame. The next update starts again: lights are on at once.
    void clear() noexcept;
    auto lights() const noexcept -> const std::vector<Light>& { return selection_.lights(); }
    auto maximum() const noexcept -> std::uint32_t { return selection_.maximum(); }
    // Where the draw stands in the host's world (its Draw Matrix), for its LOD distance.
    auto place() const noexcept -> std::array<double, 3>
    {
        const auto& matrix = frame_->drawMatrix();
        return {matrix[3], matrix[7], matrix[11]};
    }

private:
    LightFrame(std::unique_ptr<RendererFrame> frame, std::uint32_t maximum) : frame_(std::move(frame)), selection_(maximum) {}
    std::unique_ptr<RendererFrame> frame_;
    LightSelection selection_;
    std::array<std::size_t, 4> columns_{}; // position, color, brightness, radius
};

} // namespace liberafx::draw
