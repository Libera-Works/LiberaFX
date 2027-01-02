#pragma once

// #416 (docs/design/game-seed.md): where seeds come from. Every number here is made from another number or from a name,
// never from the time, the process or the operating system, so the same game can always play the same look again.
// Integer arithmetic only (unsigned 32-bit, wrapping): the same on every platform.
#include "LbRandom.generated.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace liberafx::math
{
// The mixer and the word of the shared random rule (#213, docs/design/shared-random.md), the text of Random.lsl.
constexpr auto mixRandomWord(std::uint32_t value) noexcept -> std::uint32_t
{
    return random_rule::LiberaGpuHash(value);
}
constexpr auto randomWord(std::uint32_t seed, std::uint32_t sampleIndex, std::uint32_t stream = 0) noexcept -> std::uint32_t
{
    return random_rule::LiberaRandomWord(seed, sampleIndex, stream);
}

// The number of a name: FNV-1a over its bytes (ASCII), then the mixer.
constexpr auto seedOfName(std::string_view name) noexcept -> std::uint32_t
{
    auto value = std::uint32_t{2166136261u};
    for (const auto character : name) value = (value ^ static_cast<unsigned char>(character)) * 16777619u;
    return mixRandomWord(value);
}

// The names. A published name is frozen: another spelling is another look. Known answers: QuaternionRandomTests.cpp.
// The game seed of a game that sets none.
inline constexpr auto kLbInitialGameSeed = seedOfName("LiberaFX.Core");
// The stream of the seeds that the game's shared source gives to plays.
inline constexpr auto kLbPlaySeedStream = seedOfName("LiberaFX.Runtime/Play");
// The stream of truly random plays (GameSeed::nextTrulyRandom).
inline constexpr auto kLbTrulyRandomStream = seedOfName("LiberaFX.Runtime/TrulyRandom");
// The stream in which a play's seed reaches the instances it spawns (Spawnable Groups, Effect nodes).
inline constexpr auto kLbSpawnDomain = seedOfName("LiberaFX.Runtime/Domain.Spawn");
// The stream in which a play's truly random number reaches the systems set to Truly Random.
inline constexpr auto kLbTrulyRandomDomain = seedOfName("LiberaFX.Runtime/Domain.TrulyRandom");
// The stream in which the number that a play took from the game's shared source reaches the Random nodes set to Shared.
inline constexpr auto kLbNodeDomain = seedOfName("LiberaFX.Runtime/Domain.Node");

// The stream in which the seed of an effect instance reaches the force noise of its fluids (LbFluid2D.h).
inline constexpr auto kLbFluidDomain = seedOfName("LiberaFX.Runtime/Domain.Fluid");

// What a domain receives of the seed above it. Seed 0 stays 0: with it every domain draws what it drew before it
// received a seed.
constexpr auto domainSeed(std::uint32_t seed, std::uint32_t domain) noexcept -> std::uint32_t
{
    return seed == 0 ? 0 : randomWord(seed, 0, domain);
}

// Where the random numbers of a part of an effect start from (docs/design/game-seed.md §3, §6): what is above it, only its own number
// (the same at every play and in every instance), another number at every play, or the game's shared source. A particle system and a
// Spawnable Group have the first three, a Random node all four.
enum class SystemSeedSource : std::uint8_t { Effect = 0, Fixed = 1, TrulyRandom = 2, Shared = 3 };
inline constexpr std::uint32_t kLbSeedSources = 4;

// The numbers that were drawn for a play, one of each kind at most: what its parts with a setting of their own start from.
struct DrawnSeeds final
{
    std::uint32_t trulyRandom = 0;
    std::uint32_t shared = 0;
};

// The seed such a part receives in the place of its instance's. Truly random: CPU and GPU systems of one instance receive the same,
// and each instance another one. Shared: the same in every instance, whatever the instance's own seed is, so that it repeats in an
// effect that is truly random.
constexpr auto receivedSeed(SystemSeedSource source, std::uint32_t instanceSeed, const DrawnSeeds& drawn) noexcept -> std::uint32_t
{
    switch (source)
    {
    case SystemSeedSource::Fixed: return 0;
    case SystemSeedSource::TrulyRandom: return randomWord(drawn.trulyRandom, instanceSeed, kLbTrulyRandomDomain);
    case SystemSeedSource::Shared: return domainSeed(drawn.shared, kLbNodeDomain);
    default: return instanceSeed;
    }
}

// The seed of the play number `counter` (from 0) of a game with this seed.
constexpr auto playSeed(std::uint32_t gameSeed, std::uint32_t counter) noexcept -> std::uint32_t
{
    return randomWord(gameSeed, counter, kLbPlaySeedStream);
}

// The sources of a running game. The first three numbers are its state, which a save game or a replay stores and sets again. Not
// thread-safe: an engine uses it on its main thread, where effects start.
struct GameSeed final
{
    std::uint32_t seed = kLbInitialGameSeed;
    std::uint32_t counter = 0; // how many seeds were given out; wraps after 2^32

    // Truly random plays have sources of their own, so they never move the shared one: this counter while they are to repeat
    // with the game's seed (Repeat Everything) …
    std::uint32_t repeatedCounter = 0;
    // … else these two, which nothing sets back. The start is the one number that comes from outside: the engine asks the
    // operating system once, when the first such play starts, and logs it.
    std::uint32_t trulyRandomStart = 0;
    std::uint32_t trulyRandomCounter = 0;

    constexpr void start(std::uint32_t newSeed) noexcept { seed = newSeed; counter = repeatedCounter = 0; }
    constexpr auto next() noexcept -> std::uint32_t { return playSeed(seed, counter++); }
    constexpr auto nextTrulyRandom(bool repeatEverything) noexcept -> std::uint32_t
    {
        return repeatEverything ? randomWord(seed, repeatedCounter++, kLbTrulyRandomStream)
                                : randomWord(trulyRandomStart, trulyRandomCounter++, kLbTrulyRandomStream);
    }
};
}

namespace liberafx
{
// A particle system that does not follow its effect's seed, by the id of its node.
struct SystemSeed final {
    std::array<std::uint8_t, 16> id{};
    math::SystemSeedSource source = math::SystemSeedSource::Effect;
};
// The same for a Spawnable Group or a placed effect; number: the seed of every instance, with Fixed.
struct GroupSeed final {
    math::SystemSeedSource source = math::SystemSeedSource::Effect;
    std::uint32_t number = 0;
};
// systems: sorted by id, few or none.
inline auto seedSourceOf(const std::vector<SystemSeed>& systems, const std::array<std::uint8_t, 16>& id) noexcept -> math::SystemSeedSource
{
    const auto found = std::find_if(systems.begin(), systems.end(), [&](const SystemSeed& system) { return system.id == id; });
    return found == systems.end() ? math::SystemSeedSource::Effect : found->source;
}
}
