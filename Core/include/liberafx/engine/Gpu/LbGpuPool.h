#pragma once

// #278, #574 (docs/design/gpu-children.md §8.3, shared-plugin-code.md §3.5): where the particles of a GPU system live. Every system whose
// program can run with others (gpu_batch::programFallback) has a slot of the pool of that program: the same program in any effect or
// package. A pool is a list of chunks, which are buffers that never move and never grow. This class decides chunk, slot, growth, hold time
// and release; the engine makes, clears and frees the buffers of a chunk. One thread at a time.

#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace liberafx::gpu_pool {

inline constexpr std::uint32_t kLbNone = 0xffffffffu;

// A chunk is one dispatch (65,535 groups of 64 threads) with its scratch registers, and stays below this many bytes.
inline constexpr std::uint64_t kLbChunkThreads = 65535ull * 64;
inline constexpr std::uint64_t kLbChunkBytes = 256ull * 1024 * 1024;
// The first chunk of a pool: as many slots as fit, at least one. A chunk takes its own dispatches, so small systems do not start at one
// slot (1, 1, 2, 4, 8: five chunks for 16 of them); a large one pays for no place that nobody asked for.
inline constexpr std::uint32_t kLbFirstChunkSlots = 32;
inline constexpr std::uint64_t kLbFirstChunkBytes = 1024ull * 1024;
// An empty chunk stays this long: a game that starts and ends the same effect every few frames keeps it.
inline constexpr double kLbHoldSeconds = 2.0;

struct Packet { const std::uint8_t* data = nullptr; std::size_t size = 0; };

// What the systems of one pool have in common; take compares all of it.
struct Program {
    std::uint32_t capacity = 0;      // particles of a system
    std::uint32_t customWords = 0;   // of custom data, of a system
    std::uint32_t registerWords = 0; // of a particle
    const Packet* packets = nullptr; // everything else that must be equal: the kernels, and what the engine tells programs apart by
    std::uint32_t packetCount = 0;
};

// chunk: a number that the engine can index its buffers with. A freed one is given out again.
struct Place { std::uint32_t pool = kLbNone, chunk = kLbNone, slot = kLbNone; };
struct Taken {
    Place place;                  // no chunk: no pool takes such a system, it needs buffers of its own
    std::uint32_t slots = 0;      // of the chunk
    bool newChunk = false;        // the engine makes its buffers, all zero. Else it clears the slot: it has the particles of its last system
};
struct Totals {
    std::uint64_t pools = 0, chunks = 0, slots = 0, usedSlots = 0, bytes = 0, usedBytes = 0; // of particles and custom data
    std::uint64_t allocations = 0; // chunks made since the start
};

class ParticlePools final {
public:
    LIBERA_RUNTIME_CORE_API auto take(const Program& program) -> Taken;
    // The engine could not make the buffers of the new chunk: as if it had not been asked for. Call it right after take; without newChunk
    // it does nothing.
    LIBERA_RUNTIME_CORE_API void drop(const Taken& taken);
    // now: seconds of any clock that does not go back. False: the slot was free already.
    LIBERA_RUNTIME_CORE_API auto release(const Place& place, double now) -> bool;
    // The chunks that were empty for `hold` seconds; the engine frees their buffers before it calls take again. Valid until the next call.
    LIBERA_RUNTIME_CORE_API auto trim(double now, double hold = kLbHoldSeconds) -> const std::vector<std::uint32_t>&;
    // Whether an empty chunk waits, so that trim has something to do sooner or later.
    auto waiting() const noexcept -> bool { return emptyChunks_ != 0; }
    // The slots of a pool that are in use. A system that is alone has nobody to share a step with.
    auto live(std::uint32_t pool) const noexcept -> std::uint32_t { return pool < pools_.size() ? pools_[pool].live : 0; }
    auto totals() const noexcept -> const Totals& { return totals_; }

private:
    struct Chunk {
        std::uint32_t pool = kLbNone; // none: the number is free
        std::uint32_t live = 0;
        double emptySince = 0;
        std::vector<std::uint8_t> used;
    };
    struct Pool {
        bool alive = false;
        std::uint32_t capacity = 0, customWords = 0, registerWords = 0, live = 0;
        std::vector<std::vector<std::uint8_t>> packets;
        std::vector<std::uint32_t> chunks; // in the order they were made

        auto slotBytes() const noexcept -> std::uint64_t;
        auto runs(const Program& program) const noexcept -> bool;
    };
    auto poolOf(const Program& program) -> std::uint32_t;
    auto addChunk(std::uint32_t pool) -> std::uint32_t;
    void forget(std::uint32_t chunk);

    std::vector<Pool> pools_;
    std::vector<Chunk> chunks_;
    std::vector<std::uint32_t> freed_;
    std::uint32_t emptyChunks_ = 0;
    Totals totals_;
};

} // namespace liberafx::gpu_pool
