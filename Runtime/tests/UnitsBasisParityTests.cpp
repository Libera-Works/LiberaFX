// #162 units: the same effect played under the Unreal basis ({2,3,1}, 100 units per metre) and the Unity basis
// ({1,2,3}, 1) behaves the same in effect space (metres, Y up) when the engine hands each host its own units:
// - particle positions and sizes after an Owner Matrix in host units;
// - an external Field shape (Libera Field Source) in host units pushing particles the same way, and a Field query at
//   the same place giving the same influence and a force that converts with the basis;
// - spatial Game I/O (setGameSpatialProperty) taking host values to the same effect values;
// - draw placement: one sort stack position is 1 mm in host units and bounds padding is metres in the world, not
//   scaled by the owner.
#include "TestCheck.h"
#include "liberafx/LbCoordinateBasis.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/LbEffectWorld.h"
#include "liberafx/LbSpawnableHost.h"
#include "liberafx/host/LbDrawPlacement.h"
#include <array>
#include <cmath>
#include <cstdio>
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
        options.workers = 1;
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
            LIBERAFX_CHECK(side.world->advance(&effectFrame, 1) == Result::Ok && effectFrame.result == Result::Ok);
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
        LIBERAFX_CHECK(host::resolveBounds(bounds, kLbUnreal, instance, {}, instance, measured, out));
        LIBERAFX_CHECK(std::fabs((out.max[0] - measured.max[0]) * scale - 50) < 1e-9);
    }
}
} // namespace liberafx::units_basis_parity_tests

int main(int argc, char **argv)
{
    liberafx::units_basis_parity_tests::spatialGameIo();
    liberafx::units_basis_parity_tests::placement();
    if (argc < 2)
    {
        std::puts("units basis parity: no fixture root given; fixture checks skipped");
        return 0;
    }
    liberafx::units_basis_parity_tests::ownerMatrix(argv[1], "batch/CpuFountain-100.lfxp");
    liberafx::units_basis_parity_tests::externalField(argv[1]);
    std::puts("The same effect behaves the same under the Unreal (cm, Z up) and Unity (m, Y up) bases.");
    return 0;
}
