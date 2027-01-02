#include "../Package/PackageBlockText.h"
#include "liberafx/engine/Renderer/LbDrawnPlaces.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/engine/Renderer/LbCpuSpritePrepare.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"
#include "../TestThreads.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// Render Graph (#94) Core tests against compiler-produced LFRG fixtures
// (dotnet run --project Tests -- --render-graph-fixtures <folder>).
namespace {
using namespace liberafx;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}
// #144: Render Graph programs compute in binary32, so values match to float precision.
auto near(double a, double b) -> bool { return std::abs(a - b) <= 1e-6 * std::max(1.0, std::abs(b)); }
auto read(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good(), "Missing compiler-produced Render Graph fixture: " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
auto load(const std::vector<std::uint8_t>& bytes) -> std::shared_ptr<const RenderGraphProgram>
{
    auto program = std::shared_ptr<const RenderGraphProgram>{};
    const auto status = RenderGraphProgram::load(bytes.data(), bytes.size(), program);
    require(status == Result::Ok && program, "LFRG load failed: " + std::to_string(static_cast<int>(status)));
    return program;
}
void requireSlot(const RenderGraphProgram& program, const char* id, std::uint8_t width, RenderGraphSpace space)
{
    const auto index = program.find(id);
    require(index >= 0, std::string("Missing output slot ") + id);
    const auto* output = program.output(static_cast<std::size_t>(index));
    require(output->width == width && output->space == space, std::string("Wrong output slot shape ") + id);
}
void requireVector(const double* actual, std::initializer_list<double> expected, const std::string& message)
{
    auto index = 0u;
    for (const auto value : expected) {
        require(near(actual[index], value), message + " lane " + std::to_string(index) + " = " +
            std::to_string(actual[index]) + ", expected " + std::to_string(value));
        ++index;
    }
}

// Camera: Right (0,0,-1), Up (0,1,0), Forward (1,0,0), Position (5,6,7).
constexpr double view[16]{0, 0, 1, 5, 0, 1, 0, 6, -1, 0, 0, 7, 0, 0, 0, 1};
constexpr double draw[16]{1, 0, 0, 10, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
// #124 projections (mode, vertical size, aspect, near): 60 degrees perspective and a 4 m high orthographic view.
constexpr double perspective[4]{0, 1.0471975511965976, 1.5, 0.1};
constexpr double orthographic[4]{1, 4, 2, 0.5};

auto particle() -> RenderParticle
{
    auto value = RenderParticle{};
    value.position[0] = 1; value.position[1] = 2; value.position[2] = 3;
    value.velocity[0] = 4;
    value.color[0] = 0.1; value.color[1] = 0.2; value.color[2] = 0.3; value.color[3] = 0.4;
    value.size[0] = 0.5; value.size[1] = 0.25;
    value.age = 1; value.life = 4; value.id = 42;
    return value;
}

void verifyBillboard(const std::filesystem::path& folder)
{
    auto program = load(read(folder / "SpriteBillboard.lfrg"));
    require(program->outputCount() == 5 && program->stride() == 15, "Sprite contract has five packed slots.");
    requireSlot(*program, "position", 3, RenderGraphSpace::Position);
    requireSlot(*program, "right", 3, RenderGraphSpace::Direction);
    requireSlot(*program, "up", 3, RenderGraphSpace::Direction);
    requireSlot(*program, "size", 2, RenderGraphSpace::Length);
    requireSlot(*program, "color", 4, RenderGraphSpace::None);
    require(program->readsView() && program->readsParticleAttribute(RenderParticleAttribute::Position) &&
        !program->readsParticleAttribute(RenderParticleAttribute::Velocity), "Input usage is reported.");
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    require(RenderGraphEvaluator::create(program, evaluator) == Result::Ok, "Evaluator creation failed.");
    require(evaluator->setView(view, perspective) == Result::Ok && evaluator->setContext(draw, 2) == Result::Ok, "Context failed.");
    const auto particles = std::vector<RenderParticle>{particle(), particle()};
    auto out = std::vector<double>(program->stride() * particles.size());
    require(evaluator->evaluate(particles.data(), particles.size(), nullptr, 0, out.data()) == Result::Ok, "Evaluate failed.");
    for (auto index = 0u; index < particles.size(); ++index) {
        const auto* item = out.data() + index * program->stride();
        requireVector(item + 0, {11, 2, 3}, "World position uses the draw matrix");
        requireVector(item + 3, {0, 0, -1}, "Billboard right is the view X axis");
        requireVector(item + 6, {0, 1, 0}, "Billboard up is the view Y axis");
        requireVector(item + 9, {1, 0.5}, "Size includes the draw scale");
        requireVector(item + 11, {0.1, 0.2, 0.3, 0.4}, "Colour passes through");
    }

    // #124: an orthographic view gives the same camera-plane billboard (it faces along -Forward, the view's own
    // axes) and the same size: the default graph does not depend on the projection.
    auto ortho = std::vector<double>(out.size());
    require(evaluator->setView(view, orthographic) == Result::Ok &&
        evaluator->evaluate(particles.data(), particles.size(), nullptr, 0, ortho.data()) == Result::Ok, "Orthographic evaluate failed.");
    for (auto index = std::size_t{}; index < out.size(); ++index)
        require(near(ortho[index], out[index]), "Orthographic billboard lane " + std::to_string(index) + " differs.");

    // A second view re-evaluates without touching simulation state.
    constexpr double other[16]{1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1};
    require(evaluator->setView(other, perspective) == Result::Ok, "Second view failed.");
    require(evaluator->evaluate(particles.data(), 1, nullptr, 0, out.data()) == Result::Ok, "Second evaluate failed.");
    requireVector(out.data() + 3, {1, 0, 0}, "Second view right");
    requireVector(out.data() + 6, {0, 0, -1}, "Second view up");

    // Unreal host conversion: effect X->host Y, Y->Z, Z->X, centimetres.
    require(evaluator->setView(view, perspective) == Result::Ok &&
        evaluator->evaluate(particles.data(), 1, nullptr, 0, out.data()) == Result::Ok, "Re-evaluate failed.");
    require(convertRenderOutputsToHost(*program, CoordinateBasis::unreal(), out.data(), 1) == Result::Ok, "Host conversion failed.");
    requireVector(out.data() + 0, {300, 1100, 200}, "Host position");
    requireVector(out.data() + 3, {-1, 0, 0}, "Host right direction has no units");
    requireVector(out.data() + 9, {100, 50}, "Host size is in host units");
    requireVector(out.data() + 11, {0.1, 0.2, 0.3, 0.4}, "Colour is never converted");

    // #144: the particle colour input is a Color node, not a custom node input: HDR and out-of-range colours
    // (Field channels can push them past [0, 1]) pass through instead of failing with InvalidValueType.
    auto hdr = particle();
    hdr.color[0] = 4; hdr.color[1] = -0.5; hdr.color[2] = 0.3; hdr.color[3] = 1.5;
    require(evaluator->evaluate(&hdr, 1, nullptr, 0, out.data()) == Result::Ok, "HDR colour evaluate failed.");
    requireVector(out.data() + 11, {4, -0.5, 0.3, 1.5}, "HDR colour passes through");
}

void verifyRotated(const std::filesystem::path& folder)
{
    auto program = load(read(folder / "SpriteRotated90.lfrg"));
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    require(RenderGraphEvaluator::create(program, evaluator) == Result::Ok, "Evaluator creation failed.");
    require(evaluator->setView(view, perspective) == Result::Ok && evaluator->setContext(draw, 1) == Result::Ok, "Context failed.");
    const auto value = particle();
    auto out = std::vector<double>(program->stride());
    require(evaluator->evaluate(&value, 1, nullptr, 0, out.data()) == Result::Ok, "Evaluate failed.");
    requireVector(out.data() + 3, {0, 1, 0}, "Authored right = view up");
    requireVector(out.data() + 6, {0, 0, 1}, "Authored up = -view right");
}

// #127: the default sprite rolls by Rotation; Facing Velocity / Axis turn Right toward the viewer and fall back to the
// camera axes; the default model's axes are Draw Matrix x Orientation.
void verifyOrientation(const std::filesystem::path& folder)
{
    const auto evaluate = [](const char* name, const std::filesystem::path& path, const RenderParticle& value,
                              const double* projection, const double* drawMatrix) {
        auto program = load(read(path));
        auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
        require(RenderGraphEvaluator::create(program, evaluator) == Result::Ok, std::string(name) + ": evaluator creation failed.");
        require(evaluator->setView(view, projection) == Result::Ok && evaluator->setContext(drawMatrix, 1) == Result::Ok,
            std::string(name) + ": context failed.");
        auto out = std::vector<double>(program->stride());
        require(evaluator->evaluate(&value, 1, nullptr, 0, out.data()) == Result::Ok, std::string(name) + ": evaluate failed.");
        return out;
    };
    constexpr auto pi = 3.14159265358979323846;
    const auto half = std::sqrt(0.5);

    auto rolled = particle();
    rolled.rotation = pi / 2;
    auto out = evaluate("Roll", folder / "SpriteBillboard.lfrg", rolled, perspective, draw);
    requireVector(out.data() + 3, {0, 1, 0}, "Rotation 90 degrees: Right turns to the view Up");
    requireVector(out.data() + 6, {0, 0, 1}, "Rotation 90 degrees: Up turns to -view Right");

    // Velocity (4, 0, 0) at world (11, 2, 3), camera at (5, 6, 7): Up = velocity, Right = Up x (particle - camera).
    out = evaluate("Velocity", folder / "SpriteVelocityFacing.lfrg", particle(), perspective, draw);
    requireVector(out.data() + 3, {0, half, -half}, "Velocity facing Right turns toward the camera");
    requireVector(out.data() + 6, {1, 0, 0}, "Velocity facing Up follows the velocity");
    // Orthographic: the view looks along Forward (1, 0, 0), parallel to the velocity, so it falls back to the camera.
    out = evaluate("Velocity ortho", folder / "SpriteVelocityFacing.lfrg", particle(), orthographic, draw);
    requireVector(out.data() + 3, {0, 0, -1}, "Velocity along the view falls back to the camera Right");
    requireVector(out.data() + 6, {0, 1, 0}, "Velocity along the view falls back to the camera Up");
    auto still = particle();
    still.velocity[0] = 0;
    out = evaluate("Velocity zero", folder / "SpriteVelocityFacing.lfrg", still, perspective, draw);
    requireVector(out.data() + 3, {0, 0, -1}, "Zero velocity falls back to the camera Right");
    requireVector(out.data() + 6, {0, 1, 0}, "Zero velocity falls back to the camera Up");

    out = evaluate("Axis", folder / "SpriteAxisFacing.lfrg", particle(), perspective, draw);
    // World position (11, 2, 3) - camera (5, 6, 7) = (6, -4, -4); Up (0, 1, 0) x that = (-4, 0, -6).
    requireVector(out.data() + 3, {-2 / std::sqrt(13.0), 0, -3 / std::sqrt(13.0)}, "Axis facing Right turns toward the camera");
    requireVector(out.data() + 6, {0, 1, 0}, "Axis facing Up is the fixed axis");

    // 90 degrees about Z (unnormalized on purpose), Draw Matrix = scale 2: X -> 2Y, Y -> -2X, Z -> 2Z.
    constexpr double scaled[16]{2, 0, 0, 10, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1};
    auto turned = particle();
    turned.orientation[2] = 2; turned.orientation[3] = 2;
    out = evaluate("Model", folder / "ModelOrientation.lfrg", turned, perspective, scaled);
    requireVector(out.data() + 3, {0, 2, 0}, "Model X axis = Draw Matrix x Orientation");
    requireVector(out.data() + 6, {-2, 0, 0}, "Model Y axis = Draw Matrix x Orientation");
    requireVector(out.data() + 9, {0, 0, 2}, "Model Z axis = Draw Matrix x Orientation");
    out = evaluate("Model identity", folder / "ModelOrientation.lfrg", particle(), perspective, scaled);
    requireVector(out.data() + 3, {2, 0, 0}, "Identity Orientation keeps the Draw Matrix X axis");
    requireVector(out.data() + 9, {0, 0, 2}, "Identity Orientation keeps the Draw Matrix Z axis");
}

// #127 step 7: a particle ribbon evaluates its Render Graph per strip point; a Normal output twists the ribbon. Two
// particles along X with fixed up (0, 0, 1) put the sides along Y; the graph's Normal (0, 1, 0) moves them onto Z.
void verifyRibbonNormal(const std::filesystem::path& folder)
{
    using namespace liberafx::ribbon_adapter;
    auto definition = Definition{};
    definition.source[15] = 9;
    definition.particles = true;
    definition.topology = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 300, 1, 1, 0, 1};
    definition.options = {0, 0, 0, 0, 1, 0, 0, 0, 1};
    definition.inputs = {{"width", {}, {1, 0, 0, 0}, 1, 0, false}, {"tint", {}, {1, 1, 1, 1}, 4, 0, false}};
    auto live = std::vector<LiberaCpuParticleSnapshot>(2);
    for (auto index = 0u; index < live.size(); ++index) {
        live[index].id = index + 1;
        live[index].position[0] = index;
        live[index].size[0] = 1;
        live[index].color[0] = live[index].color[1] = live[index].color[2] = live[index].color[3] = 1;
    }
    const auto readLive = ReadParticles{[&](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t capacity,
        std::uint32_t& written) -> LiberaResult {
        written = static_cast<std::uint32_t>(std::min<std::size_t>(capacity, live.size() - std::min<std::size_t>(first, live.size())));
        std::copy_n(live.begin() + first, written, output);
        return LIBERA_OK;
    }};
    const auto side = [&](bool graph) {
        definition.renderGraph = graph ? load(read(folder / "RibbonNormal.lfrg")) : nullptr;
        require(validate(definition), "The particle ribbon definition is valid.");
        auto geometry = Geometry(definition);
        auto scope = HistoryScope{};
        require(geometry.update(definition, scope, Read{}, 0, cameraAt(0, 5, 5), readLive) == LIBERA_OK &&
            geometry.counts().vertices == 4, "The particle ribbon draws one segment.");
        return geometry.vertices()[0];
    };
    // #368: a ribbon whose Size is Time is as wide as the seconds its scope has run.
    definition.renderGraph = load(read(folder / "RibbonTime.lfrg"));
    auto timed = Geometry(definition);
    auto timedScope = HistoryScope{};
    for (const auto seconds : {0.5, 2.0}) {
        timed.setClock({seconds});
        require(timed.update(definition, timedScope, Read{}, seconds, cameraAt(0, 5, 5), readLive) == LIBERA_OK &&
            timed.counts().vertices == 4, "The ribbon with Time draws one segment.");
        require(std::abs(std::abs(timed.vertices()[0].y) - seconds / 2) < 1e-6, "The ribbon is as wide as its scope's seconds.");
    }
    const auto plain = side(false);
    require(std::abs(plain.z) < 1e-6 && std::abs(std::abs(plain.y) - 0.5) < 1e-6, "Without a Normal the sides follow Fixed up.");
    const auto twisted = side(true);
    require(std::abs(twisted.y) < 1e-6 && std::abs(std::abs(twisted.z) - 0.5) < 1e-6, "The Render Graph Normal twists the ribbon.");
}

// #128: Ribbon Facing on a particle ribbon (two particles along X, Fixed up (0, 0, 1): sides along Y without a graph).
// Camera at (0, 5, 5): the face turns toward it, the side at the origin is (0, -1, 1) / sqrt 2. Fixed axis (0, 0, 1)
// twisted a quarter turn around the Tangent: the Normal becomes -Y and the sides lie along Z (the Tangent reaches the graph).
void verifyRibbonFacing(const std::filesystem::path& folder)
{
    using namespace liberafx::ribbon_adapter;
    auto definition = Definition{};
    definition.source[15] = 9;
    definition.particles = true;
    definition.topology = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 300, 1, 1, 0, 1};
    definition.options = {0, 0, 0, 0, 1, 0, 0, 0, 1};
    definition.inputs = {{"width", {}, {1, 0, 0, 0}, 1, 0, false}, {"tint", {}, {1, 1, 1, 1}, 4, 0, false}};
    auto live = std::vector<LiberaCpuParticleSnapshot>(2);
    for (auto index = 0u; index < live.size(); ++index) {
        live[index].id = index + 1;
        live[index].position[0] = index;
        live[index].size[0] = 1;
        live[index].color[0] = live[index].color[1] = live[index].color[2] = live[index].color[3] = 1;
    }
    const auto readLive = ReadParticles{[&](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t capacity,
        std::uint32_t& written) -> LiberaResult {
        written = static_cast<std::uint32_t>(std::min<std::size_t>(capacity, live.size() - std::min<std::size_t>(first, live.size())));
        std::copy_n(live.begin() + first, written, output);
        return LIBERA_OK;
    }};
    const auto first = [&](const char* fixture) {
        definition.renderGraph = load(read(folder / fixture));
        require(validate(definition), "The Ribbon Facing definition is valid.");
        auto geometry = Geometry(definition);
        auto scope = HistoryScope{};
        require(geometry.update(definition, scope, Read{}, 0, cameraAt(0, 5, 5), readLive) == LIBERA_OK &&
            geometry.counts().vertices == 4, "The Ribbon Facing ribbon draws one segment.");
        return geometry.vertices()[0];
    };
    const auto camera = first("RibbonFacingCamera.lfrg");
    require(std::abs(std::abs(camera.y) - 0.5 * std::sqrt(0.5)) < 1e-5 && std::abs(std::abs(camera.z) - 0.5 * std::sqrt(0.5)) < 1e-5 &&
        camera.y * camera.z < 0, "Ribbon Facing (Camera) turns the face toward the camera.");
    const auto twisted = first("RibbonFacingTwist.lfrg");
    require(std::abs(twisted.y) < 1e-5 && std::abs(std::abs(twisted.z) - 0.5) < 1e-5,
        "Ribbon Facing Twist turns the Normal around the Tangent.");
}

// #487: a net's Render Graph runs once for each point where it can. The groups of a Point Set that rests are kept, and they are those
// of its own points: after an update that places all of them in one spot, the next one draws what a new ribbon draws.
void verifyRibbonNet(const std::filesystem::path& folder)
{
    using namespace liberafx::ribbon_adapter;
    const auto points = std::vector<LiberaRibbonPoint>{{0, 0, 0, 1, 1, 1, 1, 1}, {-0.0f, 0, 0, 1, 1, 1, 1, 1}, {0, 0, 0, 1, 1, 1, 1, 1},
        {0, 0, 0, 1, 1, 1, 1, 0.5f}, {-0.0f, 0, 0, 1, 1, 1, 1, 1}};
    auto same = PointGroups{};
    auto found = RenderParticleGroups{};
    require(same.build(points.data(), 5) && same.get(found) && found.count == 3 && found.group[0] == found.group[2] &&
        found.group[1] == found.group[4] && found.group[0] != found.group[1] && found.group[3] == 2 && found.first[2] == 3,
        "Points are the same only when all their bits are.");
    auto trail = std::vector<LiberaRibbonPoint>(2000, points[0]);
    for (auto index = 0u; index < trail.size(); ++index) trail[index].x = static_cast<float>(index);
    require(!same.build(trail.data(), 2000) && !same.get(found), "Points that do not repeat make no groups.");

    auto definition = Definition{};
    definition.source[15] = 9;
    definition.particles = definition.pointSet = true;
    definition.topology = {LIBERA_RIBBON_TOPOLOGY_SPATIAL, 0, 0, 0, 300, 1, 1, 0, 3};
    definition.topology.radius = 1.5f;
    definition.topology.maxNeighbors = 6;
    definition.options = {0, 0, 0, 0, 1, 0, 0, 0, 1};
    definition.inputs = {{"width", {}, {1, 0, 0, 0}, 1, 0, false}, {"tint", {}, {1, 1, 1, 1}, 4, 0, false}};
    definition.hasDrawRows = true;
    for (auto row = 0u; row < 4u; ++row) definition.drawRows[row][15] = static_cast<std::uint8_t>(20 + row);
    auto live = std::vector<LiberaCpuParticleSnapshot>(100);
    for (auto index = 0u; index < live.size(); ++index) {
        live[index].id = index + 1;
        live[index].position[0] = index % 10 + 0.3 * std::sin(index);
        live[index].position[1] = index / 10 + 0.3 * std::cos(index * 3.0);
        live[index].size[0] = 0.1 + 0.001 * index;
        for (auto lane = 0u; lane < 4u; ++lane) live[index].color[lane] = 1;
    }
    const auto readLive = ReadParticles{[&](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t capacity,
        std::uint32_t& written) -> LiberaResult {
        written = static_cast<std::uint32_t>(std::min<std::size_t>(capacity, live.size() - std::min<std::size_t>(first, live.size())));
        std::copy_n(live.begin() + first, written, output);
        return LIBERA_OK;
    }};
    auto scale = 0.0;
    const auto readRows = Read{[&](const Id& id, double* output, std::uint8_t& width) -> LiberaResult {
        for (auto lane = 0u; lane < 4u; ++lane) output[lane] = lane + 20u == id[15] ? (lane < 3 ? scale : 1) : 0;
        width = 4;
        return LIBERA_OK;
    }};
    definition.renderGraph = load(read(folder / "RibbonFacingCamera.lfrg"));
    require(validate(definition), "The net's definition is valid.");
    auto rests = Geometry(definition), fresh = Geometry(definition);
    auto one = HistoryScope{}, two = HistoryScope{};
    require(rests.update(definition, one, readRows, 0, cameraAt(0, 5, 5), readLive) == LIBERA_OK, "All points in one spot.");
    scale = 1;
    require(rests.update(definition, one, readRows, 0.1, cameraAt(0, 5, 5), readLive) == LIBERA_OK &&
        fresh.update(definition, two, readRows, 0.1, cameraAt(0, 5, 5), readLive) == LIBERA_OK, "The net is placed.");
    const auto counts = fresh.counts();
    require(counts.vertices > 500 && rests.counts().vertices == counts.vertices &&
        std::memcmp(rests.vertices().data(), fresh.vertices().data(), counts.vertices * sizeof(LiberaSpriteVertex)) == 0,
        "A net that rested draws what a new one draws.");
}

// #127: a CPU stage that writes Rotation and Orientation stores them in compiler-assigned channels, and the render
// read hands them to the Render Graph as they were written (the evaluator normalizes Orientation).
void verifyCpuRenderAttributes(const std::filesystem::path& folder)
{
    const auto bytes = read(folder / "CpuRenderAttributes.lfxp");
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok && package.cpuPrograms.size() > 24,
        "CpuRenderAttributes package load failed.");
    std::uint8_t system[16]{};
    std::copy_n(package.cpuPrograms.data() + 8, 16, system);
    auto host = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(std::move(package), {}, host) == Result::Ok, "Host creation failed.");
    for (auto frame = 0; frame <= 10; ++frame)
        require(host->advance(frame * 0.1, frame == 0 ? 0 : 0.1) == Result::Ok, "Advance failed.");
    RenderParticle particles[16]{};
    auto written = std::size_t{};
    require(host->cpuParticleReadRender(SpawnableScope{}, system, 0, particles, 16, written) == Result::Ok && written > 0,
        "The CPU particles have no render particles.");
    for (auto index = std::size_t{}; index < written; ++index) {
        require(near(particles[index].rotation, 0.5), "Render Particle Rotation is the written channel.");
        requireVector(particles[index].orientation, {0, 0, 1, 1}, "Render Particle Orientation is the written channel");
    }
    // #573: the places say which particle each of them is, and a particle keeps its slot while it lives.
    CpuParticlePlace places[16]{}, later[16]{};
    auto count = std::size_t{};
    require(host->cpuParticlePlaces({}, system, 0, 16, places, count) == Result::Ok && count == written, "The places are read.");
    for (auto index = std::size_t{}; index < count; ++index)
        require(places[index].mark == static_cast<std::uint32_t>(particles[index].id), "A place has the mark of its particle.");
    require(host->cpuParticlePlaces({}, system, 1, 16, later, written) == Result::Ok && written == count - 1 &&
        (written == 0 || (later[0].slot == places[1].slot && later[0].mark == places[1].mark)), "The places are read from a particle on.");
    require(host->advance(1.1, 0.1) == Result::Ok && host->cpuParticlePlaces({}, system, 0, 16, later, written) == Result::Ok, "Advance failed.");
    for (auto index = std::size_t{}; index < count; ++index)
        for (auto other = std::size_t{}; other < written; ++other)
            require(later[other].mark != places[index].mark || later[other].slot == places[index].slot, "A living particle changed its slot.");
    require(host->cpuParticlePlaces({}, system, 0, 16, nullptr, written) == Result::InvalidArgument && written == 0, "No array: refused.");
}

// #394: many draws prepared at once give, for any number of threads, the bits of one draw read and packed by hand.
struct PreparedData final {
    std::vector<std::uint32_t> particles;
    std::vector<LiberaParticleMaterialValues> materials;
    std::vector<float> extras;
};

void verifyCpuSpritePrepare(const std::filesystem::path& folder)
{
    const auto bytes = read(folder / "CpuRenderAttributes.lfxp");
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok, "CpuRenderAttributes package load failed.");
    std::uint8_t system[16]{};
    std::copy_n(package.cpuPrograms.data() + 8, 16, system);
    auto host = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(std::move(package), {}, host) == Result::Ok, "Host creation failed.");
    for (auto frame = 0; frame <= 10; ++frame)
        require(host->advance(frame * 0.1, frame == 0 ? 0 : 0.1) == Result::Ok, "Advance failed.");
    auto live = std::size_t{};
    require(host->cpuParticleCount({}, system, live) == Result::Ok && live > 1, "The effect has too few particles.");
    using Source = draw::CpuSpriteGpuInput::Source;
    auto program = draw::CpuSpriteGpuProgram{};
    program.particleLayout = gpu::gpuUploadLayout(gpu::kLbGpuUploadReads) + 2;
    program.inputs = {{Source::Seed, 0, 20, 1}, {Source::Orientation, 0, 16, 4}};
    program.sizeSource = draw::CpuSpriteGpuProgram::SizeSource::Particle;
    const double rows[12]{2, 0, 0, 10, 0, 2, 0, 0, 0, 0, 2, 0};
    std::uint32_t slots[18]{};
    for (auto slot = 0u; slot < 18u; ++slot) slots[slot] = slot;
    // Draws with all particles, one, none, and materials with extra slots; enough of them for several jobs.
    constexpr auto kDraws = std::size_t{400};
    const auto build = [&](std::vector<PreparedData>& data) {
        auto draws = std::vector<CpuSpritePrepareDraw>(kDraws);
        data.assign(kDraws, {});
        for (auto index = std::size_t{}; index < kDraws; ++index) {
            auto& draw = draws[index];
            auto& target = data[index];
            draw.host = host.get();
            std::copy_n(system, 16, draw.systemId);
            draw.program = &program;
            draw.count = index % 7 == 3 ? 0u : index % 7 == 5 ? 1u : static_cast<std::uint32_t>(live);
            draw.bounds = index % 2 == 0;
            draw.reaches = draw.bounds;
            std::copy_n(rows, 12, draw.rows);
            draw.lengthScale = 2;
            draw.localTime = static_cast<float>(index);
            target.particles.assign(draw.count * gpu::gpuParticleWords(program.particleLayout), 1);
            draw.particles = target.particles.data();
            if (index % 3 == 0 && draw.count > 0) {
                target.materials.resize(draw.count);
                target.extras.assign(draw.count * 2, -1.0f);
                draw.materials = target.materials.data();
                draw.extras = target.extras.data();
                draw.materialSlots = slots;
                draw.materialSlotCount = 18;
            }
        }
        return draws;
    };
    const auto same = [](const auto& left, const auto& right) {
        return left.size() == right.size() && (left.empty() || std::memcmp(left.data(), right.data(), left.size() * sizeof(left[0])) == 0);
    };
    auto expected = std::vector<PreparedData>{};
    const auto reference = build(expected);
    auto boxes = std::vector<CpuSpriteGpuBox>(kDraws);
    auto particles = std::vector<RenderParticle>(live);
    for (auto index = std::size_t{}; index < kDraws; ++index) { // by hand
        const auto& draw = reference[index];
        auto& target = expected[index];
        if (draw.count == 0) continue;
        auto written = std::size_t{};
        require(host->cpuParticleReadRender({}, system, 0, particles.data(), draw.count, written) == Result::Ok && written == draw.count,
            "Particle read failed.");
        if (draw.materials) {
            require(host->cpuParticleReadMaterial({}, system, 0, target.materials.data(), draw.count, written, slots) == Result::Ok &&
                host->cpuParticleReadMaterialCustom({}, system, 0, slots + 16, 2, target.extras.data(), draw.count, written) == Result::Ok,
                "Material read failed.");
            for (auto& value : target.materials) {
                require(value.standard[3] == static_cast<float>(particles[static_cast<std::size_t>(&value - target.materials.data())].random),
                    "A material reads another random value than the Render Graph (#562).");
                value.color[0] = draw.localTime;
                value.color[1] = value.color[2] = value.color[3] = 1;
            }
        }
        require(packCpuSpriteGpuParticles(program, particles.data(), draw.count, nullptr, 0, target.particles.data()) == Result::Ok, "Packing failed.");
        if (draw.bounds) boxes[index] = cpuSpriteGpuPositionBox(particles.data(), draw.count, rows);
    }
    auto two = test_threads::TestWorkerThreads{1};
    auto eight = test_threads::TestWorkerThreads{7};
    auto preparer = CpuSpritePreparer{};
    for (const auto& threads : {Threads{}, two.threads(), eight.threads()}) {
        auto data = std::vector<PreparedData>{};
        auto draws = build(data);
        preparer.prepare(threads, draws.data(), draws.size());
        require(threads.parallel() ? preparer.jobs() > 1 && preparer.jobs() <= 4 * threads.lanes : preparer.jobs() <= 4,
            "The draws are not cut into a few jobs: " + std::to_string(preparer.jobs()));
        for (auto index = std::size_t{}; index < kDraws; ++index) {
            const auto& draw = draws[index];
            require(draw.result == Result::Ok, "A draw was not prepared.");
            require(same(data[index].particles, expected[index].particles) &&
                same(data[index].materials, expected[index].materials) && same(data[index].extras, expected[index].extras),
                "The prepared data differ from one draw's, draw " + std::to_string(index));
            const auto& box = boxes[index];
            require(draw.positions.valid == box.valid && std::equal(box.min, box.min + 3, draw.positions.min) &&
                std::equal(box.max, box.max + 3, draw.positions.max), "The prepared box differs.");
            require((draw.reach >= 0) == (draw.reaches && draw.count > 0), "The reach is known where it was asked for.");
        }
    }
    // One draw is one job. A wrong draw fails alone; an instance that ended is one.
    auto data = std::vector<PreparedData>{};
    auto draws = build(data);
    preparer.prepare(eight.threads(), draws.data(), 1);
    require(preparer.jobs() == 1 && draws[0].result == Result::Ok, "One small draw is one job.");
    draws[0].scope.kind = SpawnableScopeKind::Instance;
    draws[0].scope.containerId[0] = 1;
    draws[0].scope.instanceId = 99;
    draws[1].particles = nullptr;
    draws[2].count += 1; // more than live now
    preparer.prepare(eight.threads(), draws.data(), draws.size());
    require(draws[0].result == Result::InvalidHandle && draws[1].result == Result::InvalidArgument && draws[2].result != Result::Ok &&
        draws[4].result == Result::Ok, "A draw that cannot be read fails, and only that one.");
    preparer.prepare(eight.threads(), draws.data(), 0);
    require(preparer.jobs() == 0, "No draws: no jobs.");
}

auto base64(const std::vector<std::uint8_t>& bytes) -> std::string
{
    static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    auto out = std::string{};
    for (auto index = std::size_t{}; index < bytes.size(); index += 3) {
        const auto left = bytes.size() - index;
        const auto bits = std::uint32_t{bytes[index]} << 16 | (left > 1 ? std::uint32_t{bytes[index + 1]} << 8 : 0u) |
            (left > 2 ? std::uint32_t{bytes[index + 2]} : 0u);
        out += alphabet[bits >> 18 & 63];
        out += alphabet[bits >> 12 & 63];
        out += left > 1 ? alphabet[bits >> 6 & 63] : '=';
        out += left > 2 ? alphabet[bits & 63] : '=';
    }
    return out;
}

// #394: the load refuses a packet that reads Seed, Alive or a Custom value from an uploaded CPU particle, which has none.
void verifyCpuParticleReads(const std::vector<std::uint8_t>& configuration, const gpu_payload::RenderProgram& program)
{
    const auto text = blocks::test::drawText(configuration);
    const auto original = base64(program.packet);
    const auto at = text.find(original);
    require(at != std::string::npos, "The configuration holds the packet.");
    auto instruction = std::size_t{64}; // an attribute read, op 1; its slot is the word at 24
    while (instruction < program.packet.size() && (program.packet[instruction] != 1 || program.packet[instruction + 1] != 0)) instruction += 32;
    require(instruction < 64 + std::size_t{32} * program.instructions, "The packet reads an attribute.");
    for (auto slot = 0u; slot < 12u; ++slot) {
        auto packet = program.packet;
        packet[instruction + 24] = static_cast<std::uint8_t>(slot);
        auto changed = text;
        changed.replace(at, original.size(), base64(packet));
        const auto altered = blocks::test::drawBlock(changed);
        auto description = draw::RenderDescription{};
        const auto held = (gpu::kLbGpuUploadReads >> slot & 1u) != 0;
        require((draw::describeRender(altered.data(), altered.size(), description) == Result::Ok) == held,
            "A CPU sprite's packet reads only what an uploaded particle has: slot " + std::to_string(slot));
    }
}

// #151 2b: a compiled CPU sprite carries its Render Graph as a GPU Render-stage packet too (the GPU sprite path).
void verifyCpuSpriteGpuProgram(const std::filesystem::path& folder)
{
    const auto bytes = read(folder / "CpuSpriteRenderGraph.lfxp");
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok, "CpuSpriteRenderGraph package load failed.");
    auto configurations = std::vector<const std::vector<std::uint8_t>*>{&package.rootRenderConfiguration};
    for (const auto& item : package.templates) configurations.push_back(&item.renderConfiguration);
    auto sprites = 0;
    for (const auto* configuration : configurations) {
        if (configuration->empty()) continue;
        auto description = draw::RenderDescription{};
        require(draw::describeRender(configuration->data(), configuration->size(), description) == Result::Ok,
            "CpuSpriteRenderGraph render configuration is valid.");
        for (const auto& item : description.draws) {
            if (item.kind != draw::Kind::Sprite) continue;
            ++sprites;
            require(item.gpuRenderGraph && item.gpuRenderGraph->program && item.gpuRenderFallback.empty(),
                "A CPU sprite carries its GPU Render Graph: " + item.gpuRenderFallback);
            const auto& program = *item.gpuRenderGraph->program;
            require(!program.packet.empty() && program.stride == 15 && program.instructions > 0,
                "The CPU sprite's GPU packet has the sprite output row.");
            for (auto slot = 0u; slot < 5; ++slot)
                require(program.slots[slot] == item.renderSlots[slot], "GPU and CPU sprite slots match.");
            require(item.gpuRenderGraph->positionSource != draw::CpuSpriteGpuProgram::PositionSource::None ||
                    !item.gpuRenderGraph->boundsFallback.empty(), "A CPU sprite without CPU bounds says why.");
            require((program.reads & ~gpu::kLbGpuUploadReads) == 0 && (program.reads & 1u << gpu::kLbGpuParticlePositionSlot) != 0,
                "The packet's reads are known.");
            if (sprites == 1) verifyCpuParticleReads(*configuration, program);
        }
    }
    require(sprites > 0, "CpuSpriteRenderGraph has a CPU sprite.");
}

// #151 fix 2b: the GPU particle words carry the values the CPU evaluator reads.
void verifyCpuSpriteGpuPacking()
{
    using Source = draw::CpuSpriteGpuInput::Source;
    auto program = draw::CpuSpriteGpuProgram{};
    program.particleLayout = gpu::gpuUploadLayout(gpu::kLbGpuUploadReads) + 2;
    program.inputs = {{Source::Seed, 0, 20, 1}, {Source::Id, 0, 21, 1}, {Source::NormalizedAge, 0, 22, 1},
        {Source::Orientation, 0, 16, 4}, {Source::Custom, 1, 23, 1}};
    auto particles = std::vector<RenderParticle>(2);
    particles[0].position[0] = 1.5;
    particles[0].velocity[2] = -2;
    particles[0].size[0] = 3;
    particles[0].size[1] = 4;
    particles[0].age = 1;
    particles[0].life = 4;
    particles[0].id = 77;
    particles[0].random = 0.75;
    particles[0].rotation = 0.25;
    particles[0].orientation[0] = 2; // not unit: normalized
    particles[0].orientation[3] = 0;
    particles[1].age = 3; // life 0: normalized age 0; zero orientation reads identity
    particles[1].orientation[3] = 0;
    particles[1].id = 5;
    const double custom[]{10, 11, 20, 21};
    auto words = std::vector<std::uint32_t>(2 * gpu::gpuParticleWords(program.particleLayout));
    const auto named = [&](std::size_t index, std::size_t word) {
        auto value = 0.0f;
        std::memcpy(&value, &words[index * gpu::gpuParticleWords(program.particleLayout) + word], sizeof value);
        return value;
    };
    require(packCpuSpriteGpuParticles(program, particles.data(), 2, custom, 2, words.data()) == Result::Ok,
        "CPU sprite GPU packing failed.");
    const auto bitsOf = [](float value) {
        auto bits = std::uint32_t{};
        std::memcpy(&bits, &value, sizeof(bits));
        return bits;
    };
    const auto packed = gpu::readGpuParticle(words.data(), 0, program.particleLayout);
    require(packed.position[0] == 1.5f && packed.velocity[2] == -2.0f && packed.age == 1.0f && packed.lifetime == 4.0f && packed.size[0] == 3.0f &&
        packed.size[1] == 4.0f && packed.rotation == 0.25f && packed.alive && packed.seed == bitsOf(0.75f), "GPU particle words hold the CPU particle.");
    require(named(0, 20) == 0.75f && named(0, 21) == 77.0f && named(0, 22) == 0.25f &&
        named(0, 16) == 1.0f && named(0, 19) == 0.0f && named(0, 23) == 11.0f, "The inputs hold the CPU values.");
    require(named(1, 22) == 0.0f && named(1, 19) == 1.0f && named(1, 23) == 21.0f, "Life 0 and zero orientation read as on the CPU.");
    program.inputs.clear();
    // #394: a packet that does not read a row does not get it; the shader reads the default.
    for (const auto reads : {0u, 1u << gpu::kLbGpuParticleVelocitySlot, 1u << gpu::kLbGpuParticleRotationSlot, 1u << gpu::kLbGpuParticleColorSlot,
             gpu::kLbGpuUploadReads}) {
        const auto velocity = (reads & (1u << gpu::kLbGpuParticleVelocitySlot | 1u << gpu::kLbGpuParticleRotationSlot)) != 0;
        const auto color = (reads & 1u << gpu::kLbGpuParticleColorSlot) != 0;
        program.particleLayout = gpu::gpuUploadLayout(reads);
        const auto each = gpu::gpuParticleWords(program.particleLayout);
        require(gpu::gpuUploadLayoutKnown(program.particleLayout) && each == 8u + (velocity ? 4u : 0u) + (color ? 4u : 0u), "The rows follow the reads.");
        particles[1].color[1] = 0.5;
        particles[1].velocity[0] = 7;
        words.assign(2 * each + 1, 0xDEADBEEFu);
        require(packCpuSpriteGpuParticles(program, particles.data(), 2, custom, 2, words.data()) == Result::Ok &&
            words.back() == 0xDEADBEEFu, "Packing stays in its rows.");
        const auto second = gpu::readGpuParticle(words.data(), 1, program.particleLayout);
        require(second.age == 3.0f && second.lifetime == 0.0f && second.velocity[0] == (velocity ? 7.0f : 0.0f) &&
            second.color[1] == (color ? 0.5f : 1.0f) && second.color[3] == 1.0f && second.alive, "A row that is absent reads its default.");
    }
    program.particleLayout = gpu::gpuUploadLayout(0) + gpu::kLbGpuMaxParticleRows;
    require(packCpuSpriteGpuParticles(program, particles.data(), 2, custom, 2, words.data()) == Result::InvalidArgument,
        "A layout that does not exist is refused.");
    program.particleLayout = gpu::gpuUploadLayout(0) + 1;
    program.inputs = {{Source::Custom, 1, 8, 1}};
    require(packCpuSpriteGpuParticles(program, particles.data(), 2, custom, 2, words.data()) == Result::Ok && named(0, 8) == 11.0f && named(0, 9) == 0.0f,
        "A free lane of a named row is 0.");
    for (const auto word : {7u, 12u}) {
        program.inputs = {{Source::Custom, 1, word, 1}};
        require(packCpuSpriteGpuParticles(program, particles.data(), 2, custom, 2, words.data()) == Result::InvalidArgument, "An input outside the named rows is rejected.");
    }
    program.inputs = {{Source::Custom, 2, 8, 1}};
    require(packCpuSpriteGpuParticles(program, particles.data(), 2, custom, 2, words.data()) ==
        Result::InvalidArgument, "A custom slot past the evaluator's is rejected.");
}

// #151 fix 2b bounds: the CPU positions through the instance rows, and how far the drawn instances reach past them.
void verifyCpuSpriteGpuBounds()
{
    auto particles = std::vector<RenderParticle>(3);
    particles[0].position[0] = 1;
    particles[1].position[1] = 2;
    particles[2].position[0] = std::numeric_limits<double>::quiet_NaN(); // skipped
    // Rows: scale 2, then x += 10.
    const double rows[12]{2, 0, 0, 10, 0, 2, 0, 0, 0, 0, 2, 0};
    const auto box = cpuSpriteGpuPositionBox(particles.data(), particles.size(), rows);
    require(box.valid && box.min[0] == 10 && box.max[0] == 12 && box.min[1] == 0 && box.max[1] == 4 && box.min[2] == 0 &&
        box.max[2] == 0, "The CPU position box goes through the instance rows and skips non-finite positions.");
    require(!cpuSpriteGpuPositionBox(particles.data(), 0, rows).valid, "No particles: no position box.");
    // Two instances on the box corners: a unit quad (+-0.5 in X and Y) scaled 3 along X, and a hidden one.
    float instances[32]{};
    const float placed[16]{3, 0, 0, 12, 0, 1, 0, 4, 0, 0, 1, 0, 1, 1, 1, 1};
    std::copy(placed, placed + 16, instances);
    const double centre[3]{0, 0, 0};
    const double extent[3]{0.5, 0.5, 0};
    const auto reach = cpuSpriteGpuReach(instances, 2, centre, extent, box);
    require(std::abs(reach - 1.5) < 1e-9, "The reach is how far the drawn quad passes the position box (1.5 along X).");
    require(cpuSpriteGpuReach(instances + 16, 1, centre, extent, box) < 0, "Hidden instances reach nothing.");
    auto tracker = CpuSpriteGpuReachTracker{};
    require(!tracker.known(), "No reach is known before a download.");
    tracker.add(2);
    tracker.add(1);
    require(tracker.known() && tracker.margin() == 2.5, "The margin is the larger of the last two reaches, grown by 25 %.");
    tracker.add(1);
    tracker.add(-1); // nothing drawn: kept
    require(tracker.margin() == 1.25, "Older reaches drop out; an empty download keeps the margin.");
    auto estimated = CpuSpriteGpuReachTracker{};
    estimated.estimate(2);
    require(estimated.known() && !estimated.measured() && estimated.margin() == 2.5, "A CPU estimate stands in before a download.");
    estimated.add(1);
    require(estimated.margin() == 1.25, "A measured reach replaces the estimate.");
    particles[0].size[0] = 3;
    particles[0].size[1] = 4;
    auto program = draw::CpuSpriteGpuProgram{};
    require(cpuSpriteGpuSizeReach(program, particles.data(), 2, 1, 1) < 0, "An unknown Size has no CPU reach.");
    program.sizeSource = draw::CpuSpriteGpuProgram::SizeSource::Particle;
    require(std::abs(cpuSpriteGpuSizeReach(program, particles.data(), 2, -2, 100) - 0.5 * 5 * 2 * 100) < 1e-9,
        "The CPU size reach is half the largest diagonal times |Draw scale| times the length scale.");
    program.sizeSource = draw::CpuSpriteGpuProgram::SizeSource::Constant;
    program.sizeConstant[0] = 6;
    program.sizeConstant[1] = 8;
    require(std::abs(cpuSpriteGpuSizeReach(program, particles.data(), 2, -2, 100) - 0.5 * 10 * 100) < 1e-9,
        "A constant Size's reach ignores the Draw scale and the particles.");
}

// #109: size = Scalability(0.5, 1, 2, 4, 8). Without a snapshot (or when the tier is not Known) the graph reads High.
void verifyScalability(const std::filesystem::path& folder)
{
    auto program = load(read(folder / "SpriteScalability.lfrg"));
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    require(RenderGraphEvaluator::create(program, evaluator) == Result::Ok, "Evaluator creation failed.");
    const auto size = program->output(static_cast<std::size_t>(program->find("size")))->offset;
    const auto value = particle();
    auto out = std::vector<double>(program->stride());
    auto evaluated = [&] {
        require(evaluator->evaluate(&value, 1, nullptr, 0, out.data()) == Result::Ok, "Evaluate failed.");
        return out[size];
    };
    constexpr double expected[5]{0.5, 1, 2, 4, 8};
    require(near(evaluated(), 2), "No quality snapshot reads High.");
    auto quality = HostQualitySnapshot{};
    quality.availability = HostQualityAvailability::Known;
    for (auto tier = 0u; tier < 5; ++tier) {
        quality.tier = static_cast<HostQualityTier>(tier);
        quality.frameSerial = tier;
        require(evaluator->setQuality(quality) == Result::Ok, "setQuality failed.");
        require(near(evaluated(), expected[tier]), "Scalability follows tier " + std::to_string(tier));
        require(near(out[size + 1], expected[tier]), "Both size lanes follow the tier");
    }
    quality.availability = HostQualityAvailability::Unknown;
    require(evaluator->setQuality(quality) == Result::Ok && near(evaluated(), 2), "An unknown tier reads High.");
    quality.availability = static_cast<HostQualityAvailability>(9);
    require(evaluator->setQuality(quality) != Result::Ok, "An invalid snapshot is rejected.");
}

// #124: color = Render View Projection. The graph reads the projection the engine set, the default before any view,
// and rejects an invalid one.
void verifyProjection(const std::filesystem::path& folder)
{
    auto program = load(read(folder / "SpriteProjection.lfrg"));
    require(program->readsView(), "A graph reading only the projection reads the view.");
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    require(RenderGraphEvaluator::create(program, evaluator) == Result::Ok, "Evaluator creation failed.");
    const auto color = program->output(static_cast<std::size_t>(program->find("color")))->offset;
    const auto value = particle();
    auto out = std::vector<double>(program->stride());
    const auto evaluated = [&] {
        require(evaluator->evaluate(&value, 1, nullptr, 0, out.data()) == Result::Ok, "Evaluate failed.");
        return out.data() + color;
    };
    requireVector(evaluated(), {kLbDefaultRenderProjection[0], kLbDefaultRenderProjection[1], kLbDefaultRenderProjection[2],
        kLbDefaultRenderProjection[3]}, "Default projection before a view");
    require(evaluator->setView(view, perspective) == Result::Ok, "Perspective view failed.");
    requireVector(evaluated(), {perspective[0], perspective[1], perspective[2], perspective[3]}, "Perspective projection");
    require(evaluator->setView(view, orthographic) == Result::Ok, "Orthographic view failed.");
    requireVector(evaluated(), {orthographic[0], orthographic[1], orthographic[2], orthographic[3]}, "Orthographic projection");
    constexpr double badMode[4]{2, 1, 1, 0.1}, badFov[4]{0, 3.2, 1, 0.1}, badHeight[4]{1, 0, 1, 0.1},
        badAspect[4]{0, 1, 0, 0.1}, badNear[4]{1, 1, 1, -1}, nanProjection[4]{0, NAN, 1, 0.1};
    for (const auto* bad : {badMode, badFov, badHeight, badAspect, badNear})
        require(evaluator->setView(view, bad) == Result::InvalidArgument, "An invalid projection is rejected.");
    require(evaluator->setView(view, nanProjection) == Result::NonFinite, "A non-finite projection is rejected.");
    requireVector(evaluated(), {orthographic[0], orthographic[1], orthographic[2], orthographic[3]},
        "A rejected view leaves the last projection");
}

// #368: Size = (Time, an F-Curve without a Time wire, which samples the same time (#389): 0.25 at 0 s to 1 at 1 s). Blocks and one particle at a time
// give the time the engine set, 0 before; another graph does not ask for it.
void verifyTime(const std::filesystem::path& folder)
{
    require(!load(read(folder / "SpriteBillboard.lfrg"))->readsTime(), "The default sprite graph does not read Time.");
    const auto program = load(read(folder / "SpriteTime.lfrg"));
    require(program->readsTime(), "A graph with a Time node reads the time.");
    const auto size = program->output(static_cast<std::size_t>(program->find("size")))->offset;
    const auto particles = std::vector<RenderParticle>(40, particle());
    for (const auto batching : {true, false}) {
        auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
        require(RenderGraphEvaluator::create(program, evaluator) == Result::Ok, "Evaluator creation failed.");
        evaluator->setBatching(batching);
        require(batching == (evaluator->batchFallback() == RenderGraphBatchFallback::None), "A graph with Time runs in blocks.");
        const auto check = [&](double seconds) {
            auto out = std::vector<double>(program->stride() * particles.size());
            require(evaluator->evaluate(particles.data(), particles.size(), nullptr, 0, out.data()) == Result::Ok, "Evaluate failed.");
            for (auto index = std::size_t{}; index < particles.size(); ++index)
                requireVector(out.data() + index * program->stride() + size, {seconds, 0.25 + 0.75 * std::min(seconds, 1.0)}, "Size = (Time, the curve at that time)");
        };
        check(0);
        for (const auto seconds : {1.5, 0.25, 100.0}) {
            require(evaluator->setClock({seconds}) == Result::Ok, "setClock failed.");
            check(seconds);
        }
        require(evaluator->setClock({NAN}) == Result::NonFinite && evaluator->setClock({1e300}) == Result::NonFinite && evaluator->setClock({1, NAN}) == Result::NonFinite, "A time that is no float is rejected.");
        check(100);
    }
}

// #562: Color = (Effect Age, its real output, the real output of Instance Age, Delta Time), Size = (Instance Normalized Age, Instance Age).
void verifyClock(const std::filesystem::path& folder)
{
    const auto program = load(read(folder / "SpriteClock.lfrg"));
    require(program->readsTime(), "A graph with an age asks for the clocks.");
    const auto size = program->output(static_cast<std::size_t>(program->find("size")))->offset;
    const auto color = program->output(static_cast<std::size_t>(program->find("color")))->offset;
    const auto particles = std::vector<RenderParticle>(40, particle());
    for (const auto batching : {true, false}) {
        auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
        require(RenderGraphEvaluator::create(program, evaluator) == Result::Ok, "Evaluator creation failed.");
        evaluator->setBatching(batching);
        require(batching == (evaluator->batchFallback() == RenderGraphBatchFallback::None), "A graph with ages runs in blocks.");
        for (const auto& clock : {ScopeClock{}, ScopeClock{1.5, 2, 4, 3, 0.25, 0.75}}) {
            require(evaluator->setClock(clock) == Result::Ok, "setClock failed.");
            auto out = std::vector<double>(program->stride() * particles.size());
            require(evaluator->evaluate(particles.data(), particles.size(), nullptr, 0, out.data()) == Result::Ok, "Evaluate failed.");
            for (auto index = std::size_t{}; index < particles.size(); ++index) {
                requireVector(out.data() + index * program->stride() + color, {clock.effectAge, clock.realEffectAge, clock.realAge, clock.frameDelta}, "Color = the clocks");
                requireVector(out.data() + index * program->stride() + size, {clock.normalizedAge, clock.age}, "Size = the ages of the scope");
            }
        }
    }
}

void verifyHostProjection()
{
    // Unreal (centimetres): a 500 cm high orthographic view with a 10 cm near is 5 m and 0.1 m in effect space;
    // a field of view and the aspect are unchanged.
    constexpr double hostOrtho[4]{1, 500, 1.7, 10};
    double effect[4]{};
    require(renderProjectionFromHost(CoordinateBasis::unreal(), hostOrtho, effect) == Result::Ok, "Projection conversion failed.");
    requireVector(effect, {1, 5, 1.7, 0.1}, "Orthographic height and near in metres");
    constexpr double hostPerspective[4]{0, 1.2, 1.7, 10};
    require(renderProjectionFromHost(CoordinateBasis::unreal(), hostPerspective, effect) == Result::Ok, "Perspective conversion failed.");
    requireVector(effect, {0, 1.2, 1.7, 0.1}, "Field of view unchanged, near in metres");
    constexpr double invalid[4]{0, 0, 1.7, 10};
    require(renderProjectionFromHost(CoordinateBasis::unreal(), invalid, effect) == Result::InvalidArgument, "Invalid host projection.");
}

void verifyHostView()
{
    // Unreal camera at (100,200,300) cm looking down +X: Right +Y, Up +Z, Forward +X (columns Right, Up, Forward, Position).
    constexpr double host[16]{0, 0, 1, 100, 1, 0, 0, 200, 0, 1, 0, 300, 0, 0, 0, 1};
    double effect[16]{};
    require(renderViewFromHost(CoordinateBasis::unreal(), host, effect) == Result::Ok, "View conversion failed.");
    requireVector(effect + 0, {1, 0, 0, 2}, "Row 0: Right.x Up.x Forward.x Position.x");
    requireVector(effect + 4, {0, 1, 0, 3}, "Row 1");
    requireVector(effect + 8, {0, 0, 1, 1}, "Row 2");

    // #126: effect axes (1,2,3) on Unreal (effect = host axes, cm): Right, Up and Forward stay the camera's own
    // directions instead of being permuted by the basis.
    const auto axes = CoordinateBasis{{1, 2, 3}, 100};
    require(renderViewFromHost(axes, host, effect) == Result::Ok, "View conversion with effect axes (1,2,3) failed.");
    requireVector(effect + 0, {0, 0, 1, 1}, "Axes (1,2,3) row 0: Right.x Up.x Forward.x Position.x");
    requireVector(effect + 4, {1, 0, 0, 2}, "Axes (1,2,3) row 1");
    requireVector(effect + 8, {0, 1, 0, 3}, "Axes (1,2,3) row 2");

    // Godot: a camera looking down -z passes Forward = -z.
    constexpr double godotHost[16]{1, 0, 0, 1, 0, 1, 0, 2, 0, 0, -1, 3, 0, 0, 0, 1};
    require(renderViewFromHost(CoordinateBasis::godot(), godotHost, effect) == Result::Ok, "Godot view conversion failed.");
    requireVector(effect + 0, {1, 0, 0, 1}, "Godot row 0");
    requireVector(effect + 4, {0, 1, 0, 2}, "Godot row 1");
    requireVector(effect + 8, {0, 0, 1, -3}, "Godot row 2: forward -z is effect +z");
}

void verifyRejects(const std::filesystem::path& folder)
{
    const auto bytes = read(folder / "SpriteBillboard.lfrg");
    auto program = std::shared_ptr<const RenderGraphProgram>{};
    auto truncated = bytes;
    truncated.pop_back();
    require(RenderGraphProgram::load(truncated.data(), truncated.size(), program) != Result::Ok && !program, "Truncated LFRG rejected.");
    auto magic = bytes;
    magic[0] ^= 0xff;
    require(RenderGraphProgram::load(magic.data(), magic.size(), program) == Result::InvalidBinary, "Bad magic rejected.");
    auto version = bytes;
    version[4] = 99;
    require(RenderGraphProgram::load(version.data(), version.size(), program) == Result::UnsupportedBinary, "Future version rejected.");
    auto trailing = bytes;
    trailing.push_back(0);
    require(RenderGraphProgram::load(trailing.data(), trailing.size(), program) != Result::Ok, "Trailing bytes rejected.");
    auto loaded = load(bytes);
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    require(RenderGraphEvaluator::create(loaded, evaluator) == Result::Ok, "Evaluator creation failed.");
    constexpr double nan[16]{NAN};
    require(evaluator->setView(nan, perspective) == Result::NonFinite, "Non-finite view rejected.");
}
// #395: size.x = Smoothstep(Age, 0, 1 + 1e36 * Life). The edges of particle 40 are too far apart: its size is 0, in blocks
// and one at a time, and every other particle has its outputs (#581).
void verifyFarEdges(const std::filesystem::path& folder)
{
    const auto program = load(read(folder / "SpriteFarEdges.lfrg"));
    auto particles = std::vector<RenderParticle>(77, particle());
    std::vector<double> outputs[2];
    for (const auto batching : {true, false}) {
        auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
        require(RenderGraphEvaluator::create(program, evaluator) == Result::Ok, "Evaluator creation failed.");
        evaluator->setBatching(batching);
        require(batching == (evaluator->batchFallback() == RenderGraphBatchFallback::None), "The graph with far edges runs in blocks.");
        auto& out = outputs[batching ? 0 : 1];
        out.assign(program->stride() * particles.size(), -12345.0);
        particles[40].life = 4;
        require(evaluator->evaluate(particles.data(), particles.size(), nullptr, 0, out.data()) == Result::Ok, "Near edges failed.");
        out.assign(out.size(), -12345.0);
        particles[40].life = 100;
        require(evaluator->evaluate(particles.data(), particles.size(), nullptr, 0, out.data()) == Result::Ok,
            "Edges that are too far apart stop the graph.");
        require(std::none_of(out.begin(), out.end(), [](double value) { return value == -12345.0 || !std::isfinite(value); }),
            "A particle has no outputs.");
    }
    require(outputs[0] == outputs[1], "A block with a wrong value leaves different outputs.");
}
// #652: a Random node takes a block only when its seeds are whole numbers in range. Any other seed has the block run one particle at a
// time, with the same numbers.
void verifyRandomSeeds(const std::filesystem::path& folder)
{
    const auto program = load(read(folder / "SpriteRandom.lfrg"));
    struct Case final { const char* name; double seed, sample, nodeSeed; };
    const Case cases[] = {
        {"whole", 7, 11, 5}, {"a seed that is not whole", 7.25, 11, 5},
        {"a seed just below the next number", 7.75, 11, 5}, {"a sample index that is not whole", 7, 11.5, 5},
        {"a node seed that is not whole", 7, 11, 5.5}, {"a negative seed", -3, 11, 5},
        {"a seed that is too large", 1e12, 11, 5}, {"a negative node seed", 7, 11, -1},
        {"a node seed out of range", 7, 11, 1e7},
    };
    std::unique_ptr<RenderGraphEvaluator> blocks, single;
    require(RenderGraphEvaluator::create(program, blocks) == Result::Ok && RenderGraphEvaluator::create(program, single) == Result::Ok,
        "Evaluator creation failed.");
    single->setBatching(false);
    require(blocks->batchFallback() == RenderGraphBatchFallback::None, "The graph with Random nodes runs in blocks.");
    for (const auto& entry : cases) {
        auto particles = std::vector<RenderParticle>(77, particle());
        for (auto index = 0u; index < particles.size(); ++index) {
            particles[index].life = 100 + index * 31.0;
            particles[index].rotation = index;
            particles[index].age = index % 3;
        }
        particles[40].life = entry.seed;
        particles[40].rotation = entry.sample;
        particles[40].age = entry.nodeSeed;
        std::vector<double> outputs[2];
        Result status[2];
        for (const auto way : {0, 1}) {
            outputs[way].assign(program->stride() * particles.size(), -12345.0);
            status[way] = (way == 0 ? blocks : single)->evaluate(particles.data(), particles.size(), nullptr, 0, outputs[way].data());
        }
        auto sum = 14695981039346656037ull;
        for (const auto value : outputs[0]) {
            auto bits = std::uint64_t{};
            std::memcpy(&bits, &value, sizeof(bits));
            sum = (sum ^ bits) * 1099511628211ull;
        }
        std::cout << "  Random, " << entry.name << ": result " << static_cast<int>(status[0]) << ", values " << std::hex << sum << std::dec << '\n';
        require(status[0] == status[1], std::string{"Blocks give another result: "} + entry.name);
        require(std::memcmp(outputs[0].data(), outputs[1].data(), outputs[0].size() * sizeof(double)) == 0,
            std::string{"Blocks give other random numbers: "} + entry.name);
        require(status[0] == Result::Ok, std::string{"A particle gets no random number: "} + entry.name);
    }
}
// #151 fix 2a: blocks of 32 particles give the bits one particle at a time gives, for every fixture graph, and a
// non-finite input fails with the same status after writing the same outputs.
void verifyBatchMatchesInterpreter(const std::filesystem::path& folder)
{
    auto particles = std::vector<RenderParticle>(77);
    for (auto index = 0u; index < particles.size(); ++index) {
        auto& value = particles[index];
        const auto t = static_cast<double>(index);
        value.position[0] = std::sin(t) * 3; value.position[1] = std::cos(t * 0.7) * 2; value.position[2] = t * 0.1;
        value.velocity[0] = std::cos(t) * 4; value.velocity[1] = (index % 3 == 0) ? 0 : 1.5; value.velocity[2] = -t * 0.05;
        for (auto lane = 0u; lane < 4; ++lane) value.color[lane] = 0.1 + 0.2 * lane + 0.01 * t;
        value.size[0] = 0.5 + 0.01 * t; value.size[1] = 0.25 + 0.02 * t;
        value.age = 0.03 * t; value.life = (index % 5 == 0) ? 0 : 2 + 0.1 * t; value.id = 1000 + index * 7919ull;
        value.rotation = t * 0.3;
        value.orientation[0] = std::sin(t); value.orientation[3] = (index % 4 == 0) ? 0 : std::cos(t);
        value.tangent[0] = (index % 6 == 0) ? 0 : 1; value.tangent[2] = std::sin(t * 1.3);
    }
    auto checked = 0, batched = 0, shared = 0;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        if (entry.path().extension() != ".lfrg") continue;
        const auto bytes = read(entry.path());
        auto program = std::shared_ptr<const RenderGraphProgram>{};
        if (RenderGraphProgram::load(bytes.data(), bytes.size(), program) != Result::Ok || !program) continue;
        std::unique_ptr<RenderGraphEvaluator> blocks, single;
        if (RenderGraphEvaluator::create(program, blocks) != Result::Ok || RenderGraphEvaluator::create(program, single) != Result::Ok)
            continue;
        single->setBatching(false);
        const auto name = entry.path().filename().string();
        require(single->batchFallback() == RenderGraphBatchFallback::Disabled, name + ": setBatching(false) is reported.");
        for (auto* evaluator : {blocks.get(), single.get()})
            require(evaluator->setView(view, perspective) == Result::Ok && evaluator->setContext(draw, 2) == Result::Ok &&
                evaluator->setClock({2.5, 3, 4, 5, 0.125, 0.75}) == Result::Ok, name + ": context failed.");
        const auto slots = std::max<std::size_t>(program->customSlotCount(), 1);
        auto custom = std::vector<double>(slots * particles.size());
        for (auto index = 0u; index < custom.size(); ++index) custom[index] = 0.25 * static_cast<double>(index % 13);
        const auto run = [&](RenderGraphEvaluator& evaluator, const std::vector<RenderParticle>& input, Result& status) {
            auto out = std::vector<double>(program->stride() * input.size(), -12345.0);
            status = evaluator.evaluate(input.data(), input.size(), custom.data(), slots, out.data());
            return out;
        };
        auto blockStatus = Result::Ok, singleStatus = Result::Ok;
        auto blockOut = run(*blocks, particles, blockStatus);
        auto singleOut = run(*single, particles, singleStatus);
        require(blockStatus == singleStatus, name + ": blocks and one at a time give different results.");
        require(std::memcmp(blockOut.data(), singleOut.data(), blockOut.size() * sizeof(double)) == 0,
            name + ": blocks are not bit-identical to one particle at a time.");
        // A NaN position in the second block: same first error, same outputs written before it.
        auto broken = particles;
        broken[40].position[1] = NAN;
        blockOut = run(*blocks, broken, blockStatus);
        singleOut = run(*single, broken, singleStatus);
        require(blockStatus == singleStatus, name + ": a non-finite input fails differently in blocks.");
        require(std::memcmp(blockOut.data(), singleOut.data(), blockOut.size() * sizeof(double)) == 0,
            name + ": a failing block leaves different outputs.");
        // #487: groups change no bit. 20 different particles, each several times with an age, life, id, tangent and custom values of its
        // own; then a bad value in one group, and a step count that says the groups were there to use.
        auto met = particles;
        auto group = std::vector<std::uint32_t>(met.size()), firsts = std::vector<std::uint32_t>(20);
        for (auto index = 0u; index < met.size(); ++index) {
            group[index] = (index * 7) % 20;
            const auto& common = particles[group[index]];
            auto own = met[index];
            met[index] = common;
            met[index].age = own.age; met[index].life = own.life; met[index].id = own.id;
            std::copy_n(own.tangent, 3, met[index].tangent);
        }
        for (auto index = static_cast<std::uint32_t>(met.size()); index-- > 0;) firsts[group[index]] = index;
        const auto groups = RenderParticleGroups{group.data(), firsts.data(), firsts.size()};
        for (const auto bad : {0.0, 1e30, static_cast<double>(NAN)}) { // 1e30: squared, a step fails and not the input
            for (auto index = 0u; bad != 0 && index < met.size(); ++index)
                if (group[index] == 11) met[index].position[1] = bad;
            auto groupOut = std::vector<double>(program->stride() * met.size(), -12345.0);
            const auto groupStatus = blocks->evaluate(met.data(), met.size(), custom.data(), slots, groupOut.data(), &groups);
            singleOut = run(*single, met, singleStatus);
            require(groupStatus == singleStatus, name + ": groups give another result.");
            require(std::memcmp(groupOut.data(), singleOut.data(), groupOut.size() * sizeof(double)) == 0, name + ": groups are not bit-identical.");
        }
        shared += blocks->stepCounts().group > 2 ? 1 : 0;
        const auto reason = blocks->batchFallback();
        std::cout << "  " << name << ": " << renderGraphBatchFallbackName(reason) << '\n';
        ++checked;
        batched += reason == RenderGraphBatchFallback::None ? 1 : 0;
    }
    require(checked > 0, "No Render Graph fixture was compared.");
    require(shared > 0, "No Render Graph fixture has steps that a group shares.");
    std::unique_ptr<RenderGraphEvaluator> billboard;
    require(RenderGraphEvaluator::create(load(read(folder / "SpriteBillboard.lfrg")), billboard) == Result::Ok &&
        billboard->batchFallback() == RenderGraphBatchFallback::None, "The billboard sprite graph runs in blocks.");
    std::cout << "Render Graph blocks: " << batched << " of " << checked << " fixture graphs batched, all bit-identical.\n";
}
}

auto main(int argc, char** argv) -> int
{
    const char* folder = argc > 1 ? argv[1] : nullptr;
    try {
        verifyHostView();
        verifyHostProjection();
        if (!folder || !*folder) {
            std::cout << "Render Graph fixtures not provided; skipping fixture checks.\n";
            return 77;
        }
        verifyBillboard(folder);
        verifyRotated(folder);
        verifyOrientation(folder);
        verifyCpuRenderAttributes(folder);
        verifyCpuSpriteGpuProgram(folder);
        verifyCpuSpriteGpuPacking();
        verifyCpuSpritePrepare(folder);
        verifyCpuSpriteGpuBounds();
        verifyRibbonNormal(folder);
        verifyRibbonFacing(folder);
        verifyRibbonNet(folder);
        verifyScalability(folder);
        verifyProjection(folder);
        verifyTime(folder);
        verifyClock(folder);
        verifyRejects(folder);
        verifyFarEdges(folder);
        verifyRandomSeeds(folder);
        verifyBatchMatchesInterpreter(folder);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Render Graph Core checks passed.\n";
    return 0;
}
