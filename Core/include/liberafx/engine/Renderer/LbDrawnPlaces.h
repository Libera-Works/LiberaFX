#pragma once

// #573 where a model of a particle was drawn in the frame before (docs/design/model-velocity.md). An engine gives that place to its
// temporal anti-aliasing and motion blur; without it a moving model leaves a trail.
//
// One rule for every way to draw, on the CPU and on the GPU (LiberaGpuModelSceneWriter.usf does the same on its table):
// - The place belongs to the particle, never to its number in the draw order: particles die and are sorted.
// - It counts only when it was drawn in the frame directly before. After a gap the model starts where it is now.
// - A particle that is new in its slot starts where it is now: another mark, or an age below the last one (the effect began again).

#include <algorithm>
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

// The places of one draw whose instances the CPU writes. Keeps its memory.
class DrawnPlaces final {
public:
    // Before the particles of a frame. The same number again (the draw is made twice in one frame) keeps the frame before.
    void frame(std::uint64_t number)
    {
        if (number != number_ || !any_) {
            std::swap(now_, before_);
            follows_ = any_ && number == number_ + 1;
            number_ = number;
            any_ = true;
        }
        for (auto& place : now_) place.drawn = false;
    }

    // The particle is drawn at place now (16 numbers, the engine's own matrix). Writes where it was into before: place itself for one
    // that was not drawn in the frame before.
    void move(const CpuParticlePlace& particle, double age, const double place[16], double before[16])
    {
        if (particle.slot >= now_.size()) now_.resize(std::size_t{particle.slot} + 1);
        auto& now = now_[particle.slot];
        now.mark = particle.mark;
        now.age = age;
        now.drawn = true;
        std::copy(place, place + 16, now.place);
        const auto* last = follows_ && particle.slot < before_.size() ? &before_[particle.slot] : nullptr;
        const auto same = last && last->drawn && last->mark == particle.mark && last->age <= age;
        std::copy(same ? std::begin(last->place) : std::begin(now.place), same ? std::end(last->place) : std::end(now.place), before);
    }

private:
    struct Place final {
        double place[16]{};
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
