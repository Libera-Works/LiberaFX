// What the GPU systems of a host do in a frame (docs/design/foundation-2.md section 2.2, step F2; the rules of the records: liberafx/GpuFrame.h).
// Core reads the values of each step itself, from the host that it already owns: births, burst counters, distance, discontinuity, Emitter Delta,
// where births are spread, the matrices, World Fields as the system sees them, the cameras. An engine gets blocks that it uploads.
//
// Who owns what on which thread:
//   the thread of the hosts   GpuSystem and all that it remembers from step to step (births, last Emitter Matrix, burst counter, its time), and the
//                             frame between begin and end
//   who took the frame        the whole frame, to read and to write, until give. It names no memory of a host or a system, so the next step may
//                             be made, or the effect be gone, while a render thread reads it
//   any thread                take, give; the last shared_ptr of a GpuSystem may go on any thread
//   between them              the state of each frame (a lock, held for a few comparisons)
// A frame keeps its memory: one like the last allocates nothing.
#pragma once

#include "liberafx/GpuFrame.h"
#include "liberafx/engine/Gpu/LbGpuEmitterDelta.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Gpu/LbGpuSpawnClock.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {
class SpawnableHost;
}

namespace liberafx::gpu {

// The graphics memory of a scope, as the limit of an effect counts it (LbEffectMemory.h): particles, registers, packets, topologies, the tables
// that are read back, fluids. A sum that does not fit into 64 bits is the largest number, which no limit lets in.
LIBERA_RUNTIME_CORE_API auto programBytes(const gpu_payload::Program& program) noexcept -> std::uint64_t;
LIBERA_RUNTIME_CORE_API auto fluidBytes(const gpu_payload::Fluid2D& fluid) noexcept -> std::uint64_t;
LIBERA_RUNTIME_CORE_API auto fluidBytes(const gpu_payload::Fluid3D& fluid) noexcept -> std::uint64_t;
LIBERA_RUNTIME_CORE_API auto scopeBytes(const gpu_payload::ScopePayload& payload) noexcept -> std::uint64_t;

enum class GpuSystemKind : std::uint32_t { Particles = LIBERA_GPU_SYSTEM_PARTICLES, Fluid2D = LIBERA_GPU_SYSTEM_FLUID2D, Fluid3D = LIBERA_GPU_SYSTEM_FLUID3D };

// A program or a fluid of one instance. It holds the description that the effect's plan holds, and copies nothing of it.
class LIBERA_RUNTIME_CORE_API GpuSystem final
{
public:
    // Null: the payload has no such entry.
    static auto create(std::shared_ptr<const gpu_payload::ScopePayload> payload, GpuSystemKind kind, std::uint32_t index, std::uint64_t user)
        -> std::shared_ptr<GpuSystem>;

    [[nodiscard]] auto kind() const noexcept -> GpuSystemKind { return kind_; }
    [[nodiscard]] auto node() const noexcept -> const gpu_payload::Id& { return *node_; }
    [[nodiscard]] auto bytes() const noexcept -> std::uint64_t { return bytes_; }

    struct Private;
    GpuSystem(const Private& from);

private:
    friend class liberafx::SpawnableHost;

    // Whether the step of a frame in which its time moved by so many seconds runs. A fluid has nothing to show before time moves.
    [[nodiscard]] auto runs(double moved) const noexcept -> bool { return program_ ? now_.births.runs(moved) : moved > 0; }
    // The counter of its bursts stands at `count`, and each trigger gives `each` births. keep: false drops them.
    void burst(double count, double each, bool keep) noexcept;

    // Of the description.
    std::shared_ptr<const gpu_payload::ScopePayload> payload_;
    const GpuSystemKind kind_;
    const std::uint32_t index_;
    const std::uint64_t user_;
    const gpu_payload::Program* program_ = nullptr; // null: a fluid
    const gpu_payload::Id* node_ = nullptr;
    const std::optional<gpu_payload::MatrixRows>* drawMatrix_ = nullptr;
    std::uint64_t bytes_ = 0;
    std::uint32_t order_ = 0; // of a fluid among the fluids of the effect; particles come after all
    std::uint32_t remembers_ = 0;
    bool publishes_ = false, records_ = false; // Point Sets; some of them are events
    bool readsFields_ = true;                  // false: a fluid that no World Field pushes

    // The thread of the host, from step to step.
    struct State {
        gpu_spawn::SpawnClock births;
        LbGpuEmitterDelta emitter;
        double counter = 0; // of its bursts
        double until = -1;  // the effect time up to which it has stepped; below 0: it has not begun
        std::uint32_t seed = 0;
        std::uint64_t snapshots = 0, taken = 0; // of its Point Sets; of the events that it is born of
        bool stopped = false;
        bool rested = false; // the effect stood still while its owner went on: the births of the next step have no way
    };
    State now_, before_; // before_: a frame that fails leaves every system of its host as it was
};

// The frames of one or more hosts, in the order in which they were made.
class LIBERA_RUNTIME_CORE_API GpuFrames final
{
public:
    static constexpr std::size_t kLbMost = 8; // that wait or are taken; two or three are usual

    struct Frame {
        std::vector<LiberaGpuFrameScope> scopes;
        std::vector<LiberaGpuFrameSystem> systems;
        std::vector<LiberaGpuFrameStep> steps;
        std::vector<LiberaGpuFrameTopology> topologies;
        std::vector<LiberaGpuFrameView> views;
        std::vector<std::uint32_t> words;
        std::vector<float> mappings;
        LiberaGpuFrame record{};
        enum class State : std::uint8_t { Free, Made, Ready, Taken } state = State::Free;
    };

    // The thread of the hosts. Busy: kLbMost frames wait or are taken. NotReady: the frame before has no end yet.
    auto begin() -> Result;
    // The frame between begin and end; null: there is none.
    [[nodiscard]] auto made() const noexcept -> Frame* { return made_; }
    auto end() noexcept -> Result;

    // Any thread. Null: no frame waits.
    auto take() noexcept -> const LiberaGpuFrame*;
    // number: the frame's, as it was when it was taken. A frame that was given back is filled again in the same place, so a second give that comes
    // late has the right address and the wrong number.
    auto give(const LiberaGpuFrame* frame, std::uint64_t number) noexcept -> bool;

    // For an owner that goes while frames are out: none comes any more, and what waits is dropped. True: nobody has a frame, so this object may
    // go. False: it may go when giveLast says so.
    auto close() noexcept -> bool;
    // give, and whether that was the last frame of a closed object.
    auto giveLast(const LiberaGpuFrame* frame, std::uint64_t number, bool& last) noexcept -> bool;

private:
    [[nodiscard]] auto taken() const noexcept -> bool; // with the lock
    std::mutex lock_; // the states and the list; a frame itself has one owner at a time
    bool closed_ = false;
    std::vector<std::unique_ptr<Frame>> frames_;
    Frame* made_ = nullptr;
    std::uint64_t number_ = 0;
};

// One camera in effect space. False: its matrix or projection is no camera, and out is the view of a scope without one. Any thread.
LIBERA_RUNTIME_CORE_API auto frameView(const CoordinateBasis& basis, const double* effectOrigin, const LiberaGpuFrameCamera* camera,
    LiberaGpuFrameView& out) noexcept -> bool;
// The four rows of a texture slot with the scene depth (LiberaGpuFrameStep::mappings). False: there is no such picture, and the rows are zeros, with
// which nothing collides. Any thread.
LIBERA_RUNTIME_CORE_API auto frameDepth(const CoordinateBasis& basis, const double* effectOrigin, const float draw[16], const LiberaGpuFrameDepth& picture,
    float rows[16]) noexcept -> bool;

} // namespace liberafx::gpu
