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
#include <string>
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
    // The same colour as an engine's own light wants it: a colour whose strongest channel is 1, and the strength at one host unit.
    std::array<float, 3> tint{};
    float strength = 0;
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
    const double* scores = nullptr;    // 1 each: how much each matters, 0 for none; null: by what it gives (LightSelection)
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

// The rows that a GPU Light Renderer's Render Graph wrote, read back (#150): count particles of stride floats, a dead one zero.
struct LightRows final {
    const float* values = nullptr;
    std::size_t count = 0, stride = 0;
    std::array<std::size_t, 4> slots{};    // position 3, color 4, brightness 1, radius 1
    std::array<double, 12> toWorld{};      // the rows' space to the host's world: three rows, the place in the fourth column
    double unitsPerMetre = 1;              // host units in a metre of the rows, for the radius
    double time = 0;                       // the effect's, in seconds, when the rows were asked for
};

// The engine lights of a GPU Light Renderer. A particle is known by its slot: one that is born in the slot of one that has
// just died keeps its light.
class LIBERA_RUNTIME_CORE_API LightRowSelection final {
public:
    explicit LightRowSelection(std::uint32_t maximum) : selection_(maximum) {}
    // all: LightSelection::takeAll.
    void update(const LightRows& rows, bool all = false);
    void clear() noexcept { selection_.clear(); }
    auto lights() const noexcept -> const std::vector<Light>& { return selection_.lights(); }

private:
    LightSelection selection_;
    std::vector<std::uint64_t> ids_;
    std::vector<float> positions_, colors_, brightness_, radii_;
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

// Where a card puts its lights for what LIBERA FX lights itself (LbWorldLights.h).
class LIBERA_RUNTIME_CORE_API CardLights final {
public:
    CardLights();
    ~CardLights();
    CardLights(const CardLights&) = delete;
    auto operator=(const CardLights&) -> CardLights& = delete;
    auto wanted(std::uint64_t world) const noexcept -> bool;
    // tint, strength, position and radius are read. Does nothing while nobody reads that world.
    void publish(std::uint64_t world, std::uint64_t play, const std::vector<Light>& lights);
    void withdraw() noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

// #574 what one Light Renderer card shows now, for CPU and GPU particles: the one place that decides between fake lights, engine
// lights instead of them, and none. The engine says what it can and draws the answer.
enum class LightMode : std::uint32_t { None = 0, Fake = 1, Engine = 2 };

struct LightCardInput final {
    bool visible = true;             // some camera's LOD band draws the card, and nothing hides the effect
    const char* noFake = nullptr;    // why this renderer cannot draw fake lights; null: it can
    double unitsPerMetre = 1;        // host units in a metre
    RendererFrameView view{};        // CPU particles: of a Render Graph that reads the camera
    // GPU particles: the rows that came back since the last call, and the ticket of the call that asked for them.
    const LightRows* rows = nullptr;
    std::uint64_t ticket = 0;
    std::uint64_t world = 0;         // LbWorldLights.h: the smoke of this world may take the lights; 0: none
    std::uint64_t play = 0;          // a number for the effect that plays: a fire leaves out the lights of its own; 0: not known
};

class LIBERA_RUNTIME_CORE_API LightCard final {
public:
    // CPU particles or a Direct Draw. InvalidArgument unless the draw is of kind Light.
    static Result create(const Draw& draw, std::unique_ptr<LightCard>& out) noexcept;
    // GPU particles.
    static Result create(const LightSettings& settings, std::unique_ptr<LightCard>& out) noexcept;

    // Once per frame on the owner thread. CPU particles: between advances. On failure there are no lights.
    Result update(SpawnableHost& host, const SpawnableScope& scope, const LightCardInput& input) noexcept;
    Result update(const LightCardInput& input) noexcept;

    // Nothing may be seen, as an update that is not visible; for an engine that has no host to give just then.
    void hide() noexcept;

    auto mode() const noexcept -> LightMode { return mode_; }
    // CPU particles: what to draw. GPU particles: the engine lights; fake ones are drawn from the rows on the GPU.
    auto lights() const noexcept -> const std::vector<Light>& { return lights_; }
    // GPU particles whose lights somebody needs on the CPU, as engine lights or for the smoke of its world: read the rows of this frame
    // back, and give them with this ticket. 0: not needed. Rows that were asked for before the lights went out are left out.
    auto ticket() const noexcept -> std::uint64_t { return rows_ && (mode_ == LightMode::Engine || (mode_ == LightMode::Fake && shared_)) ? ticket_ : 0; }
    // For the log, only after the update in which a reason first made engine lights of fake ones; else null.
    auto notice() const noexcept -> const char* { return notice_.empty() ? nullptr : notice_.c_str(); }
    auto maximum() const noexcept -> std::uint32_t { return maximum_; }
    // As LightFrame::place; CPU particles only.
    auto place() const noexcept -> std::array<double, 3> { return frame_ ? frame_->place() : std::array<double, 3>{}; }

private:
    explicit LightCard(const LightSettings& settings) : maximum_(settings.maximum), type_(settings.type) {}
    void decide(const LightCardInput& input);
    void clear() noexcept;
    static void take(const std::vector<Light>& from, double unitsPerMetre, std::vector<Light>& to);
    std::unique_ptr<LightFrame> frame_;         // CPU particles
    std::unique_ptr<LightRowSelection> rows_;   // GPU particles
    std::vector<Light> lights_;
    std::vector<Light> fakes_;                  // GPU particles: the fake lights that the smoke of the world takes
    CardLights world_;
    std::string notice_;
    std::uint64_t ticket_ = 1, oldest_ = 1;
    std::uint32_t maximum_ = 0;
    LightType type_ = LightType::Fake;
    LightMode mode_ = LightMode::None;
    bool shared_ = false;                       // GPU particles with fake lights that somebody reads
};

} // namespace liberafx::draw
