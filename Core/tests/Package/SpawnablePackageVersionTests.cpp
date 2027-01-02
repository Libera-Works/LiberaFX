#include "../Vm/ProgramFixture.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <utility>
#include <vector>

namespace {
void require(bool condition)
{
    if (!condition)
    {
        std::abort();
    }
}
void put(std::uint8_t* destination, std::uint64_t value, int size)
{
    for (auto index = 0; index < size; ++index)
    {
        destination[index] = static_cast<std::uint8_t>(value >> (index * 8));
    }
}
}

int main()
{
    // Header (24) + target engine string (u32 length 0) + the empty package body + the root keep-alive flag.
    auto bytes = std::vector<std::uint8_t>(66, 0);
    std::memcpy(bytes.data(), "LFXP", 4);
    put(bytes.data() + 4, liberafx::formatVersions::kLbSpawnablePackageBinary, 2);
    put(bytes.data() + 6, 24, 2);
    put(bytes.data() + 8, bytes.size(), 8);
    put(bytes.data() + 16, liberafx::formatVersions::kLbSpawnablePackage, 4);
    auto package = liberafx::SpawnablePackage{};
    require(liberafx::loadSpawnablePackage(bytes.data(), bytes.size(), package) == liberafx::Result::Ok);
    require(package.packageVersion == liberafx::formatVersions::kLbSpawnablePackage && package.templates.empty() &&
        package.targetEngine.empty() && !package.dynamicEmissionKeepAlive);
    // #97: the engine a package was exported for follows the header.
    auto engine = bytes;
    const char unity[] = "Unity";
    put(engine.data() + 24, 5, 4);
    engine.insert(engine.begin() + 28, unity, unity + 5);
    put(engine.data() + 8, engine.size(), 8);
    require(liberafx::loadSpawnablePackage(engine.data(), engine.size(), package) == liberafx::Result::Ok);
    require(package.targetEngine == "Unity");
    // #416: the seed setting: read from the first 24 bytes too; contradictions are refused, and so is a block that says nothing.
    auto source = liberafx::PackageSeedSource{};
    require(package.seed == 0 && liberafx::readPackageSeedSource(bytes.data(), 24, source) &&
        source.source == liberafx::SeedSource::Fixed && !source.takesShared && !liberafx::readPackageSeedSource(bytes.data(), 23, source));
    const auto withFlags = [&](std::uint32_t flags) { auto changed = bytes; put(changed.data() + 20, flags, 4); return changed; };
    const auto shared = withFlags(liberafx::kLbPackageHeaderSeedShared | liberafx::kLbPackageHeaderTakesShared);
    require(liberafx::readPackageSeedSource(shared.data(), 24, source) && source.source == liberafx::SeedSource::Shared && source.takesShared);
    require(liberafx::loadSpawnablePackage(shared.data(), shared.size(), package) == liberafx::Result::Ok &&
        package.seedSource.source == liberafx::SeedSource::Shared);
    for (const auto flags : {liberafx::kLbPackageHeaderSeedShared, liberafx::kLbPackageHeaderSeedShared |
        liberafx::kLbPackageHeaderSeedTrulyRandom | liberafx::kLbPackageHeaderTakesShared})
    {
        const auto wrong = withFlags(flags);
        require(!liberafx::readPackageSeedSource(wrong.data(), 24, source) &&
            liberafx::loadSpawnablePackage(wrong.data(), wrong.size(), package) == liberafx::Result::InvalidBinary);
    }
    auto seeded = withFlags(liberafx::kLbPackageHeaderSeeds);
    seeded.resize(seeded.size() + 4);
    put(seeded.data() + 8, seeded.size(), 8);
    require(liberafx::loadSpawnablePackage(seeded.data(), seeded.size(), package) == liberafx::Result::InvalidBinary);
    seeded[seeded.size() - 4] = 9;
    require(liberafx::loadSpawnablePackage(seeded.data(), seeded.size(), package) == liberafx::Result::Ok && package.seed == 9);
    // The systems with a setting of their own: sorted, known sources, and a truly random one has the flag that makes the engine draw.
    const auto withSystems = [&](std::uint32_t flags, std::initializer_list<std::pair<std::uint8_t, std::uint8_t>> systems)
    {
        auto changed = withFlags(liberafx::kLbPackageHeaderSystemSeeds | flags);
        const auto at = changed.size();
        changed.resize(at + 4 + systems.size() * 17);
        put(changed.data() + at, systems.size(), 4);
        auto offset = at + 4;
        for (const auto& [id, from] : systems)
        {
            changed[offset] = id;
            changed[offset + 16] = from;
            offset += 17;
        }
        put(changed.data() + 8, changed.size(), 8);
        return changed;
    };
    const auto random = liberafx::kLbPackageHeaderTakesTrulyRandom;
    const auto systems = withSystems(random, {{1, 1}, {2, 2}});
    require(liberafx::loadSpawnablePackage(systems.data(), systems.size(), package) == liberafx::Result::Ok &&
        package.systemSeeds.size() == 2 && package.systemSeeds[1].source == liberafx::math::SystemSeedSource::TrulyRandom &&
        package.seedSource.takesTrulyRandom && package.seedSource.source == liberafx::SeedSource::Fixed);
    // Alone it says that a group or a Random node asks.
    const auto asks = withFlags(random);
    require(liberafx::loadSpawnablePackage(asks.data(), asks.size(), package) == liberafx::Result::Ok && package.seedSource.takesTrulyRandom);
    for (const auto& wrong : {withSystems(0, {{1, 1}, {2, 2}}), withSystems(0, {{2, 1}, {1, 1}}),
        withSystems(0, {{1, 0}}), withSystems(0, {{1, 3}}), withSystems(0, {})})
        require(liberafx::loadSpawnablePackage(wrong.data(), wrong.size(), package) == liberafx::Result::InvalidBinary);
    // #391: the flag of the Feature Levels has no data; the next bit is still unknown.
    const auto featureLevels = withFlags(liberafx::kLbPackageHeaderFeatureLevels);
    require(liberafx::loadSpawnablePackage(featureLevels.data(), featureLevels.size(), package) == liberafx::Result::Ok);
    // #515: groups that can be paused, without the rows that name them, and in a package that has no group.
    auto pauses = withFlags(liberafx::kLbPackageHeaderPauses);
    require(liberafx::loadSpawnablePackage(pauses.data(), pauses.size(), package) == liberafx::Result::InvalidBinary);
    pauses.resize(pauses.size() + 4 + 21);
    put(pauses.data() + 8, pauses.size(), 8);
    for (const auto count : {0u, 1u})
    {
        put(pauses.data() + pauses.size() - 25, count, 4);
        require(liberafx::loadSpawnablePackage(pauses.data(), pauses.size(), package) == liberafx::Result::InvalidBinary);
    }
    const auto unknown = withFlags(liberafx::kLbPackageHeaderRootTrail << 1);
    require(liberafx::loadSpawnablePackage(unknown.data(), unknown.size(), package) != liberafx::Result::Ok);
    auto otherPackage = bytes;
    put(otherPackage.data() + 16, 2, 4);
    require(liberafx::loadSpawnablePackage(otherPackage.data(), otherPackage.size(), package) ==
        liberafx::Result::UnsupportedBinary);
    auto future = bytes;
    put(future.data() + 4, 2, 2);
    package.parentBytecode = {42};
    require(liberafx::loadSpawnablePackage(future.data(), future.size(), package) ==
        liberafx::Result::UnsupportedBinary);
    require(package.parentBytecode == std::vector<std::uint8_t>{42});
    auto dynamic = bytes;
    dynamic.back() = 1; // Root keep-alive flag, no child templates.
    require(liberafx::loadSpawnablePackage(dynamic.data(), dynamic.size(), package) == liberafx::Result::Ok);
    require(package.dynamicEmissionKeepAlive);
    dynamic.back() = 2;
    require(liberafx::loadSpawnablePackage(dynamic.data(), dynamic.size(), package) == liberafx::Result::InvalidBinary);
    auto missingFlag = bytes;
    missingFlag.pop_back();
    put(missingFlag.data() + 8, missingFlag.size(), 8);
    require(liberafx::loadSpawnablePackage(missingFlag.data(), missingFlag.size(), package) ==
        liberafx::Result::InvalidBinary);
    // #147: header flag 2 adds the fixed-step block (u16 rate, u8 max steps) after the keep-alive flags.
    const auto withFixedStep = [&](std::uint16_t rate, std::uint8_t steps) {
        auto value = bytes;
        put(value.data() + 20, liberafx::kLbPackageHeaderFixedStep, 4);
        value.push_back(static_cast<std::uint8_t>(rate));
        value.push_back(static_cast<std::uint8_t>(rate >> 8));
        value.push_back(steps);
        put(value.data() + 8, value.size(), 8);
        return value;
    };
    auto fixedStep = withFixedStep(60, 4);
    require(liberafx::loadSpawnablePackage(fixedStep.data(), fixedStep.size(), package) == liberafx::Result::Ok);
    require(package.fixedStepRate == 60 && package.fixedStepMaxSteps == 4);
    require(liberafx::loadSpawnablePackage(bytes.data(), bytes.size(), package) == liberafx::Result::Ok);
    require(package.fixedStepRate == 0 && package.fixedStepMaxSteps == 0);
    for (const auto& [rate, steps] : {std::pair<std::uint16_t, std::uint8_t>{0, 4}, {45, 4}, {60, 0}, {60, 17}})
    {
        auto invalid = withFixedStep(rate, steps);
        require(liberafx::loadSpawnablePackage(invalid.data(), invalid.size(), package) == liberafx::Result::InvalidBinary);
    }
    auto flagOnly = bytes;
    put(flagOnly.data() + 20, liberafx::kLbPackageHeaderFixedStep, 4);
    require(liberafx::loadSpawnablePackage(flagOnly.data(), flagOnly.size(), package) == liberafx::Result::InvalidBinary);
    // #419: header flag 262144 adds the warm-up (f64 seconds, u16 steps per second), never 0 s and at most 1200 steps.
    const auto withWarmup = [&](double seconds, std::uint16_t rate) {
        auto value = bytes;
        put(value.data() + 20, liberafx::kLbPackageHeaderWarmup, 4);
        value.resize(value.size() + 10);
        std::memcpy(value.data() + value.size() - 10, &seconds, 8);
        put(value.data() + value.size() - 2, rate, 2);
        put(value.data() + 8, value.size(), 8);
        return value;
    };
    const auto warmed = withWarmup(20, 60);
    require(liberafx::loadSpawnablePackage(warmed.data(), warmed.size(), package) == liberafx::Result::Ok);
    require(package.warmupTime == 20 && package.warmupRate == 60);
    for (const auto& [seconds, rate] : {std::pair<double, std::uint16_t>{0, 60}, {-1, 60}, {20.1, 60}, {1, 0}, {1, 241}})
    {
        const auto invalid = withWarmup(seconds, rate);
        require(liberafx::loadSpawnablePackage(invalid.data(), invalid.size(), package) == liberafx::Result::InvalidBinary);
    }
    // #369: header flag 8192: at least one value route, each from a template of the package.
    const auto withRoute = [&](std::int32_t count, std::uint8_t container, std::uint8_t source, std::uint8_t target,
                               std::int32_t width, int signal) {
        constexpr auto kLbTemplates = std::size_t{41}, kLbTemplateSize = std::size_t{54}, kLbTail = std::size_t{5};
        auto value = bytes;
        put(value.data() + 20, liberafx::kLbPackageHeaderValueRoutes, 4);
        put(value.data() + kLbTemplates, 1, 4);
        auto body = std::vector<std::uint8_t>(kLbTemplateSize, 0);
        body[0] = 7;
        value.insert(value.begin() + kLbTemplates + 4, body.begin(), body.end());
        value.insert(value.end() - 1, kLbTail, 0); // the template's parent and CPU programs
        value.push_back(0);                           // and its keep-alive flag
        const auto number = [&](std::int32_t item) {
            value.resize(value.size() + 4);
            put(value.data() + value.size() - 4, static_cast<std::uint32_t>(item), 4);
        };
        const auto guid = [&](std::uint8_t first) {
            value.push_back(first);
            value.resize(value.size() + 15);
        };
        number(count);
        if (count > 0) {
            guid(container);
            guid(source);
            guid(target);
            number(width);
            value.push_back(signal >= 0 ? 1 : 0);
            if (signal >= 0) guid(static_cast<std::uint8_t>(signal));
        }
        put(value.data() + 8, value.size(), 8);
        return liberafx::loadSpawnablePackage(value.data(), value.size(), package);
    };
    require(withRoute(1, 7, 1, 2, 3, -1) == liberafx::Result::Ok && package.valueRoutes.size() == 1);
    require(package.valueRoutes[0].width == 3 && package.valueRoutes[0].targetNodeId[0] == 2 && !package.valueRoutes[0].signalNodeId);
    require(withRoute(1, 7, 1, 2, 4, 5) == liberafx::Result::Ok && (*package.valueRoutes[0].signalNodeId)[0] == 5);
    require(withRoute(0, 7, 1, 2, 3, -1) == liberafx::Result::InvalidBinary); // no route
    require(withRoute(1, 8, 1, 2, 3, -1) == liberafx::Result::InvalidBinary); // unknown group
    require(withRoute(1, 7, 0, 2, 3, -1) == liberafx::Result::InvalidBinary); // no source, no target, no Signal
    require(withRoute(1, 7, 1, 0, 3, -1) == liberafx::Result::InvalidBinary);
    require(withRoute(1, 7, 1, 2, 3, 0) == liberafx::Result::InvalidBinary);
    require(withRoute(1, 7, 1, 2, 0, -1) == liberafx::Result::InvalidBinary); // width
    require(withRoute(1, 7, 1, 2, 5, -1) == liberafx::Result::InvalidBinary);
    // #180: header flag 4 needs at least one template that ends when idle; this package has no templates.
    auto endWhenIdleOnly = bytes;
    put(endWhenIdleOnly.data() + 20, liberafx::kLbPackageHeaderTemplateEndWhenIdle, 4);
    require(liberafx::loadSpawnablePackage(endWhenIdleOnly.data(), endWhenIdleOnly.size(), package) ==
        liberafx::Result::InvalidBinary);
    // #180: header flag 8 (shared template bodies) needs at least one template that shares a body.
    auto bodiesOnly = bytes;
    put(bodiesOnly.data() + 20, liberafx::kLbPackageHeaderTemplateBodies, 4);
    require(liberafx::loadSpawnablePackage(bodiesOnly.data(), bodiesOnly.size(), package) == liberafx::Result::InvalidBinary);
    // #369: header flag 2048 needs at least one template that says something about its life.
    auto lifeOnly = bytes;
    put(lifeOnly.data() + 20, liberafx::kLbPackageHeaderTemplateLife, 4);
    require(liberafx::loadSpawnablePackage(lifeOnly.data(), lifeOnly.size(), package) == liberafx::Result::InvalidBinary);
    // #377: its bits for a placed effect with Fields of its own: 4, or 4 and 8; 8 alone and any other bit are refused.
    const auto withLife = [&](std::uint8_t bits) {
        constexpr auto kLbTemplates = std::size_t{41}, kLbTemplateSize = std::size_t{54}, kLbTail = std::size_t{5};
        auto value = bytes;
        put(value.data() + 20, liberafx::kLbPackageHeaderTemplateLife, 4);
        put(value.data() + kLbTemplates, 1, 4);
        auto body = std::vector<std::uint8_t>(kLbTemplateSize, 0);
        body[0] = 7;
        value.insert(value.begin() + kLbTemplates + 4, body.begin(), body.end());
        value.insert(value.end() - 1, kLbTail, 0);
        value.push_back(0);
        value.push_back(bits);
        put(value.data() + 8, value.size(), 8);
        return liberafx::loadSpawnablePackage(value.data(), value.size(), package);
    };
    require(withLife(4) == liberafx::Result::Ok && package.templates[0].ownFields && !package.templates[0].fieldsAtMatrix);
    require(withLife(12) == liberafx::Result::Ok && package.templates[0].ownFields && package.templates[0].fieldsAtMatrix);
    for (auto bits : {0, 8, 16, 20, 128}) require(withLife(static_cast<std::uint8_t>(bits)) == liberafx::Result::InvalidBinary);
    // #369: header flag 4096: the id of the effect's own Life Time, never zero.
    auto rootLife = bytes;
    put(rootLife.data() + 20, liberafx::kLbPackageHeaderRootLife, 4);
    require(liberafx::loadSpawnablePackage(rootLife.data(), rootLife.size(), package) == liberafx::Result::InvalidBinary);
    rootLife.resize(rootLife.size() + 16);
    put(rootLife.data() + 8, rootLife.size(), 8);
    require(liberafx::loadSpawnablePackage(rootLife.data(), rootLife.size(), package) == liberafx::Result::InvalidBinary);
    rootLife[rootLife.size() - 16] = 9;
    require(liberafx::loadSpawnablePackage(rootLife.data(), rootLife.size(), package) == liberafx::Result::Ok &&
        package.rootLifeNodeId && (*package.rootLifeNodeId)[0] == 9);
    // #654: header flag 8388608 and the template bit 16: how long the longest Trail is, more than 0 seconds.
    const auto seconds = [&](std::vector<std::uint8_t> value, double length) {
        const auto at = value.size();
        value.resize(at + sizeof length);
        std::memcpy(value.data() + at, &length, sizeof length);
        put(value.data() + 8, value.size(), 8);
        return value;
    };
    auto trailOnly = bytes;
    put(trailOnly.data() + 20, liberafx::kLbPackageHeaderRootTrail, 4);
    require(liberafx::loadSpawnablePackage(trailOnly.data(), trailOnly.size(), package) == liberafx::Result::InvalidBinary);
    for (auto length : {0.0, -1.0, std::numeric_limits<double>::infinity()})
    {
        const auto wrong = seconds(trailOnly, length);
        require(liberafx::loadSpawnablePackage(wrong.data(), wrong.size(), package) == liberafx::Result::InvalidBinary);
    }
    const auto trail = seconds(trailOnly, 0.5);
    require(liberafx::loadSpawnablePackage(trail.data(), trail.size(), package) == liberafx::Result::Ok && package.rootTrailSeconds == 0.5);
    // #376: header flag 16384 needs a group with a name; this package has no groups.
    auto namesOnly = bytes;
    put(namesOnly.data() + 20, liberafx::kLbPackageHeaderGroupNames, 4);
    require(liberafx::loadSpawnablePackage(namesOnly.data(), namesOnly.size(), package) == liberafx::Result::InvalidBinary);
    auto unknownFlag = bytes;
    put(unknownFlag.data() + 20, 16, 4);
    require(liberafx::loadSpawnablePackage(unknownFlag.data(), unknownFlag.size(), package) == liberafx::Result::InvalidBinary);
    for (auto version : {0u, 2u, 5u, 6u, 14u})
    {
        auto other = bytes;
        put(other.data() + 4, version, 2);
        require(liberafx::loadSpawnablePackage(other.data(), other.size(), package) ==
            liberafx::Result::UnsupportedBinary);
    }
    auto raw = std::vector<std::uint8_t>(16 + 96, 0);
    std::memcpy(raw.data(), "LFXB", 4);
    raw[4] = 2;
    raw[6] = 1;
    raw[8] = 1;
    raw[12] = 96;
    raw[16 + 15] = 1;
    raw[16 + 16] = 1;
    raw[16 + 17] = 1;
    std::memset(raw.data() + 16 + 24, 0xff, 8);
    auto current = runtime_test_fixture::promoteSimpleProgram(raw);
    auto program = liberafx::Program{};
    require(liberafx::Program::load(current.data(), current.size(), program) == liberafx::Result::Ok);
    for (auto version : {0u, 2u, 3u, 10u, 11u})
    {
        current[4] = static_cast<std::uint8_t>(version);
        require(liberafx::Program::load(current.data(), current.size(), program) ==
            liberafx::Result::UnsupportedBinary);
    }
    current[4] = static_cast<std::uint8_t>(liberafx::formatVersions::kLbVfxProgram);
    auto oldIo = std::vector<std::uint8_t>(8 + 24 + 2, 0);
    std::memcpy(oldIo.data(), "LFIO", 4);
    oldIo[4] = 1;
    oldIo[8 + 15] = 1;
    oldIo[8 + 17] = 1;
    oldIo[8 + 20] = 1;
    oldIo[8 + 24] = 'a';
    auto events = current.size() - 4; // LFLE ends the program; an old-layout LFIO goes right before it.
    while (std::memcmp(current.data() + events, "LFLE", 4) != 0) --events;
    current.insert(current.begin() + static_cast<std::ptrdiff_t>(events), oldIo.begin(), oldIo.end());
    require(liberafx::Program::load(current.data(), current.size(), program) ==
        liberafx::Result::InvalidBinary);
    return 0;
}
