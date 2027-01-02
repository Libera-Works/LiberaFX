// #201 Shared Point Sets (docs/design/shared-point-sets.md): the registry the shared effect world owns (stable slots,
// Alive, the grace before a slot is free again, schemas, missing attributes, origins), the Point Set table's Shared
// Points source (kind 12) and the EffectWorld / C ABI entry points.
#include "../../Source/PointSets/LbSharedPointSetsInternal.h"
#include "../../Source/Particles/LbCpuParticlesInternal.h"
#include "../TestCheck.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include <algorithm>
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

auto normalOf(const point_set::PointSet& set, std::uint32_t point) -> std::vector<double>
{
    auto out = std::vector<double>(3);
    LIBERAFX_CHECK(set.read(point_set::Location{0, point_set::Domain::Point, point, 0, 0},
                            static_cast<std::uint32_t>(point_set::Attribute::Normal), out.data()) == Result::Ok);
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
    const auto column = [&](std::uint8_t low, std::uint8_t high, std::uint8_t conversion) { table.insert(table.end(), {low, high, conversion}); };
    table.insert(table.end(), {2, 0}); // u16 attributes
    appendText(table, "Flame");
    const auto columnAt = table.size();
    column(0, 0, 0);
    appendText(table, kLbSharedAliveAttribute);
    const auto aliveAt = table.size();
    column(1, 0, 0);
    appendU32(table, 0); // tags
    table.push_back(0);  // not weighted
    appendU32(table, 0); // no rule
    table.push_back(0);  // not sorted
    table.push_back(0);  // not constrained (#193)
    auto library = cpu_particle_detail::PointSetLibrary{};
    LIBERAFX_CHECK(library.load(table) == Result::Ok);
    LIBERAFX_CHECK(library.sources.size() == 1 && library.sources[0]->external == 3);
    LIBERAFX_CHECK(library.sources[0]->sharedNames.size() == 2 && library.sources[0]->sharedAttributes[1].column == 1);
    LIBERAFX_CHECK(library.sources[0]->key == pointSetSharedKey(sharedName(library.sources[0]->slot)));
    LIBERAFX_CHECK(library.sources[0]->sharedAttributes[0].conversion == AttributeConversion::None);
    // #367: the conversion is behind Flame's column; one that does not exist is not a package.
    const auto plainKey = library.sources[0]->slot;
    auto meant = table;
    meant[columnAt] = 5;
    meant[columnAt + 1] = 1; // #356: column 261
    meant[columnAt + 2] = 2;
    auto vectors = cpu_particle_detail::PointSetLibrary{};
    LIBERAFX_CHECK(vectors.load(meant) == Result::Ok);
    LIBERAFX_CHECK(vectors.sources[0]->sharedAttributes[0].column == 261 &&
                   vectors.sources[0]->sharedAttributes[0].conversion == AttributeConversion::Velocity && vectors.sources[0]->slot != plainKey);
    // A Normal goes into the point's own normal: its column number says nothing, so it may be Alive's.
    meant[columnAt] = 1;
    meant[columnAt + 1] = 0;
    meant[columnAt + 2] = 1;
    auto normals = cpu_particle_detail::PointSetLibrary{};
    LIBERAFX_CHECK(normals.load(meant) == Result::Ok);
    meant[columnAt + 2] = 5;
    auto unknown = cpu_particle_detail::PointSetLibrary{};
    LIBERAFX_CHECK(unknown.load(meant) == Result::InvalidBinary);
    // The same column twice, or an invalid name, is not a package.
    auto twice = table;
    twice[aliveAt] = 0; // Alive's column, the same as Flame's
    auto broken = cpu_particle_detail::PointSetLibrary{};
    LIBERAFX_CHECK(broken.load(twice) == Result::InvalidBinary);
}

// #367: what one engine sends for the same thing in the world: right, up and forward in its own axes.
struct Engine final {
    const char* name;
    CoordinateBasis basis;
    double right[3], up[3], forward[3];
};
const Engine kLbEngines[] = {
    {"Unity", CoordinateBasis::unity(), {1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
    {"Unreal", CoordinateBasis::unreal(), {0, 1, 0}, {0, 0, 1}, {1, 0, 0}},
    {"Godot", CoordinateBasis::godot(), {1, 0, 0}, {0, 1, 0}, {0, 0, -1}},
};

// v turned by the quaternion q (x, y, z, w), as every engine and the effect's own nodes do it.
void rotate(const double q[4], const double v[3], double out[3])
{
    const double t[3] = {2 * (q[1] * v[2] - q[2] * v[1]), 2 * (q[2] * v[0] - q[0] * v[2]), 2 * (q[0] * v[1] - q[1] * v[0])};
    out[0] = v[0] + q[3] * t[0] + q[1] * t[2] - q[2] * t[1];
    out[1] = v[1] + q[3] * t[1] + q[2] * t[0] - q[0] * t[2];
    out[2] = v[2] + q[3] * t[2] + q[0] * t[1] - q[1] * t[0];
}

// #367: a normal, a velocity, a rotation and a radius in six directions from each engine: the same effect values.
void runFixedNames()
{
    const double effect[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const auto names = std::vector<std::string>{"Plain", "Normal", "Velocity", "Rotation", "Radius"};
    const auto read = Read{"key", {"A/B"}, {{"Plain", 0}, {"Normal", 0, AttributeConversion::Normal}, {"Velocity", 1, AttributeConversion::Velocity},
        {"Rotation", 2, AttributeConversion::Rotation}, {"Radius", 3, AttributeConversion::Radius}, {kLbSharedAliveAttribute, 4}}};
    const double origin[3] = {10, 20, 30};
    // A turn about no axis in particular: a wrong handedness cannot hide.
    const auto size = std::sqrt(0.2 * 0.2 + 0.5 * 0.5 + 0.3 * 0.3 + 0.7 * 0.7);
    const double turn[4] = {0.2 / size, -0.5 / size, 0.3 / size, 0.7 / size};
    for (const auto& engine : kLbEngines)
    {
        const auto units = engine.basis.unitsPerMetre;
        const auto host = [&](const double v[3], double scale, double out[3]) {
            for (auto i = 0; i < 3; ++i) out[i] = (engine.right[i] * v[0] + engine.up[i] * v[1] + engine.forward[i] * v[2]) * scale;
        };
        double positions[18];
        const std::uint64_t ids[] = {5, 3, 1, 0, 2, 4}; // in no order
        float values[6 * 5 * 4];
        for (auto p = 0; p < 6; ++p)
        {
            const double place[3] = {11.0 + p, 22, 33};
            double aim[3], velocity[3], turned[3];
            std::copy_n(place, 3, positions + p * 3); // the effect world converts positions before the registry gets them
            host(effect[p], 1, aim);
            host(effect[p], 3 * units, velocity);
            rotate(turn, aim, turned); // the engine turns its own direction with its own quaternion
            const double lanes[5][4] = {{aim[0], aim[1], aim[2], 9}, {turned[0], turned[1], turned[2], 9},
                {velocity[0], velocity[1], velocity[2], 9}, {turn[0], turn[1], turn[2], turn[3]}, {units, 2 * units, 3 * units, 4 * units}};
            for (auto a = 0; a < 5; ++a)
                for (auto lane = 0; lane < 4; ++lane) values[(p * 5 + a) * 4 + lane] = static_cast<float>(lanes[a][lane]);
        }
        auto registry = Registry{};
        LIBERAFX_CHECK(registry.setPoints(1, "A/B", positions, ids, 6, names, values, engine.basis) == Result::Ok);
        auto current = std::shared_ptr<const point_set::PointSet>{};
        const auto check = [&](const point_set::PointSet& set, double alive) {
            for (auto p = 0; p < 6; ++p)
            {
                const auto plain = user(set, p, 0), velocity = user(set, p, 1), rotation = user(set, p, 2), radius = user(set, p, 3);
                const auto normal = normalOf(set, p), place = position(set, p);
                for (auto lane = 0; lane < 4; ++lane) LIBERAFX_CHECK(plain[lane] == values[p * 5 * 4 + lane]); // to the bit
                const double expected[3] = {1.0 + p, 2, 3};
                double again[3];
                rotate(rotation.data(), effect[p], again);
                for (auto i = 0; i < 3; ++i)
                {
                    LIBERAFX_CHECK(near(velocity[i], 3 * effect[p][i]) && near(place[i], expected[i], 1e-4));
                    LIBERAFX_CHECK(near(again[i], normal[i])); // turned here = turned in the engine
                }
                for (auto lane = 0; lane < 4; ++lane) LIBERAFX_CHECK(near(radius[lane], lane + 1));
                LIBERAFX_CHECK(velocity[3] == 9 && near(rotation[3], turn[3]));
                LIBERAFX_CHECK(user(set, p, 4)[0] == alive);
            }
        };
        auto set = advance(registry, read, origin, current);
        check(*set, 1);
        // Its values stay what they are while the points fade (a name without a fixed schema forgets it with its last publisher).
        LIBERAFX_CHECK(registry.setSchema("A/B", names, true) == Result::Ok);
        LIBERAFX_CHECK(registry.removePublisher(1) == Result::Ok);
        check(*advance(registry, read, origin, current), 0);
    }
    // Two engines' axes under one name: each point by its own publisher's.
    auto registry = Registry{};
    const std::uint64_t id[] = {1};
    const double at[3] = {};
    for (auto e = 0; e < 3; ++e)
    {
        float value[8]{};
        for (auto i = 0; i < 3; ++i)
        {
            value[i] = static_cast<float>(kLbEngines[e].forward[i] * kLbEngines[e].basis.unitsPerMetre);
            value[4 + i] = static_cast<float>(kLbEngines[e].right[i]);
        }
        LIBERAFX_CHECK(registry.setPoints(e + 1, "A/B", at, id, 1, {"Velocity", "Normal"}, value, kLbEngines[e].basis) == Result::Ok);
    }
    auto current = std::shared_ptr<const point_set::PointSet>{};
    const auto set = advance(registry, Read{"k", {"A/B"}, {{"Velocity", 0, AttributeConversion::Velocity}, {"Normal", 0, AttributeConversion::Normal}}}, at, current);
    for (auto e = 0u; e < 3; ++e)
        LIBERAFX_CHECK(near(user(*set, e, 0)[0], 0) && near(user(*set, e, 0)[1], 0) && near(user(*set, e, 0)[2], 1) &&
                       near(normalOf(*set, e)[0], 1) && near(normalOf(*set, e)[1], 0) && near(normalOf(*set, e)[2], 0));
    // The quick map gives the bits of convertCoordinates, in every basis there is.
    const double sample[3] = {1.25, -7.1, 0.3};
    for (auto code = 0; code < 6 * 6 * 6; ++code)
    {
        const auto axis = [](int item) { return item < 3 ? item + 1 : 2 - item; };
        const auto basis = CoordinateBasis{{axis(code % 6), axis(code / 6 % 6), axis(code / 36)}, 100};
        if (!validCoordinateBasis(basis)) continue;
        const auto map = HostToEffect{basis};
        const std::pair<SpatialValueKind, double> kinds[] = {{SpatialValueKind::Position, map.metresPerUnit},
            {SpatialValueKind::Vector, map.metresPerUnit}, {SpatialValueKind::Direction, 1}, {SpatialValueKind::AngularVector, map.mirror}};
        for (const auto& [kind, scale] : kinds)
        {
            double slow[3], quick[3];
            LIBERAFX_CHECK(convertCoordinates(basis, kind, false, sample, 3, slow) == Result::Ok);
            map.turn(sample, scale, quick);
            LIBERAFX_CHECK(slow[0] == quick[0] && slow[1] == quick[1] && slow[2] == quick[2]);
        }
    }
    // An id twice is refused in any order.
    const double three[9] = {};
    for (const auto& twice : {std::vector<std::uint64_t>{1, 1, 2}, std::vector<std::uint64_t>{2, 1, 2}})
        LIBERAFX_CHECK(registry.setPoints(9, "A/B", three, twice.data(), 3, {}, nullptr) == Result::InvalidArgument);
}

// The shared effect world: host coordinates converted once (an Unreal basis: centimetres, Z up).
// #203 stage C: a name effects read that nothing (accepted) fills is a dangling read until a publisher arrives.
void runDangling()
{
    auto registry = Registry{};
    const auto read = Read{"key", {sharedName("Castle/Torches"), sharedName("SM_Chandelier_A/Candles")}, {{kLbSharedAliveAttribute, 0}}};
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

// #593: the names are numbers here. Two texts with one number (NameIdTests.cpp): the second one gets no points and is no error.
void runClash()
{
    const auto first = sharedName("gMPflVXtwGDXbIhP73TX"), second = sharedName("LtHf1prlU1bCeYZEdqWf");
    LIBERAFX_CHECK(first && !second);
    auto registry = Registry{};
    const double a[] = {0, 1, 0}, b[] = {0, 5, 0}, origin[] = {0, 0, 0};
    const std::uint64_t ids[] = {1};
    LIBERAFX_CHECK(registry.setPoints(1, first, a, ids, 1, {}, nullptr) == Result::Ok);
    LIBERAFX_CHECK(registry.setPoints(2, "LtHf1prlU1bCeYZEdqWf", b, ids, 1, {}, nullptr) == Result::Ok && registry.nameCount() == 1);
    auto current = std::shared_ptr<const point_set::PointSet>{};
    const auto both = advance(registry, Read{"key", {second, first}, {}}, origin, current);
    LIBERAFX_CHECK(both->count(point_set::Domain::Point) == 1 && position(*both, 0)[1] == 1);
    LIBERAFX_CHECK(registry.danglingReads().empty());
    // A number that nobody registered is no name either, and attributes need names.
    LIBERAFX_CHECK(registry.setPoints(1, NameId{"Nobody/Registered/This"}, a, ids, 1, {}, nullptr) == Result::InvalidArgument);
    const NameId attributes[] = {second};
    const float value[] = {1, 0, 0, 0};
    LIBERAFX_CHECK(registry.setPoints(1, first, a, ids, 1, {attributes, 1}, value) == Result::InvalidArgument);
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
    // #593: by number it is the same name.
    const NameId numbers[] = {sharedName("Strength")};
    const double two[] = {100, 200, 300, 1, 2, 3};
    const std::uint64_t twoIds[] = {1, 2};
    const float twoValues[] = {1, 0, 0, 0, 2, 0, 0, 0};
    LIBERAFX_CHECK(world->setSharedPoints(1, sharedName("SM_Chandelier_A/Candles"), two, twoIds, 2, {numbers, 1}, twoValues, basis) == Result::Ok);
    LIBERAFX_CHECK(world->sharedPointStats("SM_Chandelier_A/Candles", stats) == Result::Ok && stats.points == 2 && stats.publishers == 1);
    LIBERAFX_CHECK(world->removeSharedPointPublisher(1) == Result::Ok);
    LIBERAFX_CHECK(world->sharedPointStats("SM_Chandelier_A/Candles", stats) == Result::Ok && stats.publishers == 0);
    // #356: a name carries as many attributes as one wants.
    auto texts = std::vector<std::string>{};
    for (auto index = 0; index < 40; ++index) texts.push_back("A" + std::to_string(index));
    auto many = std::vector<const char*>{};
    for (const auto& text : texts) many.push_back(text.c_str());
    const auto manyValues = std::vector<float>(40 * 4, 1.0f);
    LIBERAFX_CHECK(world->setSharedPointSchema("Wide", many.data(), many.size(), true) == Result::Ok);
    LIBERAFX_CHECK(world->setSharedPoints(2, "Wide", positions, ids, 1, many.data(), many.size(), manyValues.data(), basis) == Result::Ok);
    LIBERAFX_CHECK(world->sharedPointStats("Wide", stats) == Result::Ok && stats.publishers == 1 && stats.rejectedPublishers == 0);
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
    runFixedNames();
    runTable();
    runDangling();
    runClash();
    runWorld();
    std::puts("shared point sets: ok");
    return 0;
}
