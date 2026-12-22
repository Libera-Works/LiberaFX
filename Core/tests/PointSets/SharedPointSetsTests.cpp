// #201 Shared Point Sets (docs/design/shared-point-sets.md): the registry the shared effect world owns (stable slots,
// Alive, the grace before a slot is free again, schemas, missing attributes, origins), the Point Set table's Shared
// Points source (kind 12) and the EffectWorld / C ABI entry points.
#include "../../Source/PointSets/LbSharedPointSetsInternal.h"
#include "../../Source/Particles/LbCpuParticlesInternal.h"
#include "../TestCheck.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace liberafx;
using namespace liberafx::shared_points;

namespace shared_point_sets_tests_detail {
const auto kLbTestHost = reinterpret_cast<const void*>(std::uintptr_t{0x1000});

auto position(const point_set::PointSet& set, std::uint32_t point) -> std::vector<double>
{
    auto out = std::vector<double>(3);
    LIBERAFX_CHECK(set.read(point_set::Location{0, point_set::Domain::Point, point, 0, 0},
                            static_cast<std::uint32_t>(point_set::Attribute::Position), out.data()) == Result::Ok);
    return out;
}

auto user(const point_set::PointSet& set, std::uint32_t point, std::uint32_t column) -> std::vector<double>
{
    const auto* columns = set.userColumns();
    LIBERAFX_CHECK(columns && column < columns->size() && (*columns)[column].size() > std::size_t{point} * 4 + 3);
    const auto* lanes = (*columns)[column].data() + std::size_t{point} * 4;
    return {lanes[0], lanes[1], lanes[2], lanes[3]};
}

auto near(double a, double b, double tolerance = 1e-5) -> bool { return std::abs(a - b) <= tolerance; }

auto advance(Registry& registry, const Read& read, const double origin[3], std::shared_ptr<const point_set::PointSet>& current)
    -> std::shared_ptr<const point_set::PointSet>
{
    registry.beginAdvance();
    auto built = std::shared_ptr<const point_set::PointSet>{};
    LIBERAFX_CHECK(registry.build(kLbTestHost, read, origin, current, built) == Result::Ok && built);
    registry.endAdvance();
    current = built;
    return built;
}

// Three candles of one chandelier and two of another under one name: slots stay with their candle when one goes,
// the gone candle reads Alive 0 at its last position for the grace, then its slot is taken by the next new candle.
void runSlots()
{
    auto registry = Registry{};
    const auto names = std::vector<std::string>{"Flame"};
    const double a[] = {0, 1, 0, 1, 1, 0, 2, 1, 0};
    const std::uint64_t aIds[] = {10, 11, 12};
    const float aValues[] = {0.5f, 0, 0, 0, 0.6f, 0, 0, 0, 0.7f, 0, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(1, "SM_Chandelier_A/Candles", a, aIds, 3, names, aValues) == Result::Ok);
    const double b[] = {5, 2, 0, 6, 2, 0};
    const std::uint64_t bIds[] = {1, 2};
    const float bValues[] = {1, 0, 0, 0, 1, 0, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(2, "SM_Chandelier_A/Candles", b, bIds, 2, names, bValues) == Result::Ok);

    const auto read = Read{"key", {"SM_Chandelier_A/Candles"}, {{"Flame", 0}, {kLbSharedAliveAttribute, 1}}};
    const double origin[3] = {0, 0, 0};
    auto current = std::shared_ptr<const point_set::PointSet>{};
    auto set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(set->count(point_set::Domain::Point) == 5);
    const auto third = position(*set, 2);
    LIBERAFX_CHECK(near(third[0], 2) && near(third[1], 1));
    LIBERAFX_CHECK(near(user(*set, 1, 0)[0], 0.6) && near(user(*set, 4, 1)[0], 1));

    // Nothing changed: the same set again, nothing to publish.
    LIBERAFX_CHECK(advance(registry, read, origin, current) == set);

    // Candle 11 goes out: its slot keeps index 1, Alive 0, the last position; the others keep their slots.
    const double a2[] = {0, 1, 0, 2, 1, 0};
    const std::uint64_t a2Ids[] = {10, 12};
    const float a2Values[] = {0.5f, 0, 0, 0, 0.7f, 0, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(1, "SM_Chandelier_A/Candles", a2, a2Ids, 2, names, a2Values) == Result::Ok);
    set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(set->count(point_set::Domain::Point) == 5);
    LIBERAFX_CHECK(near(user(*set, 1, 1)[0], 0) && near(position(*set, 1)[0], 1));
    LIBERAFX_CHECK(near(user(*set, 2, 1)[0], 1) && near(position(*set, 2)[0], 2));
    LIBERAFX_CHECK(near(user(*set, 3, 1)[0], 1) && near(position(*set, 3)[0], 5));

    // A new candle during the grace takes a fresh slot, never the one still fading.
    const double a3[] = {0, 1, 0, 2, 1, 0, 9, 1, 0};
    const std::uint64_t a3Ids[] = {10, 12, 13};
    const float a3Values[] = {0.5f, 0, 0, 0, 0.7f, 0, 0, 0, 0.9f, 0, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(1, "SM_Chandelier_A/Candles", a3, a3Ids, 3, names, a3Values) == Result::Ok);
    set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(set->count(point_set::Domain::Point) == 6 && near(position(*set, 5)[0], 9));
    LIBERAFX_CHECK(near(user(*set, 1, 1)[0], 0));

    // After the grace the faded slot is free; the next new candle takes it.
    for (auto i = 0u; i < kLbSharedPointSlotGrace; ++i) set = advance(registry, read, origin, current);
    const double a4[] = {0, 1, 0, 2, 1, 0, 9, 1, 0, 7, 1, 0};
    const std::uint64_t a4Ids[] = {10, 12, 13, 14};
    const float a4Values[] = {0.5f, 0, 0, 0, 0.7f, 0, 0, 0, 0.9f, 0, 0, 0, 0.3f, 0, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(1, "SM_Chandelier_A/Candles", a4, a4Ids, 4, names, a4Values) == Result::Ok);
    set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(set->count(point_set::Domain::Point) == 6);
    LIBERAFX_CHECK(near(position(*set, 1)[0], 7) && near(user(*set, 1, 1)[0], 1) && near(user(*set, 1, 0)[0], 0.3));

    auto stats = NameStats{};
    LIBERAFX_CHECK(registry.stats("SM_Chandelier_A/Candles", stats) == Result::Ok);
    LIBERAFX_CHECK(stats.publishers == 2 && stats.points == 6 && stats.readers == 1 && stats.rejectedPublishers == 0);

    // A destroyed chandelier: all its candles fade, the other's stay.
    LIBERAFX_CHECK(registry.removePublisher(2) == Result::Ok);
    set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(near(user(*set, 3, 1)[0], 0) && near(user(*set, 4, 1)[0], 0) && near(user(*set, 0, 1)[0], 1));
}

// #374: a point in the middle of a publisher's list that is not there (a socket the mesh lacks) keeps its place with
// Alive 0, from the start and later, so the points after it never move up.
void runAbsent()
{
    auto registry = Registry{};
    const auto names = std::vector<std::string>{"Flame", kLbSharedAliveAttribute};
    const double points[] = {1, 0, 0, 9, 9, 9, 3, 0, 0};
    const std::uint64_t ids[] = {0, 1, 2};
    const float missing[] = {0.1f, 0, 0, 0, 1, 0, 0, 0, 0.2f, 0, 0, 0, 0, 0, 0, 0, 0.3f, 0, 0, 0, 1, 0, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(1, "Hero/Hands", points, ids, 3, names, missing) == Result::Ok);
    // The second publisher does not send Alive: it is not part of the schema.
    const double other[] = {7, 0, 0};
    const float otherValue[] = {0.7f, 0, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(2, "Hero/Hands", other, ids, 1, {"Flame"}, otherValue) == Result::Ok);
    const auto read = Read{"key", {"Hero/Hands"}, {{"Flame", 0}, {kLbSharedAliveAttribute, 1}}};
    const double origin[3] = {0, 0, 0};
    auto current = std::shared_ptr<const point_set::PointSet>{};
    auto set = advance(registry, read, origin, current);
    // Far longer than the grace: the place is kept as long as it is published.
    for (auto i = 0u; i < kLbSharedPointSlotGrace + 5; ++i)
    {
        LIBERAFX_CHECK(registry.setPoints(1, "Hero/Hands", points, ids, 3, names, missing) == Result::Ok);
        set = advance(registry, read, origin, current);
    }
    LIBERAFX_CHECK(set->count(point_set::Domain::Point) == 4);
    LIBERAFX_CHECK(near(position(*set, 0)[0], 1) && near(user(*set, 0, 1)[0], 1) && near(user(*set, 0, 0)[0], 0.1));
    LIBERAFX_CHECK(near(position(*set, 1)[0], 9) && near(user(*set, 1, 1)[0], 0));
    LIBERAFX_CHECK(near(position(*set, 2)[0], 3) && near(user(*set, 2, 1)[0], 1) && near(user(*set, 2, 0)[0], 0.3));
    LIBERAFX_CHECK(near(position(*set, 3)[0], 7) && near(user(*set, 3, 1)[0], 1));
    LIBERAFX_CHECK(set->chains() && set->chains()->points.size() == 3); // no chain hangs from a place without a point
    auto stats = NameStats{};
    LIBERAFX_CHECK(registry.stats("Hero/Hands", stats) == Result::Ok && stats.publishers == 2 && stats.points == 3);

    // The socket appears, then goes again: the place stays, now with the last position the point had.
    const float all[] = {0.1f, 0, 0, 0, 1, 0, 0, 0, 0.2f, 0, 0, 0, 1, 0, 0, 0, 0.3f, 0, 0, 0, 1, 0, 0, 0};
    const double found[] = {1, 0, 0, 2, 0, 0, 3, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(1, "Hero/Hands", found, ids, 3, names, all) == Result::Ok);
    set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(near(position(*set, 1)[0], 2) && near(user(*set, 1, 1)[0], 1));
    LIBERAFX_CHECK(registry.setPoints(1, "Hero/Hands", points, ids, 3, names, missing) == Result::Ok);
    set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(near(position(*set, 1)[0], 2) && near(user(*set, 1, 1)[0], 0) && near(position(*set, 2)[0], 3));
    // The whole publisher goes in the next frame: this point still has its grace like the others.
    LIBERAFX_CHECK(registry.removePublisher(1) == Result::Ok);
    set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(near(position(*set, 1)[0], 2) && near(position(*set, 2)[0], 3) && near(position(*set, 3)[0], 7));
}

// Every effect gets the points relative to its own origin (#144), from the same absolute positions.
void runOrigins()
{
    auto registry = Registry{};
    const double points[] = {1000.5, 2, -3};
    const std::uint64_t ids[] = {7};
    LIBERAFX_CHECK(registry.setPoints(9, "SM_Hemisphere/Bottom", points, ids, 1, {}, nullptr) == Result::Ok);
    const auto read = Read{"key", {"SM_Hemisphere/Bottom"}, {}};
    const double far[3] = {1000, 0, 0}, zero[3] = {0, 0, 0};
    auto current = std::shared_ptr<const point_set::PointSet>{};
    registry.beginAdvance();
    auto first = std::shared_ptr<const point_set::PointSet>{}, second = std::shared_ptr<const point_set::PointSet>{};
    LIBERAFX_CHECK(registry.build(kLbTestHost, read, far, current, first) == Result::Ok);
    LIBERAFX_CHECK(registry.build(reinterpret_cast<const void*>(std::uintptr_t{0x2000}), read, zero, current, second) == Result::Ok);
    registry.endAdvance();
    LIBERAFX_CHECK(near(position(*first, 0)[0], 0.5) && near(position(*second, 0)[0], 1000.5, 1e-3));
}

// Schemas: the first publisher fixes the attribute names; a mismatching publisher is kept but not merged; a reader
// asking for an attribute the name lacks reads 0 and is counted; an explicit schema re-checks every publisher.
void runSchemas()
{
    auto registry = Registry{};
    const double one[] = {0, 0, 0};
    const std::uint64_t ids[] = {1};
    const float value[] = {2, 0, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(1, "Castle/Torch", one, ids, 1, {"Strength"}, value) == Result::Ok);
    LIBERAFX_CHECK(registry.setPoints(2, "Castle/Torch", one, ids, 1, {"Size"}, value) == Result::InvalidValueType);
    const auto read = Read{"key", {"Castle/Torch"}, {{"Strength", 0}, {"Seed", 2}}};
    const double origin[3] = {};
    auto current = std::shared_ptr<const point_set::PointSet>{};
    auto set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(set->count(point_set::Domain::Point) == 1 && near(user(*set, 0, 0)[0], 2) && near(user(*set, 0, 2)[0], 0));
    auto stats = NameStats{};
    LIBERAFX_CHECK(registry.stats("Castle/Torch", stats) == Result::Ok);
    LIBERAFX_CHECK(stats.publishers == 1 && stats.rejectedPublishers == 1 && stats.missingAttributes == 1);
    // The registry fixes {Size}: now publisher 2 is merged and publisher 1 is not.
    LIBERAFX_CHECK(registry.setSchema("Castle/Torch", {"Size"}, true) == Result::Ok);
    set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(registry.stats("Castle/Torch", stats) == Result::Ok);
    LIBERAFX_CHECK(stats.publishers == 1 && stats.rejectedPublishers == 1 && stats.explicitSchema && stats.missingAttributes == 2);
    // Invalid input never reaches the registry.
    LIBERAFX_CHECK(registry.setPoints(1, "/Bad", one, ids, 1, {}, nullptr) == Result::InvalidArgument);
    LIBERAFX_CHECK(registry.setPoints(1, "Bad//Name", one, ids, 1, {}, nullptr) == Result::InvalidArgument);
    LIBERAFX_CHECK(registry.setPoints(1, "Castle/Torch", one, ids, 1, {kLbSharedAliveAttribute, kLbSharedAliveAttribute}, value) == Result::InvalidArgument);
    const std::uint64_t twice[] = {4, 4};
    const double two[] = {0, 0, 0, 1, 1, 1};
    LIBERAFX_CHECK(registry.setPoints(1, "Castle/Torch", two, twice, 2, {}, nullptr) == Result::InvalidArgument);
    const double bad[] = {NAN, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(1, "Castle/Torch", bad, ids, 1, {}, nullptr) == Result::NonFinite);
}

// No publisher: an empty set, the reader counted, nothing fails.
void runMissing()
{
    auto registry = Registry{};
    const auto read = Read{"key", {"FX_Torch/Embers"}, {{kLbSharedAliveAttribute, 0}}};
    const double origin[3] = {};
    auto current = std::shared_ptr<const point_set::PointSet>{};
    const auto set = advance(registry, read, origin, current);
    LIBERAFX_CHECK(set->count(point_set::Domain::Point) == 0);
    auto stats = NameStats{};
    LIBERAFX_CHECK(registry.stats("FX_Torch/Embers", stats) == Result::Ok && stats.readers == 1 && stats.publishers == 0);
}

void appendU32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    for (auto shift = 0; shift < 32; shift += 8) out.push_back(static_cast<std::uint8_t>(value >> shift));
}
void appendText(std::vector<std::uint8_t>& out, const std::string& text)
{
    appendU32(out, static_cast<std::uint32_t>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}

// The Point Set table's Shared Points source (kind 12): names, attribute columns, one key per distinct read.
void runTable()
{
    auto table = std::vector<std::uint8_t>{'L', 'F', 'P', 'S'};
    appendU32(table, 1);
    table.push_back(0); // flags
    table.push_back(12);
    table.push_back(2);
    appendText(table, "SM_Chandelier_A/Candles");
    appendText(table, "SM_Chandelier_B/Candles");
    table.push_back(2);
    appendText(table, "Flame");
    table.push_back(0);
    appendText(table, kLbSharedAliveAttribute);
    table.push_back(1);
    appendU32(table, 0); // tags
    table.push_back(0);  // not weighted
    appendU32(table, 0); // no rule
    table.push_back(0);  // not sorted
    table.push_back(0);  // not constrained (#193)
    auto library = cpu_particle_detail::PointSetLibrary{};
    LIBERAFX_CHECK(library.load(table) == Result::Ok);
    LIBERAFX_CHECK(library.sources.size() == 1 && library.sources[0]->external == 3);
    LIBERAFX_CHECK(library.sources[0]->sharedNames.size() == 2 && library.sources[0]->sharedAttributes[1].second == 1);
    LIBERAFX_CHECK(library.sources[0]->meshIdentity == pointSetSharedKey(library.sources[0]->slot));
    // The same column twice, or an invalid name, is not a package.
    auto twice = table;
    twice[twice.size() - 12] = 0; // Alive's column, the same as Flame's
    auto broken = cpu_particle_detail::PointSetLibrary{};
    LIBERAFX_CHECK(broken.load(twice) == Result::InvalidBinary);
}

// The shared effect world: host coordinates converted once (an Unreal basis: centimetres, Z up).
// #203 stage C: a name effects read that nothing (accepted) fills is a dangling read until a publisher arrives.
void runDangling()
{
    auto registry = Registry{};
    const auto read = Read{"key", {"Castle/Torches", "SM_Chandelier_A/Candles"}, {{kLbSharedAliveAttribute, 0}}};
    const double origin[3] = {0, 0, 0};
    auto current = std::shared_ptr<const point_set::PointSet>{};
    registry.beginAdvance();
    LIBERAFX_CHECK(registry.danglingReads().empty()); // nothing read yet this advance
    registry.endAdvance();
    (void)advance(registry, read, origin, current);
    LIBERAFX_CHECK((registry.danglingReads() == std::vector<std::string>{"Castle/Torches", "SM_Chandelier_A/Candles"}));
    const double a[] = {0, 1, 0};
    const std::uint64_t ids[] = {1};
    LIBERAFX_CHECK(registry.setPoints(1, "SM_Chandelier_A/Candles", a, ids, 1, {}, nullptr) == Result::Ok);
    (void)advance(registry, read, origin, current);
    LIBERAFX_CHECK((registry.danglingReads() == std::vector<std::string>{"Castle/Torches"}));
    // A rejected publisher fills nothing.
    LIBERAFX_CHECK(registry.setSchema("Castle/Torches", {"Flame"}, true) == Result::Ok);
    LIBERAFX_CHECK(registry.setPoints(2, "Castle/Torches", a, ids, 1, {}, nullptr) == Result::InvalidValueType);
    (void)advance(registry, read, origin, current);
    LIBERAFX_CHECK((registry.danglingReads() == std::vector<std::string>{"Castle/Torches"}));
}

void runWorld()
{
    auto world = std::unique_ptr<EffectWorld>{};
    LIBERAFX_CHECK(EffectWorld::create({}, world) == Result::Ok);
    const auto basis = CoordinateBasis{{2, 3, 1}, 100};
    const double positions[] = {100, 200, 300};
    const std::uint64_t ids[] = {1};
    const char* attributes[] = {"Strength"};
    const float values[] = {1, 0, 0, 0};
    LIBERAFX_CHECK(world->setSharedPoints(1, "SM_Chandelier_A/Candles", positions, ids, 1, attributes, 1, values, basis) == Result::Ok);
    auto stats = NameStats{};
    LIBERAFX_CHECK(world->sharedPointStats("SM_Chandelier_A/Candles", stats) == Result::Ok && stats.points == 1 && !stats.explicitSchema);
    LIBERAFX_CHECK(world->setSharedPointSchema("SM_Chandelier_A/Candles", attributes, 1, true) == Result::Ok);
    LIBERAFX_CHECK(world->sharedPointStats("SM_Chandelier_A/Candles", stats) == Result::Ok && stats.explicitSchema);
    LIBERAFX_CHECK(world->removeSharedPointPublisher(1) == Result::Ok);
    LIBERAFX_CHECK(world->sharedPointStats("SM_Chandelier_A/Candles", stats) == Result::Ok && stats.publishers == 0);
    LIBERAFX_CHECK(world->setSharedPoints(1, nullptr, positions, ids, 1, nullptr, 0, nullptr, basis) == Result::InvalidArgument);
    // An effect with no shared reads still advances (nothing to hand over).
    auto frames = std::vector<EffectFrame>{};
    LIBERAFX_CHECK(world->advance(frames.data(), 0, 1 / 60.0) == Result::Ok);
    auto dangling = std::size_t{99};
    LIBERAFX_CHECK(world->danglingSharedReads(dangling) == Result::Ok && dangling == 0);
    char name[8]{};
    auto length = std::size_t{};
    LIBERAFX_CHECK(world->danglingSharedRead(0, name, sizeof(name), length) == Result::InvalidArgument);
}
} // namespace shared_point_sets_tests_detail
using namespace shared_point_sets_tests_detail;

int main()
{
    runSlots();
    runAbsent();
    runOrigins();
    runSchemas();
    runMissing();
    runTable();
    runDangling();
    runWorld();
    std::puts("shared point sets: ok");
    return 0;
}
