#include "../../Source/Particles/LbCpuParticlesInternal.h"
#include "../Procedural/ModelPacket.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/LiberaFX.h"
#include <array>
#include "../TestCheck.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace liberafx;
using namespace liberafx::point_set;

namespace {
auto view(const std::vector<LiberaProceduralModelVertex>& vertices, const std::vector<std::uint32_t>& indices) {
    auto result = LiberaProceduralModelView{};
    result.vertices = vertices.data();
    result.indices = indices.data();
    result.vertexCount = static_cast<std::uint32_t>(vertices.size());
    result.indexCount = static_cast<std::uint32_t>(indices.size());
    return result;
}

// #192: a table with one Point Set of a Procedural Model.
auto modelTable(const std::vector<std::uint8_t>& definition) {
    auto table = std::vector<std::uint8_t>{'L', 'F', 'P', 'S'};
    const auto u32 = [&](std::uint32_t value) {
        for (auto shift = 0u; shift < 32; shift += 8) table.push_back(static_cast<std::uint8_t>(value >> shift));
    };
    u32(1);
    table.push_back(0); // flags
    table.push_back(0); // a Procedural Model
    u32(static_cast<std::uint32_t>(definition.size()));
    table.insert(table.end(), definition.begin(), definition.end());
    u32(0);             // tags
    table.push_back(0); // not weighted
    u32(0);             // no rule
    table.push_back(0); // not sorted
    table.push_back(0); // not constrained
    return table;
}

// #539 and #356: the attributes of the parts of a curve, as many as one wants, with the numbers of an effect and with the names of a library.
void manyPartColumns() {
    const auto load = [](cpu_particle_detail::PointSetLibrary& library, std::uint32_t columns, bool named) {
        auto table = std::vector<std::uint8_t>{'L', 'F', 'P', 'S', 1, 0, 0, 0, 0, 5}; // one set, no flags, a curve
        const auto put = [&](std::uint32_t value, int bytes) {
            for (auto index = 0; index < bytes; ++index) table.push_back(static_cast<std::uint8_t>(value >> index * 8));
        };
        const auto number = [&](float value) {
            auto bits = std::uint32_t{};
            std::memcpy(&bits, &value, 4);
            put(bits, 4);
        };
        put(1, 1); // Catmull-Rom
        put(4, 1); // open, with parts
        put(2, 4);
        for (auto knot = 0; knot < 2; ++knot)
            for (auto value = 0; value < 16; ++value) number(value == 0 ? static_cast<float>(knot) : value == 10 || value > 12 ? 1.0f : 0.0f); // up and scale
        put(1, 4); // one part
        put(1, 4); // of one strip
        put(columns | (named ? 0x8000u : 0u), 2);
        for (auto column = 0u; column < columns; ++column) {
            if (named) {
                const auto name = "V" + std::to_string(column);
                put(static_cast<std::uint32_t>(name.size()), 1);
                table.insert(table.end(), name.begin(), name.end());
            }
            else put(column, 2);
            put(1, 1);
            for (auto lane = 0; lane < 4; ++lane) number(lane == 0 ? static_cast<float>(column) : 0.0f);
        }
        put(0, 4); // tags
        put(0, 1); // not weighted
        put(0, 4); // no rule
        put(0, 2); // not sorted, not constrained
        return library.load(table);
    };
    for (const auto count : {1u, 127u, 128u, 200u, 300u}) {
        auto library = cpu_particle_detail::PointSetLibrary{}, names = cpu_particle_detail::PointSetLibrary{};
        LIBERAFX_CHECK(load(library, count, false) == Result::Ok && library.sources.size() == 1);
        const auto* columns = library.sources[0]->set->userColumns();
        LIBERAFX_CHECK(columns && columns->size() == count && columns->back().size() == 8 && columns->back()[0] == static_cast<float>(count - 1) &&
            columns->back()[4] == static_cast<float>(count - 1));
        // Names that the effect does not read are left out, each one to its end.
        LIBERAFX_CHECK(load(names, count, true) == Result::Ok && names.sources.size() == 1 && !names.sources[0]->set->hasUserColumn(0));
    }
}

void models() {
    auto wave = LiberaProceduralModelModifier{};
    wave.kind = LIBERA_MOD_WAVE; wave.axis = 1; wave.flags = LIBERA_MOD_ENABLED; wave.count = 1;
    wave.values[0] = .1f; wave.values[1] = 2;
    const auto sphere = model_packet::simpleShape(LIBERA_SHAPE_SPHERE);
    auto fixed = cpu_particle_detail::PointSetLibrary{}, moving = cpu_particle_detail::PointSetLibrary{};
    LIBERAFX_CHECK(fixed.load(modelTable(model_packet::write(sphere, {wave}))) == Result::Ok);
    wave.values[3] = 1;
    LIBERAFX_CHECK(moving.load(modelTable(model_packet::write(sphere, {wave}))) == Result::Ok);
    const auto still = fixed.sources[0]->set, first = moving.sources[0]->set;
    LIBERAFX_CHECK(still->count(Domain::Point) == 9 * 5 && !fixed.sources[0]->sharedKey.empty());
    LIBERAFX_CHECK(first->count(Domain::Point) == 9 * 5 && moving.sources[0]->sharedKey.empty());
    LIBERAFX_CHECK(fixed.refresh(.5) == Result::Ok && moving.refresh(.5) == Result::Ok);
    LIBERAFX_CHECK(fixed.sources[0]->set == still && moving.sources[0]->set != first);
    // A Twist with a Speed moves its points too: half a second at 90 degrees a second is an eighth of a turn.
    auto twist = LiberaProceduralModelModifier{};
    twist.kind = LIBERA_MOD_TWIST; twist.axis = 1; twist.flags = LIBERA_MOD_ENABLED; twist.count = 1;
    twist.values[0] = 45;
    auto held = cpu_particle_detail::PointSetLibrary{}, turning = cpu_particle_detail::PointSetLibrary{};
    LIBERAFX_CHECK(held.load(modelTable(model_packet::write(sphere, {twist}))) == Result::Ok);
    twist.values[1] = 90;
    LIBERAFX_CHECK(turning.load(modelTable(model_packet::write(sphere, {twist}))) == Result::Ok);
    LIBERAFX_CHECK(!held.sources[0]->sharedKey.empty() && turning.sources[0]->sharedKey.empty());
    LIBERAFX_CHECK(held.refresh(.5) == Result::Ok && turning.refresh(.5) == Result::Ok);
    auto farthest = 0.0;
    for (auto i = 0u; i < turning.sources[0]->set->count(Domain::Point); ++i)
    {
        double before[4] = {}, after[4] = {};
        LIBERAFX_CHECK(held.sources[0]->set->read({0, Domain::Point, i, 0, 0}, 0, before) == Result::Ok &&
            turning.sources[0]->set->read({0, Domain::Point, i, 0, 0}, 0, after) == Result::Ok);
        const auto radius = std::hypot(before[0], before[2]);
        const auto moved = std::hypot(after[0] - before[0], after[2] - before[2]);
        LIBERAFX_CHECK(std::abs(after[1] - before[1]) < 1e-6 && std::abs(moved - radius * 2 * std::sin(std::acos(-1.0) / 8)) < 1e-5);
        farthest = std::max(farthest, moved);
    }
    LIBERAFX_CHECK(farthest > .1);
    // A model of an older converter is refused by name of the reason, not as a broken file.
    auto old = cpu_particle_detail::PointSetLibrary{}, broken = cpu_particle_detail::PointSetLibrary{};
    LIBERAFX_CHECK(old.load(modelTable(model_packet::old())) == Result::UnsupportedBinary);
    auto cut = model_packet::write(sphere);
    cut.pop_back();
    LIBERAFX_CHECK(broken.load(modelTable(cut)) == Result::InvalidBinary);
}

// #192, the inside of a shape: a place is the middle plus a part of the way to a place on the skin, and each triangle is
// taken as often as its pyramid has volume. A tapered column (8 x 8 at the bottom, 2 x 2 at the top, 3 high) has a thick
// and a thin part: both get places by their volume, which the choice by area does not give.
void inside() {
    auto vertices = std::vector<LiberaProceduralModelVertex>(8);
    for (auto i = 0; i < 8; ++i) {
        const auto half = i < 4 ? 4.0f : 1.0f;
        vertices[i].position[0] = (i & 1) ? half : -half;
        vertices[i].position[1] = i < 4 ? 0.0f : 3.0f;
        vertices[i].position[2] = (i & 2) ? half : -half;
    }
    const auto sides = std::vector<std::uint32_t>{0, 1, 3, 0, 3, 2, 4, 7, 5, 4, 6, 7, 0, 5, 1, 0, 4, 5, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 7, 3, 1, 5, 7};
    // Volume below a height, and the height of the middle: the side is 8 - 2 y.
    const auto below = [](double y) { const auto side = 8 - 2 * y; return (512 - side * side * side) / 6; };
    for (const auto turned : {false, true}) {
        auto indices = sides;
        if (turned) for (auto t = std::size_t{}; t < indices.size(); t += 3) std::swap(indices[t], indices[t + 1]);
        auto set = PointSet{};
        LIBERAFX_CHECK(set.configure(view(vertices, indices)) == Result::Ok);
        // The middle from the volume: the integral of y (8 - 2 y)^2 over 0..3, divided by 84.
        const auto centre = (32 * 9.0 - 32 * 27.0 / 3 + 81.0) / below(3);
        const auto lowest = [&](bool byVolume) {
            auto own = set;
            if (byVolume) LIBERAFX_CHECK(own.weight(Weighting{kLbVolumeWeight, 0, 0, 1, {}}) == Result::Ok && own.weighted());
            auto thick = 0, all = 0;
            for (auto i = 0; i < 200; ++i)
                for (auto j = 0; j < 6; ++j)
                    for (auto k = 0; k < 6; ++k)
                        for (auto r = 0; r < 12; ++r) {
                            auto at = Location{};
                            double place[4] = {};
                            LIBERAFX_CHECK(own.sample(0, Domain::Primitive, -1, (i + .5) / 200, (j + .5) / 6, (k + .5) / 6, at) == Result::Ok &&
                                own.read(at, 0, place) == Result::Ok);
                            const auto y = centre + (place[1] - centre) * std::cbrt((r + .5) / 12);
                            LIBERAFX_CHECK(y >= -1e-6 && y <= 3 + 1e-6);
                            thick += y < 1.5;
                            ++all;
                        }
            return double(thick) / all;
        };
        const auto truth = below(1.5) / below(3);
        LIBERAFX_CHECK(std::abs(lowest(true) - truth) < .015);
        LIBERAFX_CHECK(std::abs(lowest(false) - truth) > .03);
    }
    // Without a volume the set picks by area as before.
    auto flat = PointSet{};
    LIBERAFX_CHECK(flat.configure(view(vertices, {0, 1, 3, 0, 3, 2})) == Result::Ok);
    LIBERAFX_CHECK(flat.weight(Weighting{kLbVolumeWeight, 0, 0, 1, {}}) == Result::Ok && !flat.weighted());
}

// A table with an Engine Spline and a Procedural Model whose Sweep follows it (`moving`), as an effect of a pool has them.
auto movingSweepTable() {
    auto packet = std::vector<std::uint8_t>{}, table = std::vector<std::uint8_t>{'L', 'F', 'P', 'S'};
    const auto word = [](std::vector<std::uint8_t>& to, auto value) {
        static_assert(sizeof(value) == 4, "a packet has words of four bytes");
        const auto at = to.size();
        to.resize(at + sizeof(value));
        std::memcpy(to.data() + at, &value, sizeof(value));
    };
    const auto text = [&](const std::string& value) {
        word(table, static_cast<std::uint32_t>(value.size()));
        table.insert(table.end(), value.begin(), value.end());
    };
    const auto suffix = [&] { table.insert(table.end(), 4 + 1 + 4 + 1 + 1, std::uint8_t{}); }; // no tags, weights, rule, order, Constraint
    const auto rule = geometry_plan::SweepRule{};
    for (const auto value : {geometry_plan::kLbGeometryPacketMagic, geometry_plan::kLbGeometryPacketVersion, 1u, 0u,
        static_cast<std::uint32_t>(geometry_plan::Operation::Sweep), 0u, ~0u, 0u, static_cast<std::uint32_t>(geometry_plan::SweepPath::Given),
        static_cast<std::uint32_t>(rule.section), 5u, rule.sides, rule.capped, rule.tile, rule.animated, 0u, 0u, 1u}) word(packet, value);
    for (const auto value : {rule.length, rule.pathRadius[0], rule.pathRadius[1], rule.turns, rule.sweepDegrees, rule.tileLength,
        rule.values[0], rule.values[1], rule.values[2], rule.values[3]}) word(packet, value);
    for (auto i = 0u; i < 2 * geometry_plan::kLbSweepCurveSamples; ++i) word(packet, 1.0f);
    const auto size = static_cast<std::uint32_t>(packet.size());
    std::memcpy(packet.data() + 12, &size, sizeof(size));
    word(table, 2u);
    table.push_back(0); // flags
    table.push_back(6); // an Engine Spline: its slot, which one, and how many the slot has
    text("Rail");
    word(table, 0u);
    word(table, 1u);
    suffix();
    table.push_back(15); // a Procedural Model that reads one set
    table.insert(table.end(), {1, 0}); // #356: two bytes
    text("Tube");
    word(table, 0u);
    text("Rail");
    word(table, size);
    table.insert(table.end(), packet.begin(), packet.end());
    suffix();
    return table;
}

// #429: a Sweep keeps the corners of the first pose of a moving spline. A second life has a first pose of its own: it
// shows nothing of the last one's spline, and with its own spline it has the points of a set that was never used.
void movingSweepStartsAgain() {
    struct Game {
        std::shared_ptr<const PointSetMeshes> slot = std::make_shared<PointSetMeshes>();
        cpu_particle_detail::PointSetLibrary library;
        Game() {
            library.meshes = &slot;
            LIBERAFX_CHECK(library.load(movingSweepTable()) == Result::Ok);
        }
        void give(const std::vector<std::array<float, 2>>& places) {
            auto next = std::make_shared<PointSetMeshes>();
            next->revision = slot->revision + 1;
            if (!places.empty()) {
                auto knots = std::vector<CurveKnot>(places.size());
                for (auto i = std::size_t{}; i < places.size(); ++i) {
                    std::copy_n(places[i].begin(), 2, knots[i].position);
                    std::fill_n(knots[i].scale, 3, 1.0f);
                }
                auto curve = std::make_shared<PointSet>();
                LIBERAFX_CHECK(curve->configureCurve(knots.data(), static_cast<std::uint32_t>(knots.size()), CurveType::Bezier, false) == Result::Ok);
                next->sets.emplace_back(pointSetCurveKey("Rail", 0), std::move(curve));
            }
            slot = std::move(next);
        }
        auto points() {
            const auto& set = *library.sources[1]->set;
            auto out = std::vector<double>(set.count(Domain::Point) * std::size_t{3});
            for (auto i = 0u; i < set.count(Domain::Point); ++i) {
                double place[4] = {};
                LIBERAFX_CHECK(set.read({0, Domain::Point, i, 0, 0}, 0, place) == Result::Ok);
                std::copy_n(place, 3, out.begin() + i * std::ptrdiff_t{3});
            }
            return out;
        }
    };
    const auto straight = std::vector<std::array<float, 2>>{{0, 0}, {1, 0}, {2, 0}, {3, 0}};
    const auto early = std::vector<std::array<float, 2>>{{0, 0}, {1, 0}, {1, 1}, {1, 2}}, late = std::vector<std::array<float, 2>>{{0, 0}, {1, 0}, {2, 0}, {2, 1}};
    for (const auto& last : {straight, early}) {
        auto fresh = Game{}, reused = Game{};
        reused.give(last);
        LIBERAFX_CHECK(reused.library.refresh(.1) == Result::Ok && !reused.points().empty());
        reused.give({}); // SpawnableHost::resetForPoolReuse: the last user's spline goes, then the world starts again
        LIBERAFX_CHECK(reused.library.restart() == Result::Ok);
        LIBERAFX_CHECK(reused.points().empty() && fresh.points().empty());
        for (auto* game : {&fresh, &reused}) {
            game->give(late);
            LIBERAFX_CHECK(game->library.refresh(.1) == Result::Ok);
        }
        LIBERAFX_CHECK(!fresh.points().empty() && reused.points() == fresh.points());
    }
}

// #581: a model that cannot be made (here: at a time beyond 1e9 s, or along a spline at the end of the numbers) keeps the points of the step before, tells it once, and moves
// again when the numbers are good. While the effect is loaded, and for any other failure, nothing is kept.
void pointsStay() {
    auto sphere = LiberaProceduralModelDescriptor{};
    sphere.version = 1; sphere.shape = LIBERA_SHAPE_SPHERE;
    sphere.segmentsU = 8; sphere.segmentsV = 4;
    sphere.size[0] = sphere.size[1] = sphere.size[2] = 2;
    sphere.sweepDegrees = 360; sphere.turns = 1;
    auto twist = LiberaProceduralModelModifier{};
    twist.kind = LIBERA_MOD_TWIST; twist.axis = 1; twist.flags = LIBERA_MOD_ENABLED; twist.count = 1;
    twist.values[1] = 90; // degrees a second
    auto messages = PointSetMessages{};
    auto library = cpu_particle_detail::PointSetLibrary{};
    library.messages = &messages;
    LIBERAFX_CHECK(library.playsOn(Result::NonFinite) == Result::NonFinite);
    LIBERAFX_CHECK(library.load(modelTable(model_packet::write(sphere, {twist}))) == Result::Ok);
    auto text = std::string{};
    const auto first = library.sources[0]->set;
    LIBERAFX_CHECK(library.refresh(2e9) == Result::Ok && library.sources[0]->set == first);
    LIBERAFX_CHECK(messages.next(text) && text.find("of the step before") != std::string::npos);
    LIBERAFX_CHECK(library.refresh(3e9) == Result::Ok && library.sources[0]->set == first && !messages.next(text));
    LIBERAFX_CHECK(library.refresh(.5) == Result::Ok && library.sources[0]->set != first && !messages.next(text));
    for (const auto status : {Result::InsufficientWork, Result::InvalidBinary, Result::UnknownCustomNode})
        LIBERAFX_CHECK(library.playsOn(status) == status);

    auto slot = std::shared_ptr<const PointSetMeshes>{std::make_shared<PointSetMeshes>()};
    auto along = cpu_particle_detail::PointSetLibrary{};
    along.meshes = &slot;
    along.messages = &messages;
    LIBERAFX_CHECK(along.load(movingSweepTable()) == Result::Ok);
    const auto give = [&](float far) {
        auto knots = std::vector<CurveKnot>(3);
        for (auto i = 0u; i < 3; ++i) {
            knots[i].position[0] = static_cast<float>(i) * far;
            std::fill_n(knots[i].scale, 3, 1.0f);
        }
        auto curve = std::make_shared<PointSet>();
        LIBERAFX_CHECK(curve->configureCurve(knots.data(), 3, CurveType::Bezier, false) == Result::Ok);
        auto next = std::make_shared<PointSetMeshes>();
        next->revision = slot->revision + 1;
        next->sets.emplace_back(pointSetCurveKey("Rail", 0), std::move(curve));
        slot = std::move(next);
    };
    give(1);
    LIBERAFX_CHECK(along.refresh(.1) == Result::Ok && along.sources[1]->set->count(Domain::Point) > 0);
    const auto before = along.sources[1]->set;
    give(1.7e38f);
    LIBERAFX_CHECK(along.refresh(.2) == Result::Ok && along.sources[1]->set == before && messages.next(text));
    give(2);
    LIBERAFX_CHECK(along.refresh(.3) == Result::Ok && along.sources[1]->set != before && !messages.next(text));
}
// #491 written Normals: points, blends of a triangle, weights, sorts, skins, morphs and the GPU block read them; the shape's own stay below.
void writtenNormals() {
    static constexpr auto kLbNormal = static_cast<std::uint32_t>(Attribute::Normal);
    auto tri = std::vector<LiberaProceduralModelVertex>(3);
    for (auto& vertex : tri) vertex.normal[2] = 1;
    tri[1].position[0] = 1;
    tri[2].position[1] = 1;
    const auto normal = [](const PointSet& set, const Location& at) {
        auto lanes = std::array<double, 4>{};
        LIBERAFX_CHECK(set.read(at, kLbNormal, lanes.data()) == Result::Ok);
        return lanes;
    };
    const auto is = [](const std::array<double, 4>& lanes, double x, double y, double z) {
        return std::abs(lanes[0] - x) < 1e-6 && std::abs(lanes[1] - y) < 1e-6 && std::abs(lanes[2] - z) < 1e-6;
    };
    const auto pointAt = [](std::uint32_t index) { return Location{0, Domain::Point, index, 0, 0}; };
    const float written[9] = {1, 0, 0, 0, 1, 0, -1, 0, 0};
    PointSet set;
    LIBERAFX_CHECK(set.configure(view(tri, {0, 1, 2})) == Result::Ok && is(normal(set, pointAt(0)), 0, 0, 1));
    const auto untouched = set;
    LIBERAFX_CHECK(set.setNormals(written, 2) == Result::InvalidArgument && set.setNormals(nullptr, 3) == Result::InvalidArgument);
    const float broken[9] = {std::numeric_limits<float>::quiet_NaN()};
    LIBERAFX_CHECK(set.setNormals(broken, 3) == Result::NonFinite && set.shares(untouched));
    LIBERAFX_CHECK(set.setNormals(written, 3) == Result::Ok && !set.shares(untouched) && set.geometry() == untouched.geometry());
    LIBERAFX_CHECK(is(normal(untouched, pointAt(0)), 0, 0, 1)); // another set of the same geometry keeps its own
    LIBERAFX_CHECK(is(normal(set, pointAt(0)), 1, 0, 0) && is(normal(set, pointAt(1)), 0, 1, 0));
    const auto half = std::sqrt(.5);
    LIBERAFX_CHECK(is(normal(set, {0, Domain::Primitive, 0, .5f, 0}), half, half, 0)); // blended and at length 1
    LIBERAFX_CHECK(is(normal(set, {0, Domain::Primitive, 0, 0, .5f}), 0, 0, 1)); // the corners cancel: the face's own

    // A Point Set Weight on Normal reads what was written.
    auto weighted = set;
    auto weighting = Weighting{};
    weighting.attribute = kLbNormal;
    weighting.low = weighting.high = .5f;
    LIBERAFX_CHECK(weighted.weight(weighting) == Result::Ok && weighted.pickCount(Domain::Point) == 1);

    // The points change places and take their Normals with them.
    auto sorted = set;
    auto order = SortOrder{};
    order.key = 1;
    order.axis = 0;
    order.descending = true;
    LIBERAFX_CHECK(sorted.sort(order) == Result::Ok && is(normal(sorted, pointAt(0)), 0, 1, 0) && is(normal(sorted, pointAt(1)), 1, 0, 0));

    // A morph moves the shape's own Normal and leaves a written one; then the skin turns it, a quarter round Z: X to Y.
    float deltas[18] = {};
    for (auto point = 0; point < 3; ++point) { deltas[point * 6] = 2; deltas[point * 6 + 3] = 1; }
    const float full = 1;
    auto moved = untouched;
    LIBERAFX_CHECK(moved.setMorphs(deltas, 1) == Result::Ok && moved.setMorphWeights(&full, 1) == Result::Ok);
    LIBERAFX_CHECK(is(normal(moved, pointAt(0)), half, 0, half));
    auto other = moved;
    LIBERAFX_CHECK(moved.setNormals(written, 3) == Result::Ok && is(normal(moved, pointAt(1)), 0, 1, 0));
    double place[4] = {};
    LIBERAFX_CHECK(moved.read(pointAt(0), 0, place) == Result::Ok && place[0] == 2);
    const std::uint16_t bones[12] = {};
    const float weights[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    const float quarter[12] = {0, -1, 0, 5, 1, 0, 0, 0, 0, 0, 1, 0};
    LIBERAFX_CHECK(moved.setSkin(bones, weights, 1) == Result::Ok);
    LIBERAFX_CHECK(moved.setPose(quarter, 1) == Result::Ok);
    LIBERAFX_CHECK(is(normal(moved, pointAt(0)), 0, 1, 0) && is(normal(moved, pointAt(1)), -1, 0, 0));
    auto still = moved;
    still.rest();
    LIBERAFX_CHECK(is(normal(still, pointAt(0)), 1, 0, 0) && still.read(pointAt(0), 0, place) == Result::Ok && place[0] == 0);

    // A new pose of the same mesh takes them over with the colours that the same rule made.
    const float white[12] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    auto ruled = other;
    LIBERAFX_CHECK(ruled.setColors(white, 3) == Result::Ok && ruled.setNormals(written, 3) == Result::Ok);
    LIBERAFX_CHECK(other.shareColors(ruled) && is(normal(other, pointAt(0)), 1, 0, 0));

    // The GPU block: the written Normals, and no part of the morph that would move them.
    const auto words = [](const PointSet& packed, std::uint32_t& block) {
        auto out = std::vector<std::uint32_t>{};
        const PointSet* sets[] = {&packed};
        block = packGpu(sets, 1, out);
        return out;
    };
    auto block = std::uint32_t{};
    const auto gpu = words(ruled, block);
    const auto lane = [&](const std::vector<std::uint32_t>& out, std::uint32_t at) { float value; std::memcpy(&value, &out[block + at], 4); return value; };
    for (auto index = 0u; index < 9; ++index) LIBERAFX_CHECK(lane(gpu, gpu[block + 1 + 3] + index) == written[index]);
    LIBERAFX_CHECK(lane(gpu, gpu[block + 1 + 18]) == 2 && lane(gpu, gpu[block + 1 + 18] + 3) == 0);
    auto plain = untouched;
    LIBERAFX_CHECK(plain.setMorphs(deltas, 1) == Result::Ok);
    const auto before = words(plain, block);
    LIBERAFX_CHECK(before.size() == gpu.size() && lane(before, before[block + 1 + 18] + 3) == 1);

    // A new mesh clears them, and so does a set that is used again. A curve takes its Normal from its frame.
    LIBERAFX_CHECK(set.configure(view(tri, {0, 1, 2})) == Result::Ok && is(normal(set, pointAt(0)), 0, 0, 1));
    CurveKnot knots[2] = {};
    for (auto& knot : knots) { knot.up[1] = 1; knot.scale[0] = knot.scale[1] = knot.scale[2] = 1; }
    knots[1].position[0] = 1;
    LIBERAFX_CHECK(set.configureCurve(knots, 2, CurveType::CatmullRom, false) == Result::Ok);
    LIBERAFX_CHECK(set.setNormals(written, set.count(Domain::Point)) == Result::InvalidArgument);
}

// #513: what the converter makes a hit shape of: one set of a table, without an effect.
void tableRead() {
    const auto table = modelTable(model_packet::write(model_packet::simpleShape(LIBERA_SHAPE_SPHERE), {}));
    auto floats = std::uint64_t{}, count = std::uint64_t{};
    auto primitive = std::uint32_t{};
    const auto read = [&](const std::vector<std::uint8_t>& bytes, std::uint32_t index, float* points, std::uint32_t* corners) {
        return libera_point_set_table_read(bytes.data(), bytes.size(), index, points, floats, &floats, corners, count, &count, &primitive);
    };
    LIBERAFX_CHECK(read(table, 0, nullptr, nullptr) == LIBERA_INSUFFICIENT_WORK && floats == 9 * 5 * 12 && count % 3 == 0 && count > 0 && primitive == 2);
    auto points = std::vector<float>(floats);
    auto corners = std::vector<std::uint32_t>(count);
    LIBERAFX_CHECK(read(table, 0, points.data(), corners.data()) == LIBERA_OK);
    auto library = cpu_particle_detail::PointSetLibrary{};
    auto expected = std::vector<float>{};
    auto triangles = std::vector<std::uint32_t>{};
    auto kind = std::uint8_t{};
    LIBERAFX_CHECK(library.load(table) == Result::Ok && freeze(*library.sources[0]->set, expected, triangles, kind) == Result::Ok);
    LIBERAFX_CHECK(points == expected && corners == triangles);
    LIBERAFX_CHECK(read(table, 1, nullptr, nullptr) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(read({table.begin(), table.begin() + 20}, 0, nullptr, nullptr) == LIBERA_INVALID_BINARY);
}
}

int main() {
    models();
    tableRead();
    inside();
    movingSweepStartsAgain();
    pointsStay();
    // Two disconnected faces with a 1:4 area ratio, after one degenerate face.
    auto vertices = std::vector<LiberaProceduralModelVertex>(6);
    for (auto& vertex : vertices) { vertex.color[3] = 1; vertex.normal[1] = 0; }
    vertices[1].position[0] = 1; vertices[2].position[2] = 1;
    vertices[3].position[0] = 10; vertices[4].position[0] = 12; vertices[5].position[0] = 10; vertices[5].position[2] = 2;
    vertices[1].uv[0] = 1; vertices[2].uv[1] = 1;
    vertices[0].color[0] = 1; vertices[1].color[1] = 1; vertices[2].color[2] = 1;
    auto indices = std::vector<std::uint32_t>{0, 0, 0, 0, 1, 2, 3, 4, 5};
    auto set = PointSet{};
    LIBERAFX_CHECK(set.configure(view(vertices, indices)) == Result::Ok);
    LIBERAFX_CHECK(set.count(Domain::Point) == 6 && set.count(Domain::Primitive) == 3 && set.area() == 2.5);
    LIBERAFX_CHECK(set.attributeCount() == 6 && set.width(0) == 3 && set.width(5) == 4 && set.revision() == 1);

    // Surface sampling: area-weighted, never the degenerate face, uniform barycentrics.
    auto location = Location{};
    LIBERAFX_CHECK(set.sample(7, Domain::Primitive, -1, 0, .25, .5, location) == Result::Ok);
    LIBERAFX_CHECK(location.set == 7 && location.domain == Domain::Primitive && location.index == 1);
    double value[4] = {};
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(Attribute::Position), value) == Result::Ok);
    LIBERAFX_CHECK(std::abs(value[0] - .25) < 1e-7 && std::abs(value[2] - .25) < 1e-7);
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(Attribute::UV0), value) == Result::Ok);
    LIBERAFX_CHECK(std::abs(value[0] - .25) < 1e-7 && std::abs(value[1] - .25) < 1e-7);
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(Attribute::Color), value) == Result::Ok);
    LIBERAFX_CHECK(std::abs(value[0] - .5) < 1e-7 && std::abs(value[1] - .25) < 1e-7 && value[3] == 1);
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(Attribute::Normal), value) == Result::Ok);
    LIBERAFX_CHECK(value[1] == -1); // Zero vertex normals: geometric normal, keeping the winding.
    auto counts = std::array<int, 3>{};
    for (auto i = 0; i < 10000; ++i) {
        LIBERAFX_CHECK(set.sample(0, Domain::Primitive, -1, (i + .5) / 10000, .5, .5, location) == Result::Ok);
        ++counts[location.index];
    }
    LIBERAFX_CHECK(counts[0] == 0 && counts[1] == 2000 && counts[2] == 8000);

    // Picking by index wraps; points are uniform.
    LIBERAFX_CHECK(set.sample(0, Domain::Primitive, 5, .9, 0, 0, location) == Result::Ok && location.index == 2);
    LIBERAFX_CHECK(set.sample(0, Domain::Point, -1, .99, 0, 0, location) == Result::Ok && location.index == 5);
    LIBERAFX_CHECK(set.sample(0, Domain::Point, 8, 0, 0, 0, location) == Result::Ok && location.index == 2);
    LIBERAFX_CHECK(set.read(location, static_cast<std::uint32_t>(Attribute::UV0), value) == Result::Ok && value[1] == 1);
    LIBERAFX_CHECK(set.sample(0, Domain::Point, -1, 1, 0, 0, location) == Result::InvalidArgument);

    // Lanes round trip; bad lanes are rejected.
    auto lanes = std::array<double, 4>{};
    encode({3, Domain::Primitive, 41, .25f, .5f}, lanes.data());
    LIBERAFX_CHECK(lanes[0] == 13 && lanes[1] == 41);
    LIBERAFX_CHECK(decode(lanes.data(), location) == Result::Ok && location.set == 3 && location.domain == Domain::Primitive &&
        location.index == 41 && location.u == .25f && location.v == .5f);
    lanes[0] = 14;
    LIBERAFX_CHECK(decode(lanes.data(), location) == Result::InvalidArgument);
    lanes[0] = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(decode(lanes.data(), location) == Result::NonFinite);
    // Past the end reads zeros: a dynamic set may have shrunk since the location was sampled.
    value[0] = value[1] = value[2] = 9;
    LIBERAFX_CHECK(set.read({0, Domain::Point, 6, 0, 0}, 0, value) == Result::Ok && value[0] == 0 && value[1] == 0 && value[2] == 0);

    // A point cloud (no triangles) and an empty set are valid; sampling an empty domain gives the empty location.
    {
        auto cloud = PointSet{};
        auto cloudView = LiberaProceduralModelView{};
        cloudView.vertices = vertices.data();
        cloudView.vertexCount = 2;
        LIBERAFX_CHECK(cloud.configure(cloudView) == Result::Ok && cloud.count(Domain::Point) == 2 && cloud.count(Domain::Primitive) == 0);
        LIBERAFX_CHECK(cloud.sample(0, Domain::Primitive, -1, .5, .5, .5, location) == Result::Ok && location.index == 0);
        LIBERAFX_CHECK(cloud.read(location, 0, value) == Result::Ok && value[0] == 0);
        auto empty = PointSet{};
        LIBERAFX_CHECK(empty.configure(LiberaProceduralModelView{}) == Result::Ok && empty.count(Domain::Point) == 0);
        LIBERAFX_CHECK(empty.sample(0, Domain::Point, -1, .5, 0, 0, location) == Result::Ok && empty.read(location, 3, value) == Result::Ok);
    }

    auto attribute = Attribute{};
    LIBERAFX_CHECK(findBuiltIn("UV0", attribute) && attribute == Attribute::UV0 && !findBuiltIn("uv", attribute));

    // A failed replacement leaves the set as it was.
    indices[4] = 100;
    LIBERAFX_CHECK(set.configure(view(vertices, indices)) == Result::InvalidArgument);
    LIBERAFX_CHECK(set.count(Domain::Primitive) == 3 && set.revision() == 1);
    indices[4] = 1;
    vertices[0].position[0] = std::numeric_limits<float>::quiet_NaN();
    LIBERAFX_CHECK(set.configure(view(vertices, indices)) == Result::NonFinite);

    // A procedural sphere: unit normals that point outwards.
    auto descriptor = LiberaProceduralModelDescriptor{};
    descriptor.version = 1; descriptor.shape = LIBERA_SHAPE_SPHERE;
    descriptor.segmentsU = 24; descriptor.segmentsV = 12;
    descriptor.size[0] = descriptor.size[1] = descriptor.size[2] = 2;
    descriptor.sweepDegrees = 360; descriptor.turns = 1;
    // The model is gone after this line: the set owns its data.
    LIBERAFX_CHECK(set.configure(model_packet::build(model_packet::steps(descriptor)).view()) == Result::Ok && set.revision() == 2);
    LIBERAFX_CHECK(set.sample(0, Domain::Primitive, -1, .42, .37, .61, location) == Result::Ok);
    double position[3], normal[3];
    LIBERAFX_CHECK(set.read(location, 0, position) == Result::Ok && set.read(location, 1, normal) == Result::Ok);
    LIBERAFX_CHECK(std::abs(std::hypot(normal[0], normal[1], normal[2]) - 1) < 1e-12);
    LIBERAFX_CHECK(position[0] * normal[0] + position[1] * normal[1] + position[2] * normal[2] > .8);

    // GPU block: count, a header per set (offsets from the block), the columns, triangles and running area.
    auto words = std::vector<std::uint32_t>(5, 7u);
    const PointSet* sets[] = {nullptr, &set};
    const auto block = packGpu(sets, 2, words);
    LIBERAFX_CHECK(block == 5 && words[block] == 2);
    const auto* empty = &words[block + 1];
    for (auto word = 0u; word < kLbGpuSetWords; ++word) LIBERAFX_CHECK(empty[word] == 0);
    const auto* header = &words[block + 1 + kLbGpuSetWords];
    LIBERAFX_CHECK(header[0] == set.count(Domain::Point) && header[1] == set.count(Domain::Primitive));
    auto asFloat = [&](std::uint32_t word) { float value; std::memcpy(&value, &words[word], 4); return value; };
    for (auto lane = 0u; lane < 3; ++lane) {
        double expected[3];
        const auto first = Location{0, Domain::Point, 0, 0, 0};
        LIBERAFX_CHECK(set.read(first, 0, expected) == Result::Ok);
        LIBERAFX_CHECK(asFloat(block + header[2] + lane) == static_cast<float>(expected[lane]));
    }
    const auto triangles = header[1];
    LIBERAFX_CHECK(header[9] - header[8] == triangles * 3 && words.size() == block + header[9] + triangles);
    float total;
    std::memcpy(&total, &header[10], 4);
    LIBERAFX_CHECK(std::abs(total - set.area()) < 1e-4 && std::abs(asFloat(block + header[9] + triangles - 1) - total) < 1e-4);
    {
        // Lines (Topology Points): segments (a, b, b) weighted by length, sampled at u along them.
        auto line = std::vector<LiberaProceduralModelVertex>(3);
        line[1].position[0] = 1;
        line[2].position[0] = 1; line[2].position[1] = 3;
        for (auto& vertex : line) vertex.normal[1] = 1;
        line[2].color[0] = 1;
        auto lines = PointSet{};
        LIBERAFX_CHECK(lines.configure(view(line, {0, 1, 1, 1, 2, 2}), true) == Result::Ok && lines.lines() && lines.area() == 4);
        LIBERAFX_CHECK(lines.configure(view(line, {0, 1, 2}), true) == Result::InvalidArgument); // a triangle is not a segment
        auto onLine = Location{};
        auto second = 0;
        for (auto i = 0; i < 400; ++i) {
            LIBERAFX_CHECK(lines.sample(0, Domain::Primitive, -1, (i + .5) / 400, .25, .75, onLine) == Result::Ok);
            LIBERAFX_CHECK(onLine.u == .25f && onLine.v == 0);
            second += onLine.index == 1;
        }
        LIBERAFX_CHECK(second == 300); // 3 of the 4 units of length
        double position[3], color[4], normal[3];
        LIBERAFX_CHECK(lines.sample(0, Domain::Primitive, 1, .1, .5, .9, onLine) == Result::Ok);
        LIBERAFX_CHECK(lines.read(onLine, 0, position) == Result::Ok && position[0] == 1 && position[1] == 1.5);
        LIBERAFX_CHECK(lines.read(onLine, 5, color) == Result::Ok && color[0] == .5);
        LIBERAFX_CHECK(lines.read(onLine, 1, normal) == Result::Ok && normal[1] == 1);
        auto lineWords = std::vector<std::uint32_t>{};
        const PointSet* lineSets[] = {&lines};
        const auto lineBlock = packGpu(lineSets, 1, lineWords);
        LIBERAFX_CHECK(lineWords[lineBlock + 1 + 11] == 1); // the lines flag
    }
    {
        // Skinned (#103 phase 5): a unit quad, left edge on bone 0, right edge on bone 1. Bone 1 lifts by 2 and
        // turns 90 degrees about Z; reads skin each corner, the GPU block carries bones, weights and the pose.
        auto quad = std::vector<LiberaProceduralModelVertex>(4);
        const float corners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        for (auto i = 0; i < 4; ++i) {
            quad[i].position[0] = corners[i][0];
            quad[i].position[1] = corners[i][1];
            quad[i].normal[2] = 1;
            quad[i].tangent[0] = 1;
        }
        auto rest = PointSet{};
        LIBERAFX_CHECK(rest.configure(view(quad, {0, 1, 2, 0, 2, 3})) == Result::Ok && !rest.skinned());
        const std::uint16_t bones[16] = {0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
        const float weights[16] = {1, 0, 0, 0, 2, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0}; // point 2 is half and half
        auto skinned = rest;
        LIBERAFX_CHECK(skinned.setSkin(bones, weights, 0) == Result::InvalidArgument);
        const std::uint16_t outOfRange[16] = {2};
        LIBERAFX_CHECK(skinned.setSkin(outOfRange, weights, 2) == Result::InvalidArgument);
        LIBERAFX_CHECK(skinned.setSkin(bones, weights, 2) == Result::Ok && skinned.skinned() && skinned.boneCount() == 2);
        LIBERAFX_CHECK(rest.geometry() != skinned.geometry() && !rest.skinned()); // copies share nothing they change
        // Bone groups: "Hand*" weighs each point by its skin weight on Hand_L (points 1: 1, 2: .5, 0 and 3: 0).
        auto named = rest;
        LIBERAFX_CHECK(named.setSkin(bones, weights, 2, {"Root"}) == Result::InvalidArgument); // one name per bone
        LIBERAFX_CHECK(named.setSkin(bones, weights, 2, {"Root", "Hand_L"}) == Result::Ok);
        auto group = Weighting{kLbBoneWeight, 0, 0, 1, {"Hand*"}};
        LIBERAFX_CHECK(skinned.weight(group) == Result::Ok && !skinned.weighted()); // no names yet: unweighted
        LIBERAFX_CHECK(named.weight(Weighting{kLbBoneWeight, 0, 0, 1, {}}) == Result::InvalidArgument);
        LIBERAFX_CHECK(named.weight(group) == Result::Ok && named.weighted());
        auto onHand = 0;
        for (auto i = 0; i < 300; ++i) {
            auto at = Location{};
            LIBERAFX_CHECK(named.sample(0, Domain::Point, -1, (i + .5) / 300, .3, .3, at) == Result::Ok && (at.index == 1 || at.index == 2));
            onHand += at.index == 1;
        }
        LIBERAFX_CHECK(onHand == 200);
        LIBERAFX_CHECK(named.weight(Weighting{kLbBoneWeight, 0, 0, 1, {"Hand"}}) == Result::Ok); // exact names only: nobody, unweighted picks
        // #101 material sections: triangle 0 (points 0 1 2) is "Body", triangle 1 (points 0 2 3) "Visor".
        {
            auto parts = rest;
            LIBERAFX_CHECK(parts.sectionCount() == 1);
            const std::uint32_t badFirst[2] = {1, 1};
            LIBERAFX_CHECK(parts.setSections(badFirst, 2) == Result::InvalidArgument); // must start at 0
            const std::uint32_t first[2] = {0, 1};
            LIBERAFX_CHECK(parts.setSections(first, 2, {"Body", "Visor"}) == Result::Ok && parts.sectionCount() == 2);
            LIBERAFX_CHECK(parts.weight(Weighting{kLbSectionWeight, 0, 0, 1, {}}) == Result::InvalidArgument);
            LIBERAFX_CHECK(parts.weight(Weighting{kLbSectionWeight, 0, 0, 1, {"Vis*"}}) == Result::Ok && parts.weighted());
            LIBERAFX_CHECK(parts.pickCount(Domain::Primitive) == 1 && parts.pickCount(Domain::Point) == 3 && parts.count(Domain::Point) == 4);
            for (auto i = 0; i < 50; ++i) {
                auto at = Location{};
                LIBERAFX_CHECK(parts.sample(0, Domain::Primitive, -1, (i + .5) / 50, .3, .3, at) == Result::Ok && at.index == 1);
                LIBERAFX_CHECK(parts.sample(0, Domain::Point, -1, (i + .5) / 50, .3, .3, at) == Result::Ok && at.index != 1);
            }
            // Index picks count through the selected part: points 0, 2, 3 in order, wrapped.
            auto at = Location{};
            const std::uint32_t expected[4] = {0, 2, 3, 0};
            for (auto i = 0u; i < 4; ++i)
                LIBERAFX_CHECK(parts.sample(0, Domain::Point, i, 0, 0, 0, at) == Result::Ok && at.index == expected[i]);
            LIBERAFX_CHECK(parts.sample(0, Domain::Primitive, 5, 0, 0, 0, at) == Result::Ok && at.index == 1);
            // "#0" picks by number; an unsectioned set is one section 0.
            LIBERAFX_CHECK(parts.weight(Weighting{kLbSectionWeight, 0, 0, 1, {"#0"}}) == Result::Ok && parts.pickCount(Domain::Primitive) == 1);
            LIBERAFX_CHECK(parts.sample(0, Domain::Primitive, 0, 0, 0, 0, at) == Result::Ok && at.index == 0);
            auto whole = rest;
            LIBERAFX_CHECK(whole.weight(Weighting{kLbSectionWeight, 0, 0, 1, {"#0"}}) == Result::Ok && whole.pickCount(Domain::Primitive) == 2);
            // The GPU block carries the pick lists (word 25): [point list, primitive list], each a count then indices.
            LIBERAFX_CHECK(parts.weight(Weighting{kLbSectionWeight, 0, 0, 1, {"Visor"}}) == Result::Ok);
            auto words = std::vector<std::uint32_t>{};
            const PointSet* packed[] = {&parts};
            const auto block = packGpu(packed, 1, words);
            const auto* header = &words[block + 1];
            LIBERAFX_CHECK(header[25] != 0);
            const auto points = block + words[block + header[25]];
            const auto primitives = block + words[block + header[25] + 1];
            LIBERAFX_CHECK(words[points] == 3 && words[points + 1] == 0 && words[points + 2] == 2 && words[points + 3] == 3);
            LIBERAFX_CHECK(words[primitives] == 1 && words[primitives + 1] == 1);
            auto plain = std::vector<std::uint32_t>{};
            const PointSet* unweighted[] = {&rest};
            LIBERAFX_CHECK(plain[packGpu(unweighted, 1, plain) + 1 + 25] == 0);
        }
        double p[3];
        LIBERAFX_CHECK(skinned.read({0, Domain::Point, 1, 0, 0}, 0, p) == Result::Ok && p[0] == 1 && p[1] == 0); // identity pose
        // Bone 1: rotate +90 about Z (x -> y, y -> -x), then translate by (0, 2, 0).
        const float pose[24] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0,
                                0, -1, 0, 0, 1, 0, 0, 2, 0, 0, 1, 0};
        LIBERAFX_CHECK(skinned.setPose(pose, 1) == Result::InvalidArgument);
        auto posed = skinned;
        LIBERAFX_CHECK(posed.setPose(pose, 2) == Result::Ok && posed.geometry() == skinned.geometry());
        LIBERAFX_CHECK(posed.read({0, Domain::Point, 1, 0, 0}, 0, p) == Result::Ok && std::abs(p[0]) < 1e-6 && p[1] == 3); // (1,0) -> (0,1) + 2
        LIBERAFX_CHECK(posed.read({0, Domain::Point, 0, 0, 0}, 0, p) == Result::Ok && p[0] == 0 && p[1] == 0);            // bone 0 stays
        LIBERAFX_CHECK(posed.read({0, Domain::Point, 2, 0, 0}, 0, p) == Result::Ok && std::abs(p[0] - .0) < 1e-6 && std::abs(p[1] - 2) < 1e-6);
        // ^ point 2 (1,1): bone 0 keeps (1,1), bone 1 gives (-1,3); half each = (0,2).
        double t[4];
        LIBERAFX_CHECK(posed.read({0, Domain::Point, 1, 0, 0}, 2, t) == Result::Ok && std::abs(t[0]) < 1e-6 && t[1] == 1 && t[3] == 0);
        // A triangle blends skinned corners: the middle of edge 0-1 is halfway between (0,0) and (0,3).
        LIBERAFX_CHECK(posed.read({0, Domain::Primitive, 0, .5f, 0}, 0, p) == Result::Ok && std::abs(p[1] - 1.5) < 1e-6);
        auto skinWords = std::vector<std::uint32_t>{};
        const PointSet* sets[] = {&posed};
        const auto block = packGpu(sets, 1, skinWords);
        const auto* header = &skinWords[block + 1];
        LIBERAFX_CHECK(header[11] == 2 && header[15] == 2);
        LIBERAFX_CHECK(skinWords[block + header[12] + 2] == 1u && skinWords[block + header[12] + 4] == (1u | 0u << 16)); // point 1 on bone 1
        float half;
        std::memcpy(&half, &skinWords[block + header[13] + 8], 4);
        LIBERAFX_CHECK(half == .5f); // point 2 normalised
        float translateY;
        std::memcpy(&translateY, &skinWords[block + header[14] + 12 + 7], 4);
        LIBERAFX_CHECK(translateY == 2);
        // A new pose rewrites only the pose words.
        auto moved = posed;
        float lifted[24];
        std::memcpy(lifted, pose, sizeof(pose));
        lifted[12 + 7] = 5;
        LIBERAFX_CHECK(moved.setPose(lifted, 2) == Result::Ok);
        moved.writeGpuPose(skinWords.data() + block + header[14]);
        std::memcpy(&translateY, &skinWords[block + header[14] + 12 + 7], 4);
        LIBERAFX_CHECK(translateY == 5);
        LIBERAFX_CHECK(posed.configure(view(quad, {0, 1, 2})) == Result::Ok && !posed.skinned()); // a new mesh clears the skin
    }
    {
        // Point Set Weight: a unit quad (0,1,2)+(0,2,3) whose points 0..3 are red 1, 1, 0, 0. Triangle 0 weighs
        // .5 * 2/3, triangle 1 .5 * 1/3; points 2 and 3 are never picked; a mask (low == high) is 0 or 1.
        auto quad = std::vector<LiberaProceduralModelVertex>(4);
        quad[1].position[0] = 1; quad[2].position[0] = 1; quad[2].position[2] = 1; quad[3].position[2] = 1;
        quad[0].color[0] = 1; quad[1].color[0] = 1;
        auto weighted = PointSet{};
        LIBERAFX_CHECK(weighted.configure(view(quad, {0, 1, 2, 0, 2, 3})) == Result::Ok && !weighted.weighted());
        LIBERAFX_CHECK(weighted.weight({5, 4, 0, 1}) == Result::InvalidArgument); // Color has 4 lanes
        LIBERAFX_CHECK(weighted.weight({5, 0, 1, 0}) == Result::InvalidArgument); // high below low
        LIBERAFX_CHECK(weighted.weight({5, 0, 0, 1}) == Result::Ok && weighted.weighted());
        auto first = 0, total = 2000;
        for (auto i = 0; i < total; ++i) {
            auto at = Location{};
            LIBERAFX_CHECK(weighted.sample(0, Domain::Point, -1, (i + .5) / total, .3, .3, at) == Result::Ok && at.index < 2);
            LIBERAFX_CHECK(weighted.sample(0, Domain::Primitive, -1, (i + .5) / total, .3, .3, at) == Result::Ok);
            first += at.index == 0;
        }
        LIBERAFX_CHECK(std::abs(first - total * 2 / 3) <= 2);
        auto at = Location{};
        // #101: an index counts only the points above weight 0 (0 and 1), wrapped: 3 -> the second one.
        LIBERAFX_CHECK(weighted.sample(0, Domain::Point, 3, .5, .5, .5, at) == Result::Ok && at.index == 1);
        // The GPU block carries the weighted area table and the point table.
        auto weightWords = std::vector<std::uint32_t>{};
        const PointSet* sets[] = {&weighted};
        const auto block = packGpu(sets, 1, weightWords);
        const auto* header = &weightWords[block + 1];
        float area = 0, points = 0, secondPoint = 0, thirdPoint = 0;
        std::memcpy(&area, &header[10], 4);
        std::memcpy(&points, &header[17], 4);
        std::memcpy(&secondPoint, &weightWords[block + header[16] + 1], 4);
        std::memcpy(&thirdPoint, &weightWords[block + header[16] + 2], 4);
        LIBERAFX_CHECK(std::abs(area - .5f) < 1e-6f && points == 2 && secondPoint == 2 && thirdPoint == 2);
        // A mask: green >= .5 is nobody, so every pick falls back to unweighted.
        LIBERAFX_CHECK(weighted.weight({5, 1, .5f, .5f}) == Result::Ok);
        LIBERAFX_CHECK(weighted.sample(0, Domain::Point, -1, .99, .3, .3, at) == Result::Ok && at.index == 3);
        auto unweightedWords = std::vector<std::uint32_t>{};
        packGpu(sets, 1, unweightedWords);
        LIBERAFX_CHECK(unweightedWords[block + 1 + 16] == 0);
        // A copy shares weights only over the same geometry; a new mesh drops them.
        LIBERAFX_CHECK(weighted.weight({5, 0, .5f, .5f}) == Result::Ok);
        auto copy = PointSet{weighted};
        auto other = PointSet{};
        LIBERAFX_CHECK(other.configure(view(quad, {0, 1, 2})) == Result::Ok && !other.shareWeights(weighted));
        LIBERAFX_CHECK(copy.shareWeights(weighted) && copy.weighted());
        LIBERAFX_CHECK(copy.configure(view(quad, {0, 1, 2})) == Result::Ok && !copy.weighted());
    }
    {
        // Morphs: one morph lifts point 1 by (0, 2, 0) and tilts its normal by (1, 0, 0). Weight 0 reads the rest,
        // .5 half the delta; a skinned set morphs first, then skins (bone 0 moves everything by +x 10).
        auto quad = std::vector<LiberaProceduralModelVertex>(3);
        quad[1].position[0] = 1; quad[2].position[2] = 1;
        for (auto& vertex : quad) vertex.normal[1] = 1;
        auto morphed = PointSet{};
        LIBERAFX_CHECK(morphed.configure(view(quad, {0, 1, 2})) == Result::Ok && !morphed.animated());
        std::vector<float> deltas(3 * 6, 0.0f);
        deltas[1 * 6 + 1] = 2; deltas[1 * 6 + 3] = 1;
        const float half = .5f, two[2] = {1, 1};
        LIBERAFX_CHECK(morphed.setMorphWeights(&half, 1) == Result::InvalidArgument); // no morphs yet
        LIBERAFX_CHECK(morphed.setMorphs(deltas.data(), 0) == Result::InvalidArgument);
        LIBERAFX_CHECK(morphed.setMorphs(deltas.data(), 1) == Result::Ok && morphed.morphCount() == 1 && morphed.animated());
        double p[3];
        LIBERAFX_CHECK(morphed.read({0, Domain::Point, 1, 0, 0}, 0, p) == Result::Ok && p[1] == 0); // weights start at 0
        LIBERAFX_CHECK(morphed.setMorphWeights(two, 2) == Result::InvalidArgument);
        LIBERAFX_CHECK(morphed.setMorphWeights(&half, 1) == Result::Ok);
        LIBERAFX_CHECK(morphed.read({0, Domain::Point, 1, 0, 0}, 0, p) == Result::Ok && p[0] == 1 && p[1] == 1);
        LIBERAFX_CHECK(morphed.read({0, Domain::Point, 1, 0, 0}, 1, p) == Result::Ok && std::abs(p[0] - 1 / std::sqrt(5.0)) < 1e-6 && std::abs(p[1] - 2 / std::sqrt(5.0)) < 1e-6); // (.5, 1, 0) renormalised
        // GPU: deltas, count and weights; a new weight rewrites only the weight words.
        auto morphWords = std::vector<std::uint32_t>{};
        const PointSet* sets[] = {&morphed};
        const auto block = packGpu(sets, 1, morphWords);
        const auto* header = &morphWords[block + 1];
        float lift = 0, weight = 0;
        std::memcpy(&lift, &morphWords[block + header[18] + 1 * 6 + 1], 4);
        std::memcpy(&weight, &morphWords[block + header[20]], 4);
        LIBERAFX_CHECK(header[19] == 1 && lift == 2 && weight == .5f);
        const float full = 1;
        auto later = morphed;
        LIBERAFX_CHECK(later.setMorphWeights(&full, 1) == Result::Ok && later.geometry() == morphed.geometry());
        later.writeGpuMorphWeights(morphWords.data() + block + header[20]);
        std::memcpy(&weight, &morphWords[block + header[20]], 4);
        LIBERAFX_CHECK(weight == 1);
        // Morph, then skin.
        const std::uint16_t bones[12] = {};
        const float weights[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
        const float shift[12] = {1, 0, 0, 10, 0, 1, 0, 0, 0, 0, 1, 0};
        LIBERAFX_CHECK(later.setSkin(bones, weights, 1) == Result::Ok && later.morphCount() == 1 && later.setPose(shift, 1) == Result::Ok);
        LIBERAFX_CHECK(later.read({0, Domain::Point, 1, 0, 0}, 0, p) == Result::Ok && p[0] == 11 && p[1] == 2);
        LIBERAFX_CHECK(later.configure(view(quad, {0, 1, 2})) == Result::Ok && later.morphCount() == 0); // a new mesh clears the morphs
    }
    {
        // #107 user columns: 4 floats a point; points read their value, triangles blend corners, a missing column
        // reads zeros, a copy keeps them through shareColors, a new mesh clears them, and the GPU table finds them.
        auto tri = std::vector<LiberaProceduralModelVertex>(3);
        tri[1].position[0] = 1;
        tri[2].position[1] = 1;
        PointSet user;
        LIBERAFX_CHECK(user.configure(view(tri, {0, 1, 2})) == Result::Ok && !user.hasUserColumn(0));
        LIBERAFX_CHECK(user.width(kLbUserColumnBase) == 4 && isUserColumn(kLbUserColumnBase + 16) && !isUserColumn(kLbBoneIndicesAttribute) &&
            !isUserColumn(kLbBoneWeightsAttribute) && !isUserColumn(kLbUserColumnBase + kLbMaxUserColumns));
        std::vector<std::vector<float>> columns(3);
        columns[2] = {1, 0, 0, 0, 3, 0, 0, 0, 5, 0, 0, 0};
        LIBERAFX_CHECK(user.setUserColumns(std::vector<std::vector<float>>{{1, 2}}) == Result::InvalidArgument); // wrong length
        LIBERAFX_CHECK(user.setUserColumns(columns) == Result::Ok && user.hasUserColumn(2) && !user.hasUserColumn(0));
        double lanes[4] = {9, 9, 9, 9};
        LIBERAFX_CHECK(user.read({0, Domain::Point, 1, 0, 0}, kLbUserColumnBase + 2, lanes) == Result::Ok && lanes[0] == 3 && lanes[3] == 0);
        LIBERAFX_CHECK(user.read({0, Domain::Primitive, 0, .5f, .25f}, kLbUserColumnBase + 2, lanes) == Result::Ok &&
            std::abs(lanes[0] - (1 * .25 + 3 * .5 + 5 * .25)) < 1e-6);
        LIBERAFX_CHECK(user.read({0, Domain::Point, 1, 0, 0}, kLbUserColumnBase + 0, lanes) == Result::Ok && lanes[0] == 0); // missing
        const float rgba[12] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
        LIBERAFX_CHECK(user.setColors(rgba, 3) == Result::Ok);
        auto copy = PointSet{};
        copy = user;
        PointSet shared = copy;
        LIBERAFX_CHECK(shared.shareColors(user) && shared.hasUserColumn(2));
        auto words = std::vector<std::uint32_t>{};
        const PointSet* sets[] = {&user};
        const auto block = packGpu(sets, 1, words);
        const auto* header = &words[block + 1];
        LIBERAFX_CHECK(header[24] != 0 && words[block + header[24]] == 3 && words[block + header[24] + 1] == 0 && words[block + header[24] + 3] != 0 && header[25] == 0);
        float third = 0;
        std::memcpy(&third, &words[block + words[block + header[24] + 3] + 2 * 4], 4);
        LIBERAFX_CHECK(third == 5);
        {
            // #356: as many as one wants. Column 299 reads back, and the GPU has an offset for each column up to it and no more.
            auto many = std::vector<std::vector<float>>(300);
            for (auto c = std::size_t{}; c < many.size(); ++c) many[c].assign(12, static_cast<float>(c));
            LIBERAFX_CHECK(user.setUserColumns(many) == Result::Ok);
            LIBERAFX_CHECK(user.read({0, Domain::Point, 1, 0, 0}, kLbUserColumnBase + 299, lanes) == Result::Ok && lanes[0] == 299);
            auto wide = std::vector<std::uint32_t>{};
            const auto at = packGpu(sets, 1, wide);
            const auto table = at + wide[at + 1 + 24];
            auto last = 0.0f;
            std::memcpy(&last, &wide[at + wide[table + 300]], 4);
            LIBERAFX_CHECK(wide[table] == 300 && last == 299 && wide.size() == words.size() + 297 + (300 - 1) * 12);
        }
        LIBERAFX_CHECK(user.configure(view(tri, {0, 1, 2})) == Result::Ok && !user.hasUserColumn(2)); // a new mesh clears them
    }
    writtenNormals();
    manyPartColumns();
}
