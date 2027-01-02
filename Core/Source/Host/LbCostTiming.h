#pragma once

// #271: where one effect's CPU time goes, measured by the editor (Statistics card, MCP libera_statistics) when it asks
// for it on one host (SpawnableHost::setCostTiming). Off by default: every scope below is one thread-local read and a
// branch, and no clock is read in a game. On, each scope reads a steady clock twice.
//
// Sections are exclusive: a scope inside another (a child's first particle step inside its spawn) counts in its own
// section only, and the outer one counts the rest. The host's whole advance is the total; what no section covers
// (the parent graph, Spawn and Signal routing, scheduling) is total minus the sections, which the editor names
// "Spawn, Signals and the rest". Field reads and writes inside the particle stages count as Particles.
//
// The sink belongs to the host and is bound for the thread that advances it (any thread, one at a time), so lanes
// that run a system's particles on other threads are inside the Particles scope of the thread that waits for them.

#include <chrono>
#include <cstdint>
#include <type_traits>

namespace liberafx::cost_timing
{
enum class Section : std::uint8_t
{
    Particles,     // CPU particle systems' steps (CpuParticleWorld::advance minus the Point Set part)
    Children,      // Spawnable children: spawn (instance start, captures) and retirement
    FieldTopology, // World Field capture, settle and binding, Point Sets, Constrain Points and Point Set topologies
    Count
};

inline constexpr auto kLbCostSections = static_cast<std::size_t>(Section::Count);

// #298: the World Field work inside FieldTopology. World Fields is all of it (capture, lingering wind, binding every
// reader); the other two are inside World Fields.
enum class Part : std::uint8_t
{
    WorldFields,
    LingeringWind,    // the wind grid's step and the published Fields' push into it
    SimulationFields, // the velocity grids' steps
    Count
};

inline constexpr auto kLbCostParts = static_cast<std::size_t>(Part::Count);

struct Totals
{
    std::uint64_t sectionNs[kLbCostSections]{};
    std::uint64_t partNs[kLbCostParts]{};
    std::uint64_t totalNs = 0; // the host's advances, whole
    std::uint64_t frames = 0;  // advances counted
};

inline auto now() noexcept -> std::uint64_t
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

class Scope;

struct ThreadState
{
    Totals* sink = nullptr;
    Scope* active = nullptr;
};

inline auto thread() noexcept -> ThreadState&
{
    thread_local auto state = ThreadState{};
    static_assert(std::is_trivially_destructible_v<decltype(state)>);
    return state;
}

// One section of the bound host's time on this thread.
class Scope
{
public:
    explicit Scope(Section section) noexcept
    {
        auto& state = thread();
        if (!state.sink) return;
        sink_ = state.sink;
        section_ = section;
        parent_ = state.active;
        state.active = this;
        start_ = now();
    }
    ~Scope()
    {
        if (!sink_) return;
        const auto elapsed = now() - start_;
        sink_->sectionNs[static_cast<std::size_t>(section_)] += elapsed > inner_ ? elapsed - inner_ : 0;
        auto& state = thread();
        state.active = parent_;
        if (parent_) parent_->inner_ += elapsed;
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    Totals* sink_ = nullptr;
    Scope* parent_ = nullptr;
    std::uint64_t start_ = 0, inner_ = 0;
    Section section_ = Section::Particles;
};

// One part of the bound host's time on this thread; the enclosing section counts the same time.
class PartScope
{
public:
    // counted: false when the effect has none of this work (the section still counts the check that found so).
    explicit PartScope(Part part, bool counted = true) noexcept
        : sink_(counted ? thread().sink : nullptr), start_(sink_ ? now() : 0), part_(part)
    {
    }
    ~PartScope()
    {
        if (sink_) sink_->partNs[static_cast<std::size_t>(part_)] += now() - start_;
    }
    PartScope(const PartScope&) = delete;
    PartScope& operator=(const PartScope&) = delete;

private:
    Totals* sink_;
    std::uint64_t start_;
    Part part_;
};

// Binds a host's sink (null: none) to this thread for a block, restoring what was bound before.
class Bind
{
public:
    explicit Bind(Totals* sink) noexcept : saved_(thread())
    {
        auto& state = thread();
        state.sink = sink;
        state.active = nullptr;
    }
    ~Bind() { thread() = saved_; }
    Bind(const Bind&) = delete;
    Bind& operator=(const Bind&) = delete;

private:
    ThreadState saved_;
};

// A host's whole advance: binds its sink and adds the elapsed time to the total (no clock read when sink is null).
class Advance
{
public:
    explicit Advance(Totals* sink) noexcept : bind_(sink), sink_(sink), start_(sink ? now() : 0) {}
    ~Advance()
    {
        if (!sink_) return;
        sink_->totalNs += now() - start_;
        ++sink_->frames;
    }
    Advance(const Advance&) = delete;
    Advance& operator=(const Advance&) = delete;

private:
    Bind bind_;
    Totals* sink_;
    std::uint64_t start_;
};

// An effect world's shared work done for one host before its advance (its World Fields, its shared Point Sets): counts
// as the host's Field/Topology and in its total, so the sections never exceed the total.
class SharedWork
{
public:
    explicit SharedWork(Totals* sink) noexcept : bind_(sink), sink_(sink), start_(sink ? now() : 0) {}
    ~SharedWork()
    {
        if (sink_) sink_->totalNs += now() - start_;
    }
    SharedWork(const SharedWork&) = delete;
    SharedWork& operator=(const SharedWork&) = delete;

private:
    Bind bind_;
    Totals* sink_;
    std::uint64_t start_;
    Scope scope_{Section::FieldTopology};
};

// A timed host's share of the world's one lingering wind; usesFields: the host has World Fields, so its parts count it.
inline void addSharedWind(Totals& sink, std::uint64_t ns, bool usesFields) noexcept
{
    if (usesFields)
    {
        sink.partNs[static_cast<std::size_t>(Part::WorldFields)] += ns;
        sink.partNs[static_cast<std::size_t>(Part::LingeringWind)] += ns;
    }
    sink.sectionNs[static_cast<std::size_t>(Section::FieldTopology)] += ns;
    sink.totalNs += ns;
}
} // namespace liberafx::cost_timing
