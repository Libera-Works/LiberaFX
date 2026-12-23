#pragma once

// #416 (docs/design/game-seed.md): where seeds come from. Every number here is made from another number or from a name,
// never from the time, the process or the operating system, so the same game can always play the same look again.
// Integer arithmetic only (unsigned 32-bit, wrapping): the same on every platform.
#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace liberafx::math
{
// The mixer and the word of the shared random rule (#213, docs/design/shared-random.md).
constexpr auto mixRandomWord(std::uint32_t value) noexcept -> std::uint32_t
{
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}
constexpr auto randomWord(std::uint32_t seed, std::uint32_t sampleIndex, std::uint32_t stream = 0) noexcept -> std::uint32_t
{
    return mixRandomWord(seed ^ mixRandomWord(sampleIndex + 0x9e3779b9u) ^ mixRandomWord(stream + 0x85ebca6bu));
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

// What a domain receives of the seed above it. Seed 0 stays 0: with it every domain draws what it drew before it
// received a seed.
constexpr auto domainSeed(std::uint32_t seed, std::uint32_t domain) noexcept -> std::uint32_t
{
    return seed == 0 ? 0 : randomWord(seed, 0, domain);
}

// Where a particle system's random numbers start from (docs/design/game-seed.md §3): the instance it is in, only its own number
// (the same at every play and in every instance), or another number at every play.
enum class SystemSeedSource : std::uint8_t { Effect = 0, Fixed = 1, TrulyRandom = 2 };

// The seed such a system receives in the place of its instance's. trulyRandom: the play's one truly random number, so CPU and
// GPU systems of one instance receive the same, and each instance another one.
constexpr auto receivedSeed(SystemSeedSource source, std::uint32_t instanceSeed, std::uint32_t trulyRandom) noexcept -> std::uint32_t
{
    return source == SystemSeedSource::Effect ? instanceSeed
        : source == SystemSeedSource::Fixed ? 0 : randomWord(trulyRandom, instanceSeed, kLbTrulyRandomDomain);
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
// systems: sorted by id, few or none.
inline auto seedSourceOf(const std::vector<SystemSeed>& systems, const std::array<std::uint8_t, 16>& id) noexcept -> math::SystemSeedSource
{
    const auto found = std::find_if(systems.begin(), systems.end(), [&](const SystemSeed& system) { return system.id == id; });
    return found == systems.end() ? math::SystemSeedSource::Effect : found->source;
}
}
