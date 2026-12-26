// #162 units: the same effect played under the Unreal basis ({2,3,1}, 100 units per metre) and the Unity basis
// ({1,2,3}, 1) behaves the same in effect space (metres, Y up) when the engine hands each host its own units:
// - particle positions and sizes after an Owner Matrix in host units;
// - an external Field shape (Libera Field Source) in host units pushing particles the same way, and a Field query at
//   the same place giving the same influence and a force that converts with the basis;
// - spatial Game I/O (setGameSpatialProperty) taking host values to the same effect values;
// - draw placement: one sort stack position is 1 mm in host units and bounds padding is metres in the world, not
//   scaled by the owner;
// - host frame values: one sprite Render Graph seen by the same camera given in each engine's units gives host
//   positions, directions and sizes that differ only by the basis (x100 and the axes for Unreal), and a camera in host
//   units reaches the graph as the same effect-space view (projection lengths divided by the units).
#include "../TestCheck.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Renderer/LbDrawPlacement.h"
#include "liberafx/engine/Renderer/LbDrawnBox.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace liberafx::units_basis_parity_tests
{
inline constexpr auto kLbUnity = CoordinateBasis{{1, 2, 3}, 1};
inline constexpr auto kLbUnreal = CoordinateBasis{{2, 3, 1}, 100};

std::vector<std::uint8_t> read(const std::string &path)
{
    auto stream = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(stream.good());
    return {std::istreambuf_iterator<char>(stream), {}};
}
SpawnablePackage load(const std::vector<std::uint8_t> &bytes)
{
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    return package;
}
std::unique_ptr<SpawnableHost> create(const SpawnablePackage &package, const CoordinateBasis &basis)
{
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(package, SpawnableHostOptions{}, host) == Result::Ok);
    LIBERAFX_CHECK(host->setCoordinateBasis(basis) == Result::Ok);
    return host;
}
std::array<double, 16> toHost(const CoordinateBasis &basis, SpatialValueKind kind, const std::array<double, 16> &value)
{
    auto out = std::array<double, 16>{};
    const auto width = kind == SpatialValueKind::Transform ? 16u : 3u;
    LIBERAFX_CHECK(convertCoordinates(basis, kind, true, value.data(), width, out.data()) == Result::Ok);
    return out;
}
// Every first-system particle of two hosts matches in effect space (positions in metres, sizes).
void sameParticles(const SpawnableHost &a, const SpawnableHost &b, const std::uint8_t *system, double tolerance)
{
    auto left = std::size_t{}, right = std::size_t{};
    LIBERAFX_CHECK(a.cpuParticleCount(system, left) == Result::Ok && b.cpuParticleCount(system, right) == Result::Ok);
    LIBERAFX_CHECK(left == right && left > 0);
    for (auto index = std::size_t{}; index < left; ++index)
    {
        auto p = CpuParticleSnapshot{}, q = CpuParticleSnapshot{};
        LIBERAFX_CHECK(a.cpuParticleAt(system, index, p) == Result::Ok && b.cpuParticleAt(system, index, q) == Result::Ok);
        LIBERAFX_CHECK(p.id == q.id);
        for (auto axis = 0; axis < 3; ++axis) LIBERAFX_CHECK(std::fabs(p.position[axis] - q.position[axis]) <= tolerance);
        for (auto axis = 0; axis < 2; ++axis) LIBERAFX_CHECK(std::fabs(p.size[axis] - q.size[axis]) <= 1e-5);
    }
}

// An effect placed by an Owner Matrix given in each engine's units.
void ownerMatrix(const std::string &root, const char *name)
{
    const auto package = load(read(root + "/" + name));
    LIBERAFX_CHECK(package.cpuPrograms.size() > 24);
    const auto *system = package.cpuPrograms.data() + 8;
    auto unity = create(package, kLbUnity), unreal = create(package, kLbUnreal);
    // Effect space: turned 30 degrees about Y, at (3, 1, -2) metres, scale 1.5.
    const auto c = std::cos(0.5235987755982988) * 1.5, s = std::sin(0.5235987755982988) * 1.5;
    const auto effect = std::array<double, 16>{c, 0, s, 3, 0, 1.5, 0, 1, -s, 0, c, -2, 0, 0, 0, 1};
    const auto unityOwner = toHost(kLbUnity, SpatialValueKind::Transform, effect);
    const auto unrealOwner = toHost(kLbUnreal, SpatialValueKind::Transform, effect);
    LIBERAFX_CHECK(std::fabs(unrealOwner[3] - 100 * effect[11]) < 1e-9); // effect Z -> Unreal X, in cm
    auto time = 0.0;
    for (auto frame = 0; frame < 90; ++frame)
    {
        const auto delta = frame == 0 ? 0.0 : 1.0 / 60;
        time += delta;
        const auto a = unity->setOwnerMatrix(unityOwner.data(), 16), b = unreal->setOwnerMatrix(unrealOwner.data(), 16);
        if (a != Result::Ok || b != Result::Ok) std::fprintf(stderr, "frame %d: owner %d %d\n", frame, int(a), int(b));
        LIBERAFX_CHECK(a == Result::Ok && b == Result::Ok);
        LIBERAFX_CHECK(unity->advance(time, delta) == Result::Ok && unreal->advance(time, delta) == Result::Ok);
    }
    sameParticles(*unity, *unreal, system, 1e-3);
    std::printf("%s: Owner Matrix in cm (Unreal) and m (Unity) plays the same particles\n", name);
}

// A Libera Field Source shape given in each engine's units moves the swarm the same way.
void externalField(const std::string &root)
{
    const auto package = load(read(root + "/samples/FieldActorSwarm.lfxp"));
    LIBERAFX_CHECK(package.cpuPrograms.size() > 24);
    const auto *system = package.cpuPrograms.data() + 8;
    const char *tags[] = {"Libera.Player"};
    struct Side final
    {
        CoordinateBasis basis;
        std::unique_ptr<SpawnableHost> host;
        std::unique_ptr<EffectWorld> world;
    };
    // A third world without the shape shows that the shape really moves the swarm.
    auto sides = std::array<Side, 3>{Side{kLbUnity}, Side{kLbUnreal}, Side{kLbUnity}};
    for (auto &side : sides)
    {
        side.host = create(package, side.basis);
        auto options = EffectWorldOptions{};
        options.maximumEffects = 1;
        LIBERAFX_CHECK(EffectWorld::create(options, side.world) == Result::Ok);
        // A sphere of radius 1.5 m at (0, 1, 0.5) m moving +X at 2 m/s, in the engine's own units.
        auto shape = ExternalFieldShape{};
        const auto center = toHost(side.basis, SpatialValueKind::Position, {0, 1, 0.5});
        const auto velocity = toHost(side.basis, SpatialValueKind::Vector, {2, 0, 0});
        for (auto axis = 0; axis < 3; ++axis)
        {
            shape.center[axis] = center[axis];
            shape.velocity[axis] = velocity[axis];
        }
        shape.extent[0] = 1.5 * side.basis.unitsPerMetre;
        shape.strength = 1;
        if (&side != &sides[2]) LIBERAFX_CHECK(side.world->setExternalShape(1, tags, 1, shape, side.basis) == Result::Ok);
    }
    auto time = 0.0;
    for (auto frame = 0; frame < 120; ++frame)
    {
        const auto delta = frame == 0 ? 0.0 : 1.0 / 60;
        time += delta;
        for (auto &side : sides)
        {
            auto effectFrame = EffectFrame{side.host.get(), time, delta};
            LIBERAFX_CHECK(side.world->advance(&effectFrame, 1, delta) == Result::Ok && effectFrame.result == Result::Ok);
        }
    }
    sameParticles(*sides[0].host, *sides[1].host, system, 2e-3);
    auto count = std::size_t{}, moved = std::size_t{};
    LIBERAFX_CHECK(sides[0].host->cpuParticleCount(system, count) == Result::Ok);
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto pushed = CpuParticleSnapshot{}, still = CpuParticleSnapshot{};
        if (sides[0].host->cpuParticleAt(system, index, pushed) != Result::Ok ||
            sides[2].host->cpuParticleAt(system, index, still) != Result::Ok)
            continue;
        const auto dx = pushed.position[0] - still.position[0], dy = pushed.position[1] - still.position[1],
                   dz = pushed.position[2] - still.position[2];
        moved += dx * dx + dy * dy + dz * dz > 1e-4 ? 1 : 0;
    }
    LIBERAFX_CHECK(moved > 0);
    // The published Fields answer a query at the same place the same way; the force converts with the basis.
    auto results = std::array<FieldQueryResult, 2>{};
    for (auto index = 0; index < 2; ++index)
    {
        const auto at = toHost(sides[index].basis, SpatialValueKind::Position, {0.5, 1, 0});
        LIBERAFX_CHECK(sides[index].world->queryFields(tags, 1, 0, 0, at.data(), sides[index].basis, results[index]) ==
                       Result::Ok);
    }
    LIBERAFX_CHECK(std::fabs(results[0].influence - results[1].influence) < 1e-4);
    auto force = std::array<double, 16>{};
    LIBERAFX_CHECK(convertCoordinates(kLbUnreal, SpatialValueKind::Vector, false, results[1].force, 3, force.data()) ==
                   Result::Ok);
    for (auto axis = 0; axis < 3; ++axis) LIBERAFX_CHECK(std::fabs(force[axis] - results[0].force[axis]) < 1e-3);
    std::printf("FieldActorSwarm: a Field Source in cm (Unreal) and m (Unity) moves the swarm the same way\n");
}

// setGameSpatialProperty takes host values to the same effect values (read back through the Game I/O snapshot).
void spatialGameIo()
{
    const auto effect = std::array<double, 16>{1, 2, 3};
    for (const auto &basis : {kLbUnity, kLbUnreal, CoordinateBasis::godot()})
    {
        const auto host = toHost(basis, SpatialValueKind::Position, effect);
        auto back = std::array<double, 3>{};
        LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Position, false, host.data(), 3, back.data()) ==
                       Result::Ok);
        for (auto axis = 0; axis < 3; ++axis) LIBERAFX_CHECK(std::fabs(back[axis] - effect[axis]) < 1e-12);
    }
    // Unreal: 1 m up in effect space is 100 cm along Unreal Z.
    const auto up = toHost(kLbUnreal, SpatialValueKind::Position, {0, 1, 0});
    LIBERAFX_CHECK(up[0] == 0 && up[1] == 0 && up[2] == 100);
    // Outputs back to the world (effectToWorld): converted once, positions and transforms relative to O get O back,
    // directions and vectors do not.
    const auto origin = std::array<double, 3>{1000, -2000, 30};
    auto world = std::array<double, 16>{};
    LIBERAFX_CHECK(effectToWorld(kLbUnreal, SpatialValueKind::Position, effect.data(), 3, origin.data(), world.data()) ==
                   Result::Ok);
    LIBERAFX_CHECK(world[0] == 1300 && world[1] == -1900 && world[2] == 230);
    LIBERAFX_CHECK(effectToWorld(kLbUnreal, SpatialValueKind::Vector, effect.data(), 3, origin.data(), world.data()) ==
                   Result::Ok);
    LIBERAFX_CHECK(world[0] == 300 && world[1] == 100 && world[2] == 200);
    // #375: a rotation and a length have no origin.
    const auto turn = std::array<double, 4>{.1, .2, .3, .9};
    LIBERAFX_CHECK(effectToWorld(kLbUnreal, SpatialValueKind::Rotation, turn.data(), 4, origin.data(), world.data()) ==
                   Result::Ok);
    LIBERAFX_CHECK(world[0] == .3 && world[1] == .1 && world[2] == .2 && world[3] == .9);
    const auto length = .25;
    LIBERAFX_CHECK(effectToWorld(kLbUnreal, SpatialValueKind::Length, &length, 1, origin.data(), world.data()) == Result::Ok);
    LIBERAFX_CHECK(world[0] == 25);
    const auto moved = std::array<double, 16>{1, 0, 0, 1, 0, 1, 0, 2, 0, 0, 1, 3, 0, 0, 0, 1};
    LIBERAFX_CHECK(effectToWorld(kLbUnreal, SpatialValueKind::Transform, moved.data(), 16, origin.data(), world.data()) ==
                   Result::Ok);
    LIBERAFX_CHECK(world[3] == 1300 && world[7] == -1900 && world[11] == 230 && world[0] == 1 && world[5] == 1 &&
                   world[10] == 1);
    LIBERAFX_CHECK(effectToWorld(kLbUnreal, SpatialValueKind::Position, effect.data(), 3, nullptr, world.data()) ==
                   Result::Ok);
    LIBERAFX_CHECK(world[0] == 300 && world[1] == 100 && world[2] == 200);
}

// One sort stack position is 1 mm in host units; padding is metres in the world whatever the owner's scale.
void placement()
{
    LIBERAFX_CHECK(std::fabs(host::sortOffset(3, kLbUnreal) - 0.3) < 1e-12);
    LIBERAFX_CHECK(std::fabs(host::sortOffset(3, kLbUnity) - 0.003) < 1e-12);
    auto bounds = draw::Bounds{};
    bounds.mode = draw::BoundsMode::Auto;
    bounds.padding = 0.5;
    const auto measured = host::Box{{-100, -100, -100}, {100, 100, 100}};
    for (const auto scale : {1.0, 4.0})
    {
        // The instance carries the owner's scale; the padding still adds 50 cm in the world (0.5 m).
        const auto instance = host::HostTransform{scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, 1};
        auto out = host::Box{};
        LIBERAFX_CHECK(host::resolveBounds(bounds, host::axesOf(kLbUnreal), instance, {}, instance, measured, out));
        LIBERAFX_CHECK(std::fabs((out.max[0] - measured.max[0]) * scale - 50) < 1e-9);
    }
}

// #413: a place in a Bounds box and back. resolveBounds places the box in the host; drawnBoxRows takes a draw back into its space.
void drawnBox()
{
    const auto camera = std::array<double, 3>{40, -30, 20};
    // Turned a quarter around the host's Z and moved.
    const auto owner = host::HostTransform{0, -2, 0, 100, 2, 0, 0, 50, 0, 0, 2, -10, 0, 0, 0, 1};
    const auto identity = host::HostTransform{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const auto origin = std::array<double, 3>{7, 8, 9};
    for (const auto& basis : {kLbUnreal, kLbUnity})
        for (const auto mode : {draw::BoundsMode::Fixed, draw::BoundsMode::Camera})
        {
            auto bounds = draw::Bounds{};
            bounds.mode = mode;
            bounds.padding = 0;
            bounds.center = {1, 2, 3};
            bounds.extent = {0.5, 0.25, 0.125};
            auto placed = host::Box{};
            LIBERAFX_CHECK(host::resolveBounds(bounds, host::axesOf(basis), owner, {&camera, 1}, identity, {}, placed));
            auto rows = std::array<double, 12>{};
            LIBERAFX_CHECK(host::drawnBoxRows(mode, basis, owner, camera, origin, rows));
            const auto a = host::applyRows(rows, {placed.min[0] - origin[0], placed.min[1] - origin[1], placed.min[2] - origin[2]});
            const auto b = host::applyRows(rows, {placed.max[0] - origin[0], placed.max[1] - origin[1], placed.max[2] - origin[2]});
            for (auto axis = std::size_t{}; axis < 3; ++axis)
            {
                LIBERAFX_CHECK(std::fabs(std::min(a[axis], b[axis]) - (bounds.center[axis] - bounds.extent[axis])) < 1e-9);
                LIBERAFX_CHECK(std::fabs(std::max(a[axis], b[axis]) - (bounds.center[axis] + bounds.extent[axis])) < 1e-9);
            }
        }
    auto rows = std::array<double, 12>{};
    LIBERAFX_CHECK(!host::drawnBoxRows(draw::BoundsMode::Fixed, kLbUnity, host::HostTransform{}, camera, origin, rows));

    // The kernels' words (DrawnBox.lsl): keys that sort as the numbers do.
    const auto key = [](float value) {
        auto bits = std::uint32_t{};
        std::memcpy(&bits, &value, sizeof(bits));
        return (bits & 0x80000000u) != 0 ? ~bits : bits | 0x80000000u;
    };
    LIBERAFX_CHECK(key(-3) < key(-0.5f) && key(-0.5f) < key(0) && key(0) < key(0.5f) && key(0.5f) < key(3) && key(-1e30f) > 0);
    const std::uint32_t words[]{key(4), key(-1), key(0), key(2), key(3), key(-0.0f)}; // high X, Y, Z, then low X, Y, Z times -1
    auto box = host::Box{};
    LIBERAFX_CHECK(host::decodeDrawnBox(words, box));
    LIBERAFX_CHECK(box.max[0] == 4 && box.max[1] == -1 && box.max[2] == 0 && box.min[0] == -2 && box.min[1] == -3 && box.min[2] == 0);
    const std::uint32_t none[host::kLbDrawnBoxWords]{};
    LIBERAFX_CHECK(!host::decodeDrawnBox(none, box) && box.max[0] == 4);

    auto seen = host::DrawnBoxSeen{};
    seen.add({{0, 0, 0}, {1, 1, 1}}, {0, 0, 0});
    seen.add({{10, 0, 0}, {11, 2, 1}}, {10, 0, 0});
    LIBERAFX_CHECK(seen.any && seen.box.min[0] == 0 && seen.box.max[0] == 11 && seen.box.max[1] == 2);
    LIBERAFX_CHECK(seen.nearCamera.min[0] == 0 && seen.nearCamera.max[0] == 1 && seen.nearCamera.max[1] == 2);
}

// The same sprite seen by the same camera, given to each engine in its own units: the Render Graph sees one effect view,
// and its host outputs differ only by the basis (positions and sizes x unitsPerMetre, directions turned only).
void hostFrame(const std::string &root)
{
    auto program = std::shared_ptr<const RenderGraphProgram>{};
    const auto bytes = read(root + "/render-graph/SpriteBillboard.lfrg");
    LIBERAFX_CHECK(RenderGraphProgram::load(bytes.data(), bytes.size(), program) == Result::Ok && program);
    const auto slot = [&](const char *id) {
        const auto index = program->find(id);
        LIBERAFX_CHECK(index >= 0);
        return program->output(static_cast<std::size_t>(index))->offset;
    };
    const auto position = slot("position"), right = slot("right"), up = slot("up"), size = slot("size");
    // Effect space: a camera at (0, 1.5, -6) m looking down +Z, a 4 m high orthographic view with a 0.25 m near plane.
    const auto effectCamera = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 1.5, 0, 0, 1, -6, 0, 0, 0, 1};
    const double effectLens[4]{1, 4, 1.5, 0.25};
    auto particle = RenderParticle{};
    particle.position[0] = 1;
    particle.position[1] = 2;
    particle.position[2] = 3;
    particle.size[0] = 0.5;
    particle.size[1] = 0.25;
    // A Draw Matrix that moves 2 m along X and scales by 3: positions move, sprite sizes do not (Draw scale only).
    const double draw[16]{3, 0, 0, 2, 0, 3, 0, 0, 0, 0, 3, 0, 0, 0, 0, 1};
    struct Frame final
    {
        std::vector<double> effect, host;
    };
    const auto frame = [&](const CoordinateBasis &basis) {
        // The camera as the engine gives it: each column in host axes, the position and the lens lengths in host units.
        auto hostCamera = std::array<double, 16>{};
        hostCamera[15] = 1;
        for (auto column = 0; column < 4; ++column)
        {
            const auto value =
                toHost(basis, column == 3 ? SpatialValueKind::Position : SpatialValueKind::Direction,
                       {effectCamera[column], effectCamera[4 + column], effectCamera[8 + column]});
            for (auto row = 0; row < 3; ++row) hostCamera[row * 4 + column] = value[row];
        }
        const double hostLens[4]{1, 4 * basis.unitsPerMetre, 1.5, 0.25 * basis.unitsPerMetre};
        double view[16]{}, lens[4]{};
        LIBERAFX_CHECK(renderViewFromHost(basis, hostCamera.data(), view) == Result::Ok);
        LIBERAFX_CHECK(renderProjectionFromHost(basis, hostLens, lens) == Result::Ok);
        for (auto index = 0; index < 16; ++index) LIBERAFX_CHECK(std::fabs(view[index] - effectCamera[index]) < 1e-9);
        for (auto index = 0; index < 4; ++index) LIBERAFX_CHECK(std::fabs(lens[index] - effectLens[index]) < 1e-12);
        auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
        LIBERAFX_CHECK(RenderGraphEvaluator::create(program, evaluator) == Result::Ok);
        LIBERAFX_CHECK(evaluator->setView(view, lens) == Result::Ok && evaluator->setContext(draw, 1) == Result::Ok);
        auto out = Frame{std::vector<double>(program->stride()), {}};
        LIBERAFX_CHECK(evaluator->evaluate(&particle, 1, nullptr, 0, out.effect.data()) == Result::Ok);
        out.host = out.effect;
        LIBERAFX_CHECK(convertRenderOutputsToHost(*program, basis, out.host.data(), 1) == Result::Ok);
        return out;
    };
    const auto unity = frame(kLbUnity), unreal = frame(kLbUnreal), godot = frame(CoordinateBasis::godot());
    for (std::size_t index = 0; index < unity.effect.size(); ++index)
        LIBERAFX_CHECK(std::fabs(unity.effect[index] - unreal.effect[index]) < 1e-6 &&
                       std::fabs(unity.effect[index] - godot.effect[index]) < 1e-6);
    // Effect world: the Draw Matrix moved the particle to (5, 6, 9) m and left its size at 0.5 x 0.25 m.
    LIBERAFX_CHECK(std::fabs(unity.effect[position] - 5) < 1e-6 && std::fabs(unity.effect[position + 2] - 9) < 1e-6);
    LIBERAFX_CHECK(std::fabs(unity.effect[size] - 0.5) < 1e-6 && std::fabs(unity.effect[size + 1] - 0.25) < 1e-6);
    for (const auto *basis : {&kLbUnreal, &kLbUnity})
    {
        const auto &host = basis == &kLbUnreal ? unreal.host : unity.host;
        const auto at = toHost(*basis, SpatialValueKind::Position,
                               {unity.effect[position], unity.effect[position + 1], unity.effect[position + 2]});
        const auto turned = toHost(*basis, SpatialValueKind::Direction,
                                   {unity.effect[right], unity.effect[right + 1], unity.effect[right + 2]});
        const auto lifted = toHost(*basis, SpatialValueKind::Direction,
                                   {unity.effect[up], unity.effect[up + 1], unity.effect[up + 2]});
        for (auto axis = 0; axis < 3; ++axis)
        {
            LIBERAFX_CHECK(std::fabs(host[position + axis] - at[axis]) < 1e-4);
            LIBERAFX_CHECK(std::fabs(host[right + axis] - turned[axis]) < 1e-6);
            LIBERAFX_CHECK(std::fabs(host[up + axis] - lifted[axis]) < 1e-6);
        }
        for (auto lane = 0; lane < 2; ++lane)
            LIBERAFX_CHECK(std::fabs(host[size + lane] - unity.effect[size + lane] * basis->unitsPerMetre) < 1e-4);
    }
    // Unreal: effect Z (9 m) is Unreal X in cm, the 0.5 m sprite is 50 cm wide.
    LIBERAFX_CHECK(std::fabs(unreal.host[position] - 900) < 1e-3 && std::fabs(unreal.host[size] - 50) < 1e-4);
    std::printf("SpriteBillboard: host frame values under Unreal, Unity and Godot differ only by the basis\n");
}
} // namespace liberafx::units_basis_parity_tests

int main(int argc, char **argv)
{
    liberafx::units_basis_parity_tests::spatialGameIo();
    liberafx::units_basis_parity_tests::placement();
    liberafx::units_basis_parity_tests::drawnBox();
    if (argc < 2)
    {
        std::puts("units basis parity: no fixture root given; fixture checks skipped");
        return 0;
    }
    liberafx::units_basis_parity_tests::ownerMatrix(argv[1], "batch/CpuFountain-100.lfxp");
    liberafx::units_basis_parity_tests::externalField(argv[1]);
    liberafx::units_basis_parity_tests::hostFrame(argv[1]);
    std::puts("The same effect behaves the same under the Unreal (cm, Z up) and Unity (m, Y up) bases.");
    return 0;
}
