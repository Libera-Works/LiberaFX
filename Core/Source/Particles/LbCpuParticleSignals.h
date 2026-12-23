#pragma once
// What the particles of a system send out of it and what comes in (LbCpuParticleSignals.cpp).
#include "LbCpuParticleTables.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"

namespace liberafx::cpu_particle_detail {
struct Inbound final {
    Id node{};
    std::uint32_t stage = 0;
};
// #402: the Signals that particles sent to the graph around the system, in their order, each with a row that holds the
// output Properties of its particle and stage (Io::lane).
struct SentSignals final {
    struct Signal final {
        const Io* io = nullptr;
        std::uint64_t particleId = 0;
    };
    std::vector<Signal> list;
    std::vector<double> rows; // EventQueues::stride each
    void clear() noexcept { list.clear(); rows.clear(); }
};
// An output Property that the graph reads: an unconnected value node there.
struct OutputPin final {
    const Io* io = nullptr;
    // This step's value: that of the particle with the highest id (0: none yet). prepare gives it to the graph.
    std::uint64_t particleId = 0;
    std::array<double, 4> values{};
    // While the Signals are handed over: the graph's node, its value of the step, and the one it has now.
    std::array<ParameterHandle, 4> parameters{};
    ValueHandle node{};
    std::array<double, 4> step{}, now{};
};
// The Signals and events of a system that publishes or receives any.
struct EventQueues final {
    std::vector<Inbound> incoming;
    // For the graph (#402). They start with room for the system's slots (reserve) and grow: the game reads nothing here,
    // and no Signal is lost because of a length. `delivery` are the Signals of the step before.
    SentSignals pending, delivery;
    std::vector<OutputPin> pins; // Io::pin; those of a stage are together
    std::size_t stride = 0;      // numbers in a Signal's row
    std::size_t stepStart = 0;   // where this step's Signals begin in `pending`
    bool sent = false, delivering = false; // the particles sent anything in this step; in the one before
    // For the game (popCpuParticleEvent): a ring of the authored length. What does not fit is left out, and counted when
    // the game reads here at all.
    std::vector<CpuParticleEvent> events;
    std::size_t eventHead = 0, eventCount = 0;
    bool read = false;
    void reserve(std::size_t signals); // may throw std::bad_alloc
    auto bytes() const noexcept -> std::uint64_t;
    void clear() noexcept
    {
        pending.clear();
        delivery.clear();
        for (auto& pin : pins) pin.particleId = 0;
        sent = delivering = read = false;
        stepStart = eventHead = eventCount = 0;
    }
};
} // namespace liberafx::cpu_particle_detail
