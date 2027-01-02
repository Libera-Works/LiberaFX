#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "liberafx/engine/Procedural/LbProceduralCache.h"
#include "liberafx/engine/Procedural/LbModelBuffers.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "ModelPacket.h"
#include "PixelProgramBuilder.h"
#include "../TestCheck.h"
#include <atomic>
#include <cstdlib>
#include <new>
#include <iostream>
#include <limits>
#include <map>

static std::atomic<std::size_t> allocations{0};
void* operator new(std::size_t bytes)
{
    ++allocations;
    if (auto* data = std::malloc(bytes == 0 ? 1 : bytes))
    {
        return data;
    }
    throw std::bad_alloc();
}
void operator delete(void* data) noexcept { std::free(data); }
void operator delete(void* data, std::size_t) noexcept { std::free(data); }

namespace procedural_tests {
namespace model_packet = liberafx::model_packet;
static auto descriptor(std::uint32_t shape) -> LiberaProceduralModelDescriptor
{
    auto d = LiberaProceduralModelDescriptor{};
    d.version = 1; d.shape = shape; d.segmentsU = 16; d.segmentsV = 8;
    d.size[0] = d.size[1] = d.size[2] = 1;
    d.innerRadius = .5f; d.sweepDegrees = 360; d.turns = 2; d.tubeRadius = .08f;
    d.flags = LIBERA_PROCEDURAL_CAPPED | LIBERA_PROCEDURAL_TANGENTS;
    return d;
}
static void validGeometry(const LiberaProceduralModelView& view)
{
    LIBERAFX_CHECK(view.vertexCount > 0 && view.indexCount > 0 && view.indexCount % 3 == 0);
    for (auto i = 0u; i < view.vertexCount; ++i)
    {
        const auto& vertex = view.vertices[i];
        auto length = 0.0f, tangent = 0.0f, dot = 0.0f;
        for (auto c = 0u; c < 3; ++c)
        {
            LIBERAFX_CHECK(std::isfinite(vertex.position[c]) && vertex.position[c] >= view.boundsMin[c] - 1e-4 && vertex.position[c] <= view.boundsMax[c] + 1e-4);
            length += vertex.normal[c] * vertex.normal[c]; tangent += vertex.tangent[c] * vertex.tangent[c];
            dot += vertex.normal[c] * vertex.tangent[c];
        }
        LIBERAFX_CHECK(std::abs(length - 1) < 1e-3 && std::abs(tangent - 1) < 1e-3 && std::abs(dot) < 1e-3);
    }
    for (auto i = 0u; i < view.indexCount; ++i)
    {
        LIBERAFX_CHECK(view.indices[i] < view.vertexCount);
    }
}
static void checkModel(const model_packet::Steps& steps)
{
    auto counts = liberafx::geometry_plan::Counts{};
    LIBERAFX_CHECK(liberafx::geometry_plan::predict(steps.data(), static_cast<std::uint32_t>(steps.size()), {}, counts) ==
        liberafx::Result::Ok);
    const auto model = model_packet::build(steps);
    validGeometry(model.view());
    LIBERAFX_CHECK(model.view().vertexCount <= counts.vertices && model.view().indexCount <= counts.indices);
}
static void shapesAndModifiers()
{
    for (auto shape = 0u; shape < LIBERA_SHAPE_COUNT; ++shape)
    {
        const auto d = descriptor(shape);
        checkModel(model_packet::steps(d));
        for (auto kind = 0u; kind < LIBERA_MOD_COUNT; ++kind)
        {
            auto modifier = LiberaProceduralModelModifier{}; modifier.kind = kind; modifier.axis = 1;
            modifier.flags = LIBERA_MOD_ENABLED; modifier.count = kind == LIBERA_MOD_ARRAY ? 3 : 1;
            modifier.values[0] = .15f;
            if (kind == LIBERA_MOD_NOISE) { modifier.values[1] = 2; modifier.values[4] = .5f; }
            if (kind == LIBERA_MOD_TRANSFORM || kind == LIBERA_MOD_ARRAY) { modifier.values[6] = modifier.values[7] = modifier.values[8] = 1; }
            checkModel(model_packet::steps(d, {modifier}));
        }
    }
}
static void animationAndIsolation()
{
    auto modifier = LiberaProceduralModelModifier{};
    modifier.kind = LIBERA_MOD_WAVE; modifier.axis = 2; modifier.flags = LIBERA_MOD_ENABLED | LIBERA_MOD_ANIMATED;
    modifier.count = 1; modifier.values[0] = .2f; modifier.values[1] = 2; modifier.values[3] = 1;
    const auto steps = model_packet::steps(descriptor(LIBERA_SHAPE_PLANE), {modifier});
    auto model = model_packet::build(steps), other = model_packet::build(steps);
    const auto first = other.view().vertices[0];
    auto changed = std::uint32_t{};
    const auto indexRevision = model.view().indexRevision;
    const auto before = allocations.load();
    for (auto frame = 1; frame < 61; ++frame)
    {
        LIBERAFX_CHECK(model.evaluate(steps.data(), 2, frame / 60.0, changed) == liberafx::Result::Ok);
        LIBERAFX_CHECK(changed != 0 && model.view().indexRevision == indexRevision);
    }
    LIBERAFX_CHECK(allocations.load() == before);
    LIBERAFX_CHECK(std::memcmp(&other.view().vertices[0], &first, sizeof(first)) == 0);
    LIBERAFX_CHECK(model.evaluate(steps.data(), 2, 1, changed) == liberafx::Result::Ok && changed == 0);
    const auto revision = model.view().vertexRevision;
    auto bad = steps; bad[0].shape.segmentsU *= 2;
    LIBERAFX_CHECK(model.evaluate(bad.data(), 2, 2, changed) != liberafx::Result::Ok);
    LIBERAFX_CHECK(model.view().vertexRevision == revision);
}
static void pivotsAndLimits()
{
    auto d = descriptor(LIBERA_SHAPE_CYLINDER); d.pivotMode = LIBERA_PIVOT_BASE;
    const auto base = model_packet::build(model_packet::steps(d));
    LIBERAFX_CHECK(std::abs(base.view().pivot[1] - base.view().boundsMin[1]) < 1e-6);
    d.pivotMode = LIBERA_PIVOT_CUSTOM; d.pivot[0] = 3; d.pivot[1] = -2; d.pivot[2] = 1;
    const auto custom = model_packet::build(model_packet::steps(d));
    LIBERAFX_CHECK(custom.view().pivot[0] == 3 && custom.view().vertices[0].position[0] == base.view().vertices[0].position[0]);
    d.segmentsU = 256; d.segmentsV = 128;
    auto mod = LiberaProceduralModelModifier{}; mod.kind = LIBERA_MOD_ARRAY; mod.count = 64; mod.flags = LIBERA_MOD_ENABLED;
    mod.values[6] = mod.values[7] = mod.values[8] = 1;
    const auto large = model_packet::steps(d, {mod});
    auto counts = liberafx::geometry_plan::Counts{};
    LIBERAFX_CHECK(liberafx::geometry_plan::predict(large.data(), 2, {}, counts) == liberafx::Result::InsufficientWork);
}
static void particleTextures()
{
    using namespace liberafx::procedural;
    const auto layout = particleCustomTextureLayout(3, 5, 2);
    LIBERAFX_CHECK(layout && layout.width == 2 && layout.height == 2 && layout.floats == 15);
    LIBERAFX_CHECK(!particleCustomTextureLayout(4, 5, 2));
    LIBERAFX_CHECK(!particleCustomTextureLayout(SIZE_MAX, 2, 4096));
    // A program as a texture: 256 rows in each line, and zeros after the last.
    LIBERAFX_CHECK(programTextureHeight(0) == 1 && programTextureHeight(256) == 1 && programTextureHeight(257) == 2);
    auto rows = std::vector<float>(257 * 4, 2.0f);
    rows[256 * 4] = 7;
    auto texels = std::vector<float>(512 * 4, -1.0f);
    programTexels(rows.data(), rows.size(), texels.data());
    LIBERAFX_CHECK(texels[0] == 2 && texels[256 * 4] == 7 && texels[257 * 4] == 0 && texels.back() == 0);
}
static void contentSharing()
{
    using namespace liberafx::procedural_adapter;
    auto program = liberafx::pixel_program_test::ProgramBuilder{};
    const auto colour = program.value(1, .5f, .25f, 1);
    program.step(liberafx::procedural::PixelOperation::Swizzle, 0, colour, program.value(2, 1, 0, 3));
    program.header.kind = 1;
    const auto read = [](liberafx::pixel_program_test::ProgramBuilder from)
    {
        const auto bytes = from.packet();
        auto result = Definition{};
        LIBERAFX_CHECK(decode(bytes.data(), bytes.size(), result) == LIBERA_OK);
        return result;
    };
    const auto definition = read(program);
    const auto key = staticIdentity(definition); LIBERAFX_CHECK(!key.empty() && staticIdentity(read(program)) == key);
    auto other = program; other.constants[0][0] = .75f;
    LIBERAFX_CHECK(staticIdentity(read(other)) != key);
    // A material without a wire is one program for all effects; a wire or the time ends that.
    other = program; other.header.kind = 2;
    LIBERAFX_CHECK(constantProgram(read(other)) == definition.rows && constantProgram(definition).empty());
    auto wired = read(other);
    auto input = Input{}; input.id = "colour"; input.width = 2; input.connected = true;
    wired.inputs = {input, input};
    wired.pixelTargets = {{0, {1, 0, -1, -1}}, {0, {-1, -1, -1, 0}}};
    LIBERAFX_CHECK(staticIdentity(wired).empty() && constantProgram(wired).empty());
    other.step(liberafx::procedural::PixelOperation::Time, 0);
    LIBERAFX_CHECK(staticIdentity(read(other)).empty() && !constantProgram(read(other)).empty());
    // Each update writes the lanes that a wire has, and says whether something changed.
    auto given = std::array<double, 4>{3, 4, 0, 0};
    const auto source = Read([&](const auto&, double* values, std::uint8_t& width)
    {
        std::copy(given.begin(), given.end(), values); width = 2;
        return LIBERA_OK;
    });
    auto dirty = false;
    auto resource = Resource(wired);
    LIBERAFX_CHECK(resource.initialize() == LIBERA_OK && resource.update(source, 0, dirty) == LIBERA_OK && dirty);
    const auto* row = resource.rows().data() + 8;
    LIBERAFX_CHECK(row[0] == 4 && row[1] == 3 && row[2] == .25f && row[3] == 3);
    LIBERAFX_CHECK(resource.update(source, 1, dirty) == LIBERA_OK && !dirty);
    given[1] = 5;
    LIBERAFX_CHECK(resource.update(source, 2, dirty) == LIBERA_OK && dirty && row[0] == 5);
    wired.pixelTargets[1].row = 9;
    LIBERAFX_CHECK(Resource(wired).initialize() == LIBERA_INVALID_ARGUMENT);
    auto cache = StaticResourceCache<int>{};
    auto first = std::make_shared<int>(7); cache.insert(key, first);
    auto second = cache.find(key); LIBERAFX_CHECK(second == first);
    first.reset(); LIBERAFX_CHECK(*second == 7);
    second.reset(); LIBERAFX_CHECK(!cache.find(key));
}
// #192: a resource with a model: connected inputs write into their step, a fixed model keeps no steps, and an old one says so.
static void modelResources()
{
    using namespace liberafx;
    using namespace liberafx::procedural_adapter;
    const auto shape = model_packet::simpleShape(LIBERA_SHAPE_CYLINDER);
    auto twist = LiberaProceduralModelModifier{};
    twist.kind = LIBERA_MOD_TWIST; twist.axis = 1; twist.flags = LIBERA_MOD_ENABLED; twist.count = 1; twist.values[0] = 40;
    const auto packet = [&](const LiberaProceduralModelModifier& m) { return model_packet::write(shape, {m}); };
    auto definition = Definition{};
    auto bytes = packet(twist);
    LIBERAFX_CHECK(procedural_adapter::decode(bytes.data(), bytes.size(), definition) == LIBERA_OK && definition.kind == 0);
    const auto key = staticIdentity(definition);
    LIBERAFX_CHECK(!key.empty());
    auto dirty = false;
    auto view = LiberaProceduralModelView{};
    const auto none = Read{};
    auto fixed = Resource(definition);
    LIBERAFX_CHECK(fixed.initialize() == LIBERA_OK && fixed.definition().steps.empty());
    LIBERAFX_CHECK(fixed.update(none, 0, dirty) == LIBERA_OK && dirty && fixed.view(view) == LIBERA_OK);
    LIBERAFX_CHECK(fixed.update(none, 1, dirty) == LIBERA_OK && !dirty);
    validGeometry(view);

    twist.flags |= LIBERA_MOD_ANIMATED;
    bytes = packet(twist);
    LIBERAFX_CHECK(procedural_adapter::decode(bytes.data(), bytes.size(), definition) == LIBERA_OK);
    LIBERAFX_CHECK(staticIdentity(definition).empty());
    auto input = Input{};
    input.width = 1;
    input.connected = true;
    input.defaults = {40};
    definition.inputs.push_back(input);
    auto wrong = Resource(definition);
    LIBERAFX_CHECK(wrong.initialize() == LIBERA_INVALID_ARGUMENT); // an input without its target
    definition.targets.push_back({1, 0});
    auto angle = 40.0;
    const auto source = Read([&](const ribbon_adapter::Id&, double* values, std::uint8_t& width) -> LiberaResult
    {
        values[0] = angle;
        width = 1;
        return LIBERA_OK;
    });
    auto live = Resource(definition);
    LIBERAFX_CHECK(live.initialize() == LIBERA_OK && live.update(source, 0, dirty) == LIBERA_OK && dirty);
    const auto before = allocations.load();
    for (angle = 41; angle < 60; ++angle)
    {
        LIBERAFX_CHECK(live.update(source, 0, dirty) == LIBERA_OK && dirty);
    }
    LIBERAFX_CHECK(allocations.load() == before);
    angle = 59;
    LIBERAFX_CHECK(live.update(source, 1, dirty) == LIBERA_OK && !dirty);
    twist.flags = LIBERA_MOD_ENABLED; twist.values[0] = 59;
    bytes = packet(twist);
    LIBERAFX_CHECK(procedural_adapter::decode(bytes.data(), bytes.size(), definition) == LIBERA_OK);
    LIBERAFX_CHECK(staticIdentity(definition) != key);
    definition.inputs.clear(); definition.targets.clear();
    auto same = Resource(definition);
    auto expected = LiberaProceduralModelView{};
    LIBERAFX_CHECK(same.initialize() == LIBERA_OK && same.view(expected) == LIBERA_OK && live.view(view) == LIBERA_OK);
    LIBERAFX_CHECK(view.vertexCount == expected.vertexCount &&
        std::memcmp(view.vertices, expected.vertices, view.vertexCount * sizeof(*view.vertices)) == 0);

    const auto old = model_packet::old();
    definition.kind = 2;
    LIBERAFX_CHECK(procedural_adapter::decode(old.data(), old.size(), definition) == LIBERA_UNSUPPORTED_BINARY && definition.kind == 2);

    // The same packet through the C entry points.
    auto* instance = static_cast<LiberaGeometryPlanInstance*>(nullptr);
    auto changed = std::uint32_t{};
    LIBERAFX_CHECK(libera_geometry_plan_create(old.data(), static_cast<std::uint32_t>(old.size()), &instance) != LIBERA_OK && !instance);
    LIBERAFX_CHECK(libera_geometry_plan_create(bytes.data(), static_cast<std::uint32_t>(bytes.size()), &instance) == LIBERA_OK);
    LIBERAFX_CHECK(libera_geometry_plan_evaluate(instance, .5, &changed) == LIBERA_OK && changed == 0);
    LIBERAFX_CHECK(libera_geometry_plan_view(instance, &view) == LIBERA_OK && view.vertices == expected.vertices);
    libera_geometry_plan_release(instance);
}
// #192: a model that copies to Point Sets is empty until they all have points, says so once, and is then like any other.
static void modelsOfPointSets()
{
    using namespace liberafx;
    using namespace liberafx::procedural_adapter;
    const auto bytes = model_packet::writeCopies(model_packet::simpleShape(LIBERA_SHAPE_BOX), 2);
    auto definition = Definition{};
    LIBERAFX_CHECK(procedural_adapter::decode(bytes.data(), bytes.size(), definition) == LIBERA_OK);
    definition.name = "Crowd";
    definition.pointSets = {{4, "Ring"}, {7, "Line"}};
    LIBERAFX_CHECK(staticIdentity(definition).empty());
    auto ring = std::uint32_t{}, line = std::uint32_t{};
    auto reads = 0;
    const auto points = ReadPoints([&](std::uint32_t index, point_set::PointSet& set)
    {
        LIBERAFX_CHECK(index == 4 || index == 7);
        ++reads;
        auto knots = std::vector<point_set::CurveKnot>(index == 4 ? ring : line);
        for (auto i = std::size_t{}; i < knots.size(); ++i)
        {
            knots[i].position[0] = static_cast<float>(i);
            knots[i].up[1] = 1;
        }
        return !knots.empty() &&
            set.configureCurve(knots.data(), static_cast<std::uint32_t>(knots.size()), point_set::CurveType::CatmullRom, false) == Result::Ok;
    });
    auto dirty = true;
    auto view = LiberaProceduralModelView{};
    const auto empty = [&](Resource& model, double time)
    {
        dirty = true;
        LIBERAFX_CHECK(model.update({}, time, dirty, points) == LIBERA_OK && !dirty);
        LIBERAFX_CHECK(model.view(view) == LIBERA_OK && view.vertexCount == 0 && view.indexCount == 0);
    };
    auto model = Resource(definition);
    LIBERAFX_CHECK(model.initialize() == LIBERA_OK);
    empty(model, 0);
    empty(model, 0);
    LIBERAFX_CHECK(model.takeMessage().empty()); // the sets may come in the same frame
    ring = 3;
    empty(model, .1);
    LIBERAFX_CHECK(model.takeMessage() == "The Procedural Model 'Crowd' draws nothing until the Point Set 'Line' has points.");
    empty(model, .2);
    LIBERAFX_CHECK(model.takeMessage().empty());
    line = 5;
    LIBERAFX_CHECK(model.update({}, .3, dirty, points) == LIBERA_OK && dirty);
    const auto done = reads;
    LIBERAFX_CHECK(model.view(view) == LIBERA_OK);
    validGeometry(view);
    const auto single = model_packet::build(model_packet::steps(model_packet::simpleShape(LIBERA_SHAPE_BOX)));
    LIBERAFX_CHECK(view.vertexCount == single.view().vertexCount * 15);
    line = 9;
    LIBERAFX_CHECK(model.update({}, .4, dirty, points) == LIBERA_OK && !dirty && reads == done && model.takeMessage().empty());

    // Points that make too much: empty, and one message with the counts.
    line = 60000;
    auto large = Resource(definition);
    LIBERAFX_CHECK(large.initialize() == LIBERA_OK);
    empty(large, 0);
    LIBERAFX_CHECK(large.takeMessage().find("'Crowd' is not drawn: with 3 points of the Point Set 'Ring', 60000 points of") != std::string::npos);
    empty(large, 1);
    LIBERAFX_CHECK(large.takeMessage().empty());
    line = 5;
    definition.maximumBytes = 1000;
    auto limited = Resource(definition);
    LIBERAFX_CHECK(limited.initialize() == LIBERA_OK);
    empty(limited, 0);
    LIBERAFX_CHECK(limited.takeMessage().find("takes too much memory") != std::string::npos);
}
// #651: a surface over the lines of a Point Set waits for them; lines that cannot be filled draw nothing and say why, once.
static void surfaceOverLines()
{
    using namespace liberafx;
    using namespace liberafx::procedural_adapter;
    auto definition = Definition{};
    definition.name = "Plate";
    definition.pointSets = {{3, "Outline"}};
    auto& step = definition.steps.emplace_back();
    step.operation = geometry_plan::Operation::PointSet;
    step.mesh.fill = 1;
    step.mesh.precision = .002f;
    LIBERAFX_CHECK(pointSetProblem(definition) == nullptr);
    step.mesh.fill = 3; // a second set that is not listed, and then one
    LIBERAFX_CHECK(pointSetProblem(definition) != nullptr);
    definition.pointSets.push_back({5, "Hole"});
    LIBERAFX_CHECK(pointSetProblem(definition) == nullptr);
    definition.pointSets.pop_back();
    step.mesh.fill = 1;
    auto set = point_set::PointSet{};
    const auto points = ReadPoints([&](std::uint32_t, point_set::PointSet& out)
    {
        out = set;
        return set.count(point_set::Domain::Point) != 0;
    });
    auto dirty = false;
    auto view = LiberaProceduralModelView{};
    const auto lines = [&](const std::vector<std::array<float, 2>>& places)
    {
        auto knots = std::vector<point_set::CurveKnot>(places.size());
        for (auto i = std::size_t{}; i < places.size(); ++i)
        {
            knots[i].position[0] = places[i][0];
            knots[i].position[1] = places[i][1];
            knots[i].up[2] = -1;
        }
        LIBERAFX_CHECK(set.configureCurve(knots.data(), static_cast<std::uint32_t>(knots.size()), point_set::CurveType::Bezier, true) == Result::Ok);
    };
    auto plate = Resource(definition);
    LIBERAFX_CHECK(plate.initialize() == LIBERA_OK && plate.update({}, 0, dirty, points) == LIBERA_OK && !dirty);
    lines({{0, 0}, {2, 0}, {2, 1}, {0, 1}});
    LIBERAFX_CHECK(plate.update({}, .1, dirty, points) == LIBERA_OK && dirty && plate.view(view) == LIBERA_OK);
    validGeometry(view);
    LIBERAFX_CHECK(view.vertexCount == 4 && view.indexCount == 6 && view.vertices[0].normal[2] == -1 && plate.takeMessage().empty());
    const auto message = [&]
    {
        auto bad = Resource(definition);
        auto nothing = LiberaProceduralModelView{};
        LIBERAFX_CHECK(bad.initialize() == LIBERA_OK && bad.update({}, 0, dirty, points) == LIBERA_OK && !dirty);
        LIBERAFX_CHECK(bad.view(nothing) == LIBERA_OK && nothing.vertexCount == 0);
        return bad.takeMessage();
    };
    lines({{0, 0}, {1, 0}, {2, 0}});
    LIBERAFX_CHECK(message() == "The Procedural Model 'Plate' is not drawn: the lines of the Point Set 'Outline' enclose no surface.");
    definition.steps[0].mesh.distance = .01f;
    lines({{0, 0}, {5000, 0}, {0, 5000}});
    LIBERAFX_CHECK(message().find("are too many to fill") != std::string::npos);
    LIBERAFX_CHECK(set.configure(view) == Result::Ok);
    LIBERAFX_CHECK(message().find("it is not a spline") != std::string::npos);
}
// #192: a Sweep along a spline Point Set waits for it in the same way, and takes over whether it is closed.
static void sweepAlongAPointSet()
{
    using namespace liberafx;
    using namespace liberafx::procedural_adapter;
    auto definition = Definition{};
    definition.name = "Tube";
    definition.pointSets = {{2, "Path"}};
    auto& step = definition.steps.emplace_back();
    step.operation = geometry_plan::Operation::Sweep;
    step.sweep.path = geometry_plan::SweepPath::Given;
    std::fill_n(step.sweep.radiusCurve, geometry_plan::kLbSweepCurveSamples, 1.0f);
    auto set = point_set::PointSet{};
    const auto points = ReadPoints([&](std::uint32_t index, point_set::PointSet& out)
    {
        LIBERAFX_CHECK(index == 2);
        out = set;
        return set.count(point_set::Domain::Point) != 0;
    });
    auto dirty = false;
    auto view = LiberaProceduralModelView{};
    auto waiting = Resource(definition);
    LIBERAFX_CHECK(waiting.initialize() == LIBERA_OK && waiting.update({}, 0, dirty, points) == LIBERA_OK && !dirty);
    LIBERAFX_CHECK(waiting.view(view) == LIBERA_OK && view.vertexCount == 0);
    auto knots = std::vector<point_set::CurveKnot>(3);
    knots[1].position[0] = knots[2].position[0] = knots[2].position[2] = 1;
    for (auto& knot : knots)
    {
        std::fill_n(knot.scale, 3, 1.0f);
    }
    LIBERAFX_CHECK(set.configureCurve(knots.data(), 3, point_set::CurveType::CatmullRom, true) == Result::Ok);
    LIBERAFX_CHECK(waiting.update({}, .1, dirty, points) == LIBERA_OK && dirty && waiting.view(view) == LIBERA_OK);
    validGeometry(view);
    LIBERAFX_CHECK(view.vertexCount == 33 * 13);
    // This one stands still: a curve that comes later changes nothing. A moving one follows, and stays when the game has none.
    const auto heightOf = [&](Resource& resource)
    {
        LIBERAFX_CHECK(resource.update({}, .2, dirty, points) == LIBERA_OK && resource.view(view) == LIBERA_OK);
        return view.boundsMax[1];
    };
    definition.steps[0].sweep.moving = 1;
    auto following = Resource(definition);
    LIBERAFX_CHECK(following.initialize() == LIBERA_OK && std::abs(heightOf(following) - .1f) < .01f && dirty);
    heightOf(following);
    LIBERAFX_CHECK(!dirty);
    for (auto& knot : knots)
    {
        knot.position[1] = 5;
    }
    LIBERAFX_CHECK(set.configureCurve(knots.data(), 3, point_set::CurveType::CatmullRom, true) == Result::Ok);
    LIBERAFX_CHECK(heightOf(waiting) < 1 && !dirty && heightOf(following) > 5 && dirty);
    set = {};
    LIBERAFX_CHECK(heightOf(following) > 5 && !dirty);
    definition.steps[0].sweep.moving = 0;
    // #116 several curves in the set: a skin on each. The same model as a set of one curve, which says nothing of the number.
    auto letters = knots;
    letters.insert(letters.end(), knots.begin(), knots.end());
    const std::uint32_t counts[]{3, 0, 3};
    const std::uint8_t closed[]{1, 0, 0};
    LIBERAFX_CHECK(set.configureCurves(letters.data(), counts, closed, 3, point_set::CurveType::CatmullRom) == Result::Ok);
    auto several = Resource(definition);
    LIBERAFX_CHECK(several.initialize() == LIBERA_OK && several.update({}, 0, dirty, points) == LIBERA_OK && dirty && several.view(view) == LIBERA_OK);
    validGeometry(view);
    LIBERAFX_CHECK(view.vertexCount == 2 * 33 * 13);
    // A Point Set that is no spline: nothing is drawn, and one message.
    LIBERAFX_CHECK(set.configure(view) == Result::Ok);
    auto wrong = Resource(definition);
    LIBERAFX_CHECK(wrong.initialize() == LIBERA_OK && wrong.update({}, 0, dirty, points) == LIBERA_OK && !dirty);
    LIBERAFX_CHECK(wrong.takeMessage().find("the Point Set of a Sweep is not a spline") != std::string::npos);
}
static void solidifyClosesSeams()
{
    for (const auto shape : {LIBERA_SHAPE_PLANE, LIBERA_SHAPE_BOX, LIBERA_SHAPE_SPHERE, LIBERA_SHAPE_CYLINDER, LIBERA_SHAPE_TORUS})
    {
        auto d = descriptor(shape); d.segmentsU = 8; d.segmentsV = 4;
        auto modifier = LiberaProceduralModelModifier{}; modifier.kind = LIBERA_MOD_SOLIDIFY;
        modifier.count = 1; modifier.flags = LIBERA_MOD_ENABLED; modifier.values[0] = .05f;
        const auto model = model_packet::build(model_packet::steps(d, {modifier}));
        const auto view = model.view();
        auto positions = std::map<std::array<int, 3>, uint32_t>{};
        auto ids = std::vector<uint32_t>(view.vertexCount);
        for (auto i = 0u; i < view.vertexCount; ++i)
        {
            auto key = std::array<int, 3>{};
            for (auto c = 0u; c < 3; ++c)
            {
                key[c] = static_cast<int>(std::round(view.vertices[i].position[c] * 100000));
            }
            const auto [entry, inserted] = positions.emplace(key, static_cast<uint32_t>(positions.size()));
            ids[i] = entry->second;
        }
        auto edges = std::map<std::array<uint32_t, 2>, std::array<int, 2>>{};
        for (auto triangle = 0u; triangle < view.indexCount; triangle += 3)
        {
            const uint32_t face[] = {ids[view.indices[triangle]], ids[view.indices[triangle + 1]], ids[view.indices[triangle + 2]]};
            if (face[0] == face[1] || face[1] == face[2] || face[2] == face[0])
            {
                continue;
            }
            for (auto edge = 0u; edge < 3; ++edge)
            {
                const auto a = face[edge], b = face[(edge + 1) % 3];
                auto& counts = edges[{std::min(a, b), std::max(a, b)}];
                ++counts[0]; counts[1] += a < b ? 1 : -1;
            }
        }
        for (const auto& [edge, counts] : edges)
        {
            if (counts[0] != 2 || counts[1] != 0)
            {
                std::cerr << "open solidify seam shape=" << shape << " edge count=" << counts[0] << " winding=" << counts[1] << '\n';
                LIBERAFX_CHECK(false);
            }
        }
    }
}
// #394: the vertices a host writes into the buffers it keeps are the ones convertCoordinates gives, one by one, and only a
// change asks for a write.
static void modelBuffers()
{
    using namespace liberafx;
    using namespace liberafx::procedural_adapter;
    auto twist = LiberaProceduralModelModifier{};
    twist.kind = LIBERA_MOD_TWIST; twist.axis = 1; twist.flags = LIBERA_MOD_ENABLED | LIBERA_MOD_ANIMATED; twist.count = 1;
    twist.values[0] = 40; twist.values[1] = 90;
    const auto bytes = model_packet::write(model_packet::simpleShape(LIBERA_SHAPE_CYLINDER), {twist});
    auto definition = Definition{};
    LIBERAFX_CHECK(procedural_adapter::decode(bytes.data(), bytes.size(), definition) == LIBERA_OK);
    for (const auto& basis : {CoordinateBasis::unity(), CoordinateBasis::unreal(), CoordinateBasis::godot(), CoordinateBasis{{-3, 1, 2}, 2.5}})
    {
        for (const auto along : {false, true})
        {
            auto resource = Resource(definition);
            auto view = LiberaProceduralModelView{};
            auto dirty = false;
            LIBERAFX_CHECK(resource.initialize() == LIBERA_OK && resource.update({}, 0, dirty) == LIBERA_OK);
            LIBERAFX_CHECK(resource.view(view) == LIBERA_OK);
            auto writer = ModelWriter(basis, along);
            auto change = writer.changed(view);
            LIBERAFX_CHECK(change.size && change.vertices && change.triangles);
            auto vertices = std::vector<LiberaProceduralModelVertex>(view.vertexCount);
            auto indices = std::vector<std::uint32_t>(view.indexCount);
            writer.write(view, vertices.data(), indices.data());
            LIBERAFX_CHECK(!writer.changed(view));
            LIBERAFX_CHECK(resource.update({}, .5, dirty) == LIBERA_OK && dirty && resource.view(view) == LIBERA_OK);
            change = writer.changed(view);
            LIBERAFX_CHECK(!change.size && change.vertices && !change.triangles);
            const auto bounds = writer.write(view, vertices.data(), nullptr);
            LIBERAFX_CHECK(!writer.changed(view));
            LIBERAFX_CHECK(!ModelWriter(basis, along, writer.written()).changed(view)); // a host keeps only what it wrote
            const auto box = writer.box(view);
            for (auto axis = 0; axis < 3; ++axis)
                LIBERAFX_CHECK(box.low[axis] <= bounds.low[axis] + 1e-3f && box.high[axis] >= bounds.high[axis] - 1e-3f);

            const auto host = [&](SpatialValueKind kind, const float* value) {
                const double source[3] = {value[0], value[1], value[2]};
                double out[3]{};
                LIBERAFX_CHECK(convertCoordinates(basis, kind, true, source, 3, out) == Result::Ok);
                return std::array<float, 3>{static_cast<float>(out[0]), static_cast<float>(out[1]), static_cast<float>(out[2])};
            };
            const auto pivot = host(SpatialValueKind::Position, view.pivot);
            auto farthest = 0.0f;
            for (auto i = 0u; i < view.vertexCount; ++i)
            {
                const auto position = host(SpatialValueKind::Position, view.vertices[i].position);
                const auto normal = host(SpatialValueKind::Direction, view.vertices[i].normal);
                const auto tangent = host(SpatialValueKind::Direction, view.vertices[i].tangent);
                auto square = 0.0f;
                for (auto axis = 0; axis < 3; ++axis)
                {
                    LIBERAFX_CHECK(vertices[i].position[axis] == position[axis] - pivot[axis]);
                    LIBERAFX_CHECK(vertices[i].normal[axis] == normal[axis] && vertices[i].tangent[axis] == tangent[axis]);
                    LIBERAFX_CHECK(vertices[i].position[axis] >= bounds.low[axis] && vertices[i].position[axis] <= bounds.high[axis]);
                    const auto way = vertices[i].position[axis] - (bounds.low[axis] + bounds.high[axis]) / 2;
                    square += way * way;
                }
                farthest = std::max(farthest, square);
                LIBERAFX_CHECK(std::memcmp(vertices[i].uv, view.vertices[i].uv, sizeof(float) * 8) == 0);
            }
            LIBERAFX_CHECK(std::abs(bounds.radius - std::sqrt(farthest)) <= bounds.radius * 1e-5f);
            // A face looks along its normal, or away from it: (b - a) x (c - a) in the host, turned once more where the host
            // is a mirror of the effect's space.
            const auto front = [&](const std::uint32_t* corner) {
                const auto *a = vertices[corner[0]].position, *b = vertices[corner[1]].position, *c = vertices[corner[2]].position;
                const float u[] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                const auto* n = vertices[corner[0]].normal;
                return (u[1] * v[2] - u[2] * v[1]) * n[0] + (u[2] * v[0] - u[0] * v[2]) * n[1] + (u[0] * v[1] - u[1] * v[0]) * n[2];
            };
            auto right = 0u, wrong = 0u;
            for (auto i = 0u; i < view.indexCount; i += 3)
            {
                const auto value = front(indices.data() + i);
                if (value != 0) ++(value > 0 == along ? right : wrong);
            }
            LIBERAFX_CHECK(right > 0 && wrong * 10 < right);
        }
    }
}
}
int main()
{
    procedural_tests::shapesAndModifiers(); procedural_tests::modelResources(); procedural_tests::sweepAlongAPointSet(); procedural_tests::surfaceOverLines();
    procedural_tests::shapesAndModifiers(); procedural_tests::modelResources(); procedural_tests::modelsOfPointSets(); procedural_tests::animationAndIsolation();
    procedural_tests::pivotsAndLimits(); procedural_tests::particleTextures();
    procedural_tests::solidifyClosesSeams(); procedural_tests::contentSharing(); procedural_tests::modelBuffers();
    std::cout << "Procedural resource contracts passed\n";
}
