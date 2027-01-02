// #151 part 3: lanes for one CPU Particle system (LbCpuParticleParallel.h). The threads are the game's (#251).
#include "LbCpuParticleParallel.h"

#include <type_traits>

namespace liberafx::cpu_particle_parallel {
namespace detail {
inline thread_local Lanes tlsLanes{};
static_assert(std::is_trivially_destructible_v<decltype(tlsLanes)>);
} // namespace detail

auto currentLanes() noexcept -> const Lanes& { return detail::tlsLanes; }

LaneScope::LaneScope(const Lanes& lanes) noexcept : saved_(detail::tlsLanes) { detail::tlsLanes = lanes; }
LaneScope::~LaneScope() { detail::tlsLanes = saved_; }
} // namespace liberafx::cpu_particle_parallel
