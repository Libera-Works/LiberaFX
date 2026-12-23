// #302 a project's own renderer (LbRendererFrame.h): project-renderer.lfxp against the same package with decals.
//   liberafx_renderer_frame_tests <visual-check folder>
// The frame's columns are the Render Graph's outputs that a decal of the same particles gives, in host axes and units and
// relative to the instance's origin; sorting, the Draw Matrix, the camera, the boxes, and broken packages.
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbRendererFrame.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

namespace {
using namespace liberafx;
using draw::RendererFrame;

auto bytesOf(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    return {std::istreambuf_iterator<char>(file), {}};
}

auto load(const std::filesystem::path& path) -> SpawnablePackage
{
    const auto bytes = bytesOf(path);
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    return package;
}

auto describe(const std::string& json, draw::RenderDescription& out, draw::DescribeError* error = nullptr) -> Result
{
    return draw::describeRender(reinterpret_cast<const std::uint8_t*>(json.data()), json.size(), out, false, error);
}
auto describe(const std::vector<std::uint8_t>& json) -> draw::RenderDescription
{
    auto out = draw::RenderDescription{};
    LIBERAFX_CHECK(describe(std::string(json.begin(), json.end()), out) == Result::Ok);
    return out;
}
auto only(const draw::RenderDescription& description, draw::Kind kind) -> const draw::Draw&
{
    const auto found = std::find_if(description.draws.begin(), description.draws.end(), [&](const auto& item) { return item.kind == kind; });
    LIBERAFX_CHECK(found != description.draws.end());
    return *found;
}

auto near(double actual, double expected) -> bool { return std::abs(actual - expected) <= 1e-4 * std::max(1.0, std::abs(expected)); }

// What a decal renderer computes for the same draw: every particle's outputs in host space, by particle id.
auto reference(SpawnableHost& host, const SpawnableScope& scope, const draw::Draw& draw) -> std::map<std::uint64_t, std::vector<double>>
{
    auto count = std::size_t{}, written = std::size_t{};
    LIBERAFX_CHECK(host.cpuParticleCount(scope, draw.systemNodeId.data(), count) == Result::Ok);
    const auto& program = *draw.renderGraph;
    const auto customs = static_cast<std::size_t>(program.customSlotCount());
    auto particles = std::vector<RenderParticle>(count);
    auto custom = std::vector<double>(count * customs + 1);
    LIBERAFX_CHECK(host.cpuParticleReadRender(scope, draw.systemNodeId.data(), 0, particles.data(), count, written, custom.data(), customs) == Result::Ok);
    double matrix[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const double view[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (auto row = 0u; draw.drawMatrix && row < 4; ++row)
    {
        auto width = std::uint8_t{};
        const auto* id = (*draw.drawMatrix)[row].data();
        LIBERAFX_CHECK((scope.kind == SpawnableScopeKind::Effect ? host.rootValue(id, matrix + row * 4, width)
            : host.childValue(scope.containerId, scope.instanceId, id, matrix + row * 4, width)) == Result::Ok && width == 4);
    }
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    LIBERAFX_CHECK(RenderGraphEvaluator::create(draw.renderGraph, evaluator) == Result::Ok);
    LIBERAFX_CHECK(evaluator->setView(view, kLbDefaultRenderProjection) == Result::Ok && evaluator->setContext(matrix, 1) == Result::Ok);
    auto outputs = std::vector<double>(count * program.stride());
    LIBERAFX_CHECK(evaluator->evaluate(particles.data(), count, custom.data(), customs, outputs.data()) == Result::Ok);
    LIBERAFX_CHECK(convertRenderOutputsToHost(program, host.coordinateBasis(), outputs.data(), count) == Result::Ok);
    auto result = std::map<std::uint64_t, std::vector<double>>{};
    for (auto index = std::size_t{}; index < count; ++index)
        result[particles[index].id] = {outputs.begin() + index * program.stride(), outputs.begin() + (index + 1) * program.stride()};
    return result;
}

void same(const RendererFrame& frame, const std::map<std::uint64_t, std::vector<double>>& expected)
{
    LIBERAFX_CHECK(frame.count() == expected.size() && frame.columnCount() == 6);
    for (auto index = std::size_t{}; index < frame.count(); ++index)
    {
        const auto& row = expected.at(frame.ids()[index]);
        for (auto column = std::size_t{}; column < frame.columnCount(); ++column)
        {
            const auto& info = *frame.columnInfo(column);
            LIBERAFX_CHECK(frame.findColumn(info.id) == static_cast<std::ptrdiff_t>(column));
            for (auto lane = 0u; lane < info.width; ++lane)
                LIBERAFX_CHECK(near(frame.columnValues(column)[index * info.width + lane], row[info.offset + lane]));
        }
        LIBERAFX_CHECK(frame.lives()[index] == 1000 && near(frame.ages()[index], 0.5));
    }
}

struct Playing
{
    std::unique_ptr<SpawnableHost> host;
    SpawnableScope cell{};
};

auto play(const std::filesystem::path& file, const CoordinateBasis& basis, const double owner[12]) -> Playing
{
    auto result = Playing{};
    LIBERAFX_CHECK(SpawnableHost::create(load(file), {}, result.host) == Result::Ok);
    auto& host = *result.host;
    LIBERAFX_CHECK(host.setCoordinateBasis(basis) == Result::Ok && host.setOwnerMatrix(owner, 12) == Result::Ok);
    for (auto frame = 0; frame <= 5; ++frame) LIBERAFX_CHECK(host.advance(frame * 0.1, frame ? 0.1 : 0) == Result::Ok);
    auto spawned = 0;
    for (auto event = SpawnableHostEvent{}; host.popEvent(event);)
    {
        if (event.kind != SpawnableHostEventKind::Spawn) continue;
        ++spawned;
        result.cell.kind = SpawnableScopeKind::Instance;
        std::memcpy(result.cell.containerId, event.containerId, 16);
        result.cell.instanceId = event.instanceId;
    }
    LIBERAFX_CHECK(spawned == 1);
    return result;
}

void frames(const std::filesystem::path& folder, const CoordinateBasis& basis, const double owner[12])
{
    const auto package = load(folder / "project-renderer.lfxp"), decals = load(folder / "project-renderer.decal.lfxp");
    const auto root = describe(package.rootRenderConfiguration), rootDecals = describe(decals.rootRenderConfiguration);
    LIBERAFX_CHECK(package.templates.size() == 1 && root.draws.size() == 2);
    const auto group = describe(package.templates[0].renderConfiguration), groupDecals = describe(decals.templates[0].renderConfiguration);
    const auto& rings = only(root, draw::Kind::Project);
    const auto& inner = only(group, draw::Kind::Project);
    const auto unit = basis.unitsPerMetre;

    // What the reader keeps.
    LIBERAFX_CHECK(rings.project && rings.project->name == "tests.renderers.fx/Rings" && rings.project->typeId[0] == 0x30 &&
        rings.project->values.size() == 4 && inner.project->name == rings.project->name);
    const auto& values = rings.project->values;
    LIBERAFX_CHECK(values[0].id == "rings" && values[0].type == draw::RendererValueType::Int && values[0].width == 1 && values[0].value[0] == 3);
    LIBERAFX_CHECK(values[1].width == 4 && values[1].value[2] == 0.25 && values[2].type == draw::RendererValueType::Bool);
    LIBERAFX_CHECK(values[3].type == draw::RendererValueType::String && values[3].text == "A" && values[3].width == 0);

    auto playing = play(folder / "project-renderer.lfxp", basis, owner);
    auto& host = *playing.host;
    auto frame = std::unique_ptr<RendererFrame>{};
    LIBERAFX_CHECK(RendererFrame::create(only(root, draw::Kind::Decal), frame) == Result::InvalidArgument && !frame);
    LIBERAFX_CHECK(RendererFrame::create(rings, frame) == Result::Ok && frame->count() == 0 && !frame->ids());

    // The camera stands beyond the last particle on the effect's x axis: drawn from far to near is ascending x.
    double camera[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const double projection[4]{0, 1, 1.5, 0.1 * unit};
    double there[3]{}, along[3]{}; // the effect's x axis in the host, turned by the owner: one metre
    LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Vector, true, std::array<double, 3>{1, 0, 0}.data(), 3, there) == Result::Ok);
    for (auto axis = 0; axis < 3; ++axis)
        along[axis] = owner[axis * 4] * there[0] + owner[axis * 4 + 1] * there[1] + owner[axis * 4 + 2] * there[2];
    const auto standAt = [&](double metres) {
        for (auto axis = 0; axis < 3; ++axis) camera[axis * 4 + 3] = along[axis] * metres + owner[axis * 4 + 3];
    };
    standAt(100);
    auto view = draw::RendererFrameView{};
    view.cameraToWorld = camera;
    LIBERAFX_CHECK(frame->update(host, {}, view) == Result::InvalidArgument && frame->count() == 0); // no projection
    view.projection = projection;
    LIBERAFX_CHECK(frame->update(host, {}, view) == Result::Ok && frame->count() == 5);
    same(*frame, reference(host, {}, only(rootDecals, draw::Kind::Decal).nodeId == rings.nodeId ? rootDecals.draws[0] : rootDecals.draws[1]));
    const auto effectX = [&](std::size_t index) {
        const auto* row = frame->columnValues(static_cast<std::size_t>(frame->findColumn("position"))) + index * 3;
        return (row[0] * along[0] + row[1] * along[1] + row[2] * along[2]) / (unit * unit);
    };
    for (auto index = std::size_t{1}; index < 5; ++index) LIBERAFX_CHECK(near(effectX(index) - effectX(index - 1), 1));
    LIBERAFX_CHECK(frame->hasCamera() && std::equal(camera, camera + 16, frame->camera().begin()) &&
        std::equal(projection, projection + 4, frame->projection().begin()));
    for (auto axis = 0u; axis < 3; ++axis)
        LIBERAFX_CHECK(near(frame->origin()[axis], owner[axis * 4 + 3]) && near(frame->drawMatrix()[axis * 4 + 3], owner[axis * 4 + 3]));

    // From the other side the order turns round, and the same memory is used.
    standAt(-100);
    const auto* memory = frame->ids();
    LIBERAFX_CHECK(frame->update(host, {}, view) == Result::Ok && frame->ids() == memory && effectX(0) > effectX(4));

    // Auto bounds: the positions' box grown by the card's padding.
    LIBERAFX_CHECK(rings.bounds.mode == draw::BoundsMode::Auto && frame->hasBounds());
    const auto position = static_cast<std::size_t>(frame->findColumn("position"));
    for (auto axis = 0u; axis < 3; ++axis)
    {
        auto low = 1e30, high = -1e30;
        for (auto index = std::size_t{}; index < 5; ++index)
        {
            low = std::min(low, static_cast<double>(frame->columnValues(position)[index * 3 + axis]));
            high = std::max(high, static_cast<double>(frame->columnValues(position)[index * 3 + axis]));
        }
        LIBERAFX_CHECK(near(frame->boundsMin()[axis], low - rings.bounds.padding * unit) && near(frame->boundsMax()[axis], high + rings.bounds.padding * unit));
    }
    frame->clear();
    LIBERAFX_CHECK(frame->count() == 0 && !frame->ids() && !frame->columnValues(0) && !frame->hasBounds());

    // Fixed: the card's box in the owner's frame; without an owner there is none.
    auto boxed = rings;
    boxed.bounds.mode = draw::BoundsMode::Fixed;
    boxed.bounds.center = {};
    boxed.bounds.extent = {2, 2, 2};
    boxed.bounds.padding = 0;
    LIBERAFX_CHECK(RendererFrame::create(boxed, frame) == Result::Ok && frame->update(host, {}) == Result::Ok);
    LIBERAFX_CHECK(frame->count() == 5 && !frame->hasBounds() && !frame->hasCamera());
    double ownerMatrix[16]{};
    std::copy(owner, owner + 12, ownerMatrix);
    ownerMatrix[15] = 1;
    auto owned = draw::RendererFrameView{};
    owned.ownerToWorld = ownerMatrix;
    LIBERAFX_CHECK(frame->update(host, {}, owned) == Result::Ok && frame->hasBounds());
    for (auto axis = 0u; axis < 3; ++axis) LIBERAFX_CHECK(near(frame->boundsMax()[axis] + frame->boundsMin()[axis], 0));

    // The instance of the group: its Draw Matrix (scale 2, x + 1); the camera is not passed on, nothing depends on it.
    LIBERAFX_CHECK(RendererFrame::create(inner, frame) == Result::Ok && frame->update(host, playing.cell, view) == Result::Ok);
    LIBERAFX_CHECK(frame->count() == 3 && !frame->hasCamera());
    same(*frame, reference(host, playing.cell, only(groupDecals, draw::Kind::Decal)));
    double moved[3]{1, 0, 0};
    LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Position, true, moved, 3, there) == Result::Ok);
    for (auto axis = 0u; axis < 3; ++axis) LIBERAFX_CHECK(near(frame->drawMatrix()[axis * 4 + 3], there[axis] + owner[axis * 4 + 3]));
    // An instance that is not there: an error and an empty frame.
    auto gone = playing.cell;
    gone.instanceId += 1000;
    LIBERAFX_CHECK(frame->update(host, gone) != Result::Ok && frame->count() == 0);
}

void broken(const std::filesystem::path& folder)
{
    const auto package = load(folder / "project-renderer.lfxp");
    const auto json = std::string(package.rootRenderConfiguration.begin(), package.rootRenderConfiguration.end());
    const auto fails = [&](const std::string& from, const std::string& to, const char* text) {
        auto changed = json;
        const auto at = changed.find(from);
        LIBERAFX_CHECK(at != std::string::npos);
        changed.replace(at, from.size(), to);
        auto out = draw::RenderDescription{};
        auto error = draw::DescribeError{};
        LIBERAFX_CHECK(describe(changed, out, &error) != Result::Ok);
        if (error.message.find(text) == std::string::npos) std::fprintf(stderr, "expected '%s', got '%s'\n", text, error.message.c_str());
        LIBERAFX_CHECK(error.message.find(text) != std::string::npos);
    };
    const auto name = std::string("\"tests.renderers.fx/Rings\"");
    fails(name, "\"\"", ".renderer");
    fails(name, "\"tests.nodes.fx/Rings\"", ".renderer");
    fails(name, "\"tests.renderers.fx/\"", ".renderer");
    fails(name, "\"tests.renderers./Rings\"", ".renderer");
    fails(name, "\"tests.renderers.fx/" + std::string(256, 'a') + "\"", ".renderer");
    fails(name, "\"tests.renderers.fx/A\\u0000B\"", ".renderer");
    fails("\"30200000-0000-4000-8000-000000000001\"", "\"00000000-0000-0000-0000-000000000000\"", "typeId");
    fails("\"30200000-0000-4000-8000-000000000001\"", "7", "typeId");
    fails("\"id\":\"tint\"", "\"id\":\"rings\"", "two values");
    fails("\"id\":\"tint\"", "\"id\":\"" + std::string(65, 'a') + "\"", "64 bytes");
    fails("\"type\":\"int\"", "\"type\":\"matrix\"", "type must be");
    fails("\"value\":[3]", "\"value\":[]", "1 to 4 numbers");
    fails("\"value\":[3]", "\"value\":[1,2,3,4,5]", "1 to 4 numbers");
    fails("\"value\":[3]", "\"value\":[1.5]", "1 to 4 numbers");
    fails("\"value\":[3]", "\"value\":[1e10]", "1 to 4 numbers");
    fails("\"value\":[3]", "\"value\":[\"3\"]", "1 to 4 numbers");
    fails("\"type\":\"bool\",\"value\":[1]", "\"type\":\"bool\",\"value\":[2]", "1 to 4 numbers");
    fails("\"text\":\"A\"", "\"text\":\"" + std::string(1025, 'a') + "\"", "1024 bytes");
    fails("\"text\":\"A\"", "\"text\":4", "1024 bytes");
    auto many = std::string{};
    for (auto index = 0; index < 65; ++index) many += std::string(index ? "," : "") + "{\"id\":\"v" + std::to_string(index) + "\",\"type\":\"int\",\"value\":[1]}";
    fails("\"values\":[", "\"values\":[" + many + ",", "at most 64");
    const auto graph = json.find("\"renderGraph\":\"");
    LIBERAFX_CHECK(graph != std::string::npos);
    fails("\"renderGraph\":\"", "\"renderGraph\":\"AAAA", "Render Graph");
}

void tooLarge()
{
    using draw::rendererFrameFits;
    LIBERAFX_CHECK(rendererFrameFits(0, 0) && rendererFrameFits(1'000'000, 0) && rendererFrameFits(1'000'000, 19));
    LIBERAFX_CHECK(!rendererFrameFits(1'000'001, 0) && !rendererFrameFits(1'000'000, 64));
    LIBERAFX_CHECK(!rendererFrameFits(static_cast<std::size_t>(-1), 2) && !rendererFrameFits(2, static_cast<std::size_t>(-1)));
}
} // namespace

int main(int argc, char** argv)
{
    LIBERAFX_CHECK(argc == 2);
    tooLarge();
    broken(argv[1]);
    // At the world's zero in metres, and far away, turned, in centimetres and other axes.
    const double here[12]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    const double away[12]{0, -1, 0, 250000, 1, 0, 0, -4000, 0, 0, 1, 120};
    frames(argv[1], CoordinateBasis::unity(), here);
    frames(argv[1], CoordinateBasis::godot(), here);
    frames(argv[1], CoordinateBasis::unreal(), away);
    std::puts("renderer frames: ok");
    return 0;
}
