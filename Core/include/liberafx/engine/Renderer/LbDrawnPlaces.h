#pragma once

// #573 where a model of a particle was drawn in the frame before (docs/design/model-velocity.md). An engine gives that place to its
// temporal anti-aliasing and motion blur; without it a moving model leaves a trail.
//
// One rule for every way to draw, on the CPU (DrawnPlaces) and on the GPU (GpuModelPlaces.lsl, gpu_work::addModelPlaces):
// - The place belongs to the particle, never to its number in the draw order: particles die and are sorted.
// - It counts only when it was drawn in the frame directly before. After a gap the model starts where it is now.
// - A particle that is new in its slot starts where it is now: another mark, or an age below the last one (the effect began again).
// - Where the game says openly that the draw was put somewhere else, or the effect starts again, nothing has moved in that frame.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

namespace liberafx {

// Which particle it is, as long as it lives (SpawnableHost::cpuParticlePlaces).
struct CpuParticlePlace final {
    std::uint32_t slot = 0; // its own while it lives; a later particle may get it
    std::uint32_t mark = 0; // of its birth: another one for the next particle in this slot
};

// A CPU particle in the tables of GpuModelPlaces.lsl, which several draws may share: its entry in the table of the frame before, the one
// in the table of this frame, and who it is.
struct PlaceEntry final {
    std::uint32_t before = 0, now = 0, mark = 0, reserved = 0;
};

// One draw in such tables. Its own; zero at first.
struct PlaceMember final {
    std::uint64_t frame = 0;             // of now
    std::uint32_t salt = 0;              // another one for each draw, so that the particles of two are never taken for each other
    std::uint32_t tables[2] = {};        // now, before: whose tables they were; 0: none
    std::uint32_t first[2] = {};         // now, before: its first entry there
    std::uint32_t reserved = 0;
};

// Writes the count entries of a draw's particles to out and returns the first entry behind them. tables: a number for the pair of tables, never
// 0, another one after they were made anew. first: what the draw before in the same tables returned, 0 for the first one. discontinuity: the game put
// the draw somewhere else. Called again in the same frame it writes the same entries.
inline auto addPlaceEntries(PlaceMember& member, std::uint32_t tables, std::uint64_t frame, std::uint32_t first,
    const CpuParticlePlace* places, std::size_t count, PlaceEntry* out, bool discontinuity = false) noexcept -> std::uint32_t
{
    static std::atomic<std::uint32_t> draws{0};
    if (member.salt == 0) member.salt = (draws.fetch_add(1, std::memory_order_relaxed) + 1) * 2654435761u; // never 0
    if (member.tables[0] == 0 || member.frame != frame) { // else the draw is made again in this frame
        const auto follows = member.tables[0] != 0 && member.frame + 1 == frame;
        member.tables[1] = follows ? member.tables[0] : 0;
        member.first[1] = member.first[0];
        member.frame = frame;
    }
    if (discontinuity) member.tables[1] = 0;
    member.tables[0] = tables;
    member.first[0] = first;
    auto end = first;
    for (auto index = std::size_t{}; index < count; ++index) {
        const auto slot = places[index].slot;
        out[index] = {member.tables[1] == tables ? member.first[1] + slot : 0xffffffffu, first + slot, places[index].mark ^ member.salt, 0};
        end = std::max(end, first + slot + 1);
    }
    return end;
}

// The places of one draw whose instances the CPU writes. Keeps its memory.
class DrawnPlaces final {
public:
    // Before the particles of a frame. The same number again (the draw is made twice in one frame) keeps the frame before.
    // discontinuity: the game put the draw somewhere else; nothing has moved in this frame.
    void frame(std::uint64_t number, bool discontinuity = false)
    {
        if (number != number_ || !any_) {
            std::swap(now_, before_);
            follows_ = any_ && number == number_ + 1;
            number_ = number;
            any_ = true;
        }
        if (discontinuity) follows_ = false;
        for (auto& place : now_) place.drawn = false;
    }

    // The particle is drawn at place (the 12 numbers of its matrix that move, in the engine's own order). Writes where it was into before: place itself for one
    // that was not drawn in the frame before.
    void move(const CpuParticlePlace& particle, double age, const double place[12], double before[12])
    {
        if (particle.slot >= now_.size()) now_.resize(std::size_t{particle.slot} + 1);
        auto& now = now_[particle.slot];
        now.mark = particle.mark;
        now.age = age;
        now.drawn = true;
        std::copy(place, place + 12, now.place);
        const auto* last = follows_ && particle.slot < before_.size() ? &before_[particle.slot] : nullptr;
        const auto same = last && last->drawn && last->mark == particle.mark && last->age <= age;
        std::copy(same ? std::begin(last->place) : std::begin(now.place), same ? std::end(last->place) : std::end(now.place), before);
    }

private:
    struct Place final {
        double place[12]{};
        double age = 0;
        std::uint32_t mark = 0;
        bool drawn = false;
    };
    std::vector<Place> now_, before_;
    std::uint64_t number_ = 0;
    bool any_ = false;
    bool follows_ = false;
};

} // namespace liberafx
