// #165 bones and sockets as points (docs/design/bones.md). Without arguments: which points a list makes. With the BulletHell
// fixture (particle n follows point n of the External Points slot "Bullets"): a host's bone slot, in Unreal's, Unity's and
// Godot's axes and units; a missing bone keeps its number and a line leaves it out; two hosts do not mix. --timings prints
// the cost of 100 characters.
#include "../../Source/Host/LbSpawnableHostInternal.h"
#include "../TestCheck.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/PointSets/LbBonePoints.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace liberafx;
using bone_points::choose;
using bone_points::kLbMissingBone;

namespace liberafx {
struct SpawnableHostTestAccess {
    static auto set(const SpawnableHost& host, const PointSetKey& key) -> std::shared_ptr<const point_set::PointSet> { return host.sharedPointSet(key); }
};
}

namespace bone_points_tests_detail {
using Names = std::vector<std::string>;
using Bones = std::vector<std::uint32_t>;

void lists()
{
    const auto skeleton = Names{"root", "hand_l", "hand_r", "finger_10", "finger_2", "finger_1", "foot_l", "foot_r"};
    // The order of the list, never the order of the skeleton. A name twice is two points (a line back to its start).
    LIBERAFX_CHECK(choose("hand_r, hand_l", skeleton).bones == Bones{2, 1});
    LIBERAFX_CHECK(choose(" hand_l ,hand_r,, hand_l,", skeleton).bones == Bones{1, 2, 1});
    LIBERAFX_CHECK(choose("", skeleton).bones.empty() && choose("", skeleton).messages.empty());
    // A pattern: sorted by name with numbers as numbers, without what a plain name or an earlier pattern has.
    LIBERAFX_CHECK(choose("finger_*", skeleton).bones == Bones{5, 4, 3});
    LIBERAFX_CHECK(choose("*_l", skeleton).bones == Bones{6, 1});
    LIBERAFX_CHECK(choose("f*_*, *_l, finger_2", skeleton).bones == Bones{5, 3, 6, 7, 1, 4});
    LIBERAFX_CHECK(choose("f*t_l", skeleton).bones == Bones{6});
    // Exactly first, then without upper and lower case.
    LIBERAFX_CHECK(choose("Hand", {"hand", "Hand"}).bones == Bones{1});
    LIBERAFX_CHECK(choose("HAND_L, FOOT_*", skeleton).bones == Bones{1, 6, 7});

    // A missing name keeps its place, and the message has names that look like it.
    const auto missing = choose("hand_l, hnad_r, foot_r", skeleton);
    LIBERAFX_CHECK(missing.bones == Bones{1, kLbMissingBone, 7} && missing.names[1] == "hnad_r" && missing.messages.size() == 1);
    LIBERAFX_CHECK(missing.messages[0].text.find("'hnad_r' was not found") != std::string::npos);
    LIBERAFX_CHECK(missing.messages[0].text.find("Similar names: hand_r") != std::string::npos);
    const auto nothing = choose("wing_*", skeleton);
    LIBERAFX_CHECK(nothing.bones.empty() && nothing.messages.size() == 1);

    // Two bones with one name: the first, and a message. A pattern does not bring the second one in.
    const auto twice = choose("bone", {"root", "bone", "bone"});
    LIBERAFX_CHECK(twice.bones == Bones{1} && twice.messages.size() == 1);
    LIBERAFX_CHECK(choose("b*", {"root", "bone", "bone"}).bones == Bones{1});
    LIBERAFX_CHECK(choose("bone, b*", {"root", "bone", "bone"}).bones == Bones{1});

    // ';' starts a group. An empty one keeps its number, and a pattern leaves out what another group has.
    const auto groups = choose("hand_r, tail; ;foot_*, *_l;", skeleton);
    LIBERAFX_CHECK(groups.bones == Bones{2, kLbMissingBone, 6, 7, 1} && groups.groups == Bones{0, 0, 2, 2, 2} && groups.messages.size() == 1);
    LIBERAFX_CHECK(choose("hand_l, hand_r", skeleton).groups == Bones{0, 0} && choose(";", skeleton).bones.empty());

    auto many = Names{};
    for (auto bone = 0; bone < 300; ++bone) many.push_back("b" + std::to_string(bone));
    const auto most = choose("*", many);
    LIBERAFX_CHECK(most.bones.size() == bone_points::kLbMaxBonePoints && most.bones[10] == 10 && most.names.size() == most.bones.size() && most.groups.size() == most.bones.size() &&
        most.messages.size() == 1);

    // Point Set Weight reads its bone and section names with the same patterns.
    LIBERAFX_CHECK(point_set::matchesName({"Hand_L*", "Arm"}, "Hand_L_01") && point_set::matchesName({"*"}, ""));
    LIBERAFX_CHECK(point_set::matchesName({"*_L"}, "Hand_L") && !point_set::matchesName({"*_L"}, "Hand_L_01"));
    LIBERAFX_CHECK(!point_set::matchesName({"Hand"}, "hand") && !point_set::matchesName({""}, "Hand") && !point_set::matchesName({}, "Hand"));
}

auto bytes(const std::string& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

struct Fixture final {
    SpawnablePackage package;
    std::array<std::uint8_t, 16> system{};
};

auto joined(const Names& names) -> std::string
{
    auto out = std::string{};
    for (const auto& name : names) out.append(name).push_back('\0');
    return out;
}

// One placed effect in an engine with `basis`.
struct Placed final {
    std::unique_ptr<SpawnableHost> host;
    CoordinateBasis basis;
    const Fixture* fixture = nullptr;
    int frame = 0;

    Placed(const Fixture& from, const CoordinateBasis& engine) : basis(engine), fixture(&from)
    {
        LIBERAFX_CHECK(SpawnableHost::create(from.package, {}, host) == Result::Ok);
        LIBERAFX_CHECK(host->setCoordinateBasis(basis) == Result::Ok);
    }
    auto bones(const char* list, const Names& names, Bones& out) -> std::string
    {
        const auto text = joined(names);
        auto message = std::string{};
        LIBERAFX_CHECK(host->setPointSetBones("Bullets", list, text.data(), static_cast<std::uint32_t>(text.size()), out, message) == Result::Ok);
        return message;
    }
    // Bones at these places of the effect's space, as the engine gives them: turned matrices in its own axes and units.
    void pose(const std::vector<std::array<double, 3>>& places)
    {
        auto matrices = std::vector<float>{};
        for (const auto& place : places)
        {
            double matrix[16] = {0, -1, 0, place[0], 1, 0, 0, place[1], 0, 0, 1, place[2], 0, 0, 0, 1};
            LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Transform, true, matrix, 16, matrix) == Result::Ok);
            for (auto lane = 0; lane < 12; ++lane) matrices.push_back(static_cast<float>(matrix[lane]));
        }
        LIBERAFX_CHECK(host->setPointSetBonePose("Bullets", matrices.data(), static_cast<std::uint32_t>(places.size())) == Result::Ok);
    }
    void step()
    {
        LIBERAFX_CHECK(host->advance(frame / 60.0, frame == 0 ? 0 : 1.0 / 60) == Result::Ok);
        ++frame;
    }
    // The particle that follows point `point`.
    void particleAt(std::uint64_t point, double x, double y, double z) const
    {
        for (auto index = std::size_t{}; index < 2048; ++index)
        {
            auto particle = CpuParticleSnapshot{};
            LIBERAFX_CHECK(host->cpuParticleAt(fixture->system.data(), index, particle) == Result::Ok);
            if (particle.id != point + 1) continue;
            LIBERAFX_CHECK(particle.size[0] > 0);
            LIBERAFX_CHECK(std::abs(particle.position[0] - x) < 1e-4 && std::abs(particle.position[1] - y) < 1e-4 &&
                std::abs(particle.position[2] - z) < 1e-4);
            return;
        }
        LIBERAFX_CHECK(false);
    }
    // What a line through the set joins, in its order: the x of each place.
    auto line() const -> std::vector<float>
    {
        auto snapshots = std::array<CpuParticleSnapshot, 16>{};
        auto timings = std::array<CpuParticleTiming, 16>{};
        auto written = std::size_t{};
        LIBERAFX_CHECK(host->cpuFieldRead({}, kLbPointSetTopologySource, 0, snapshots.data(), timings.data(), 16, written) == Result::Ok);
        auto out = std::vector<float>{};
        for (auto index = std::size_t{}; index < written; ++index) out.push_back(static_cast<float>(snapshots[index].position[0]));
        return out;
    }
};

const auto kSkeleton = Names{"root", "hand_l", "hand_r", "foot_l", "foot_r"};

void slots(const Fixture& fixture, const CoordinateBasis& basis)
{
    auto chosen = Bones{};
    // The first step already has the pose. The same package joins the hands of one and the feet of the other.
    auto one = Placed(fixture, basis), two = Placed(fixture, basis);
    LIBERAFX_CHECK(one.bones("hand_l, hand_r", kSkeleton, chosen).empty() && chosen == Bones{1, 2});
    LIBERAFX_CHECK(two.bones("foot_l, foot_r", kSkeleton, chosen).empty() && chosen == Bones{3, 4});
    one.pose({{1, 2, 3}, {4, 5, 6}});
    two.pose({{-1, 0, .5}, {-2, 0, .25}});
    one.step();
    two.step();
    one.particleAt(0, 1, 2, 3);
    one.particleAt(1, 4, 5, 6);
    two.particleAt(0, -1, 0, .5);
    two.particleAt(1, -2, 0, .25);
    LIBERAFX_CHECK(one.line() == std::vector<float>{1, 4});

    // The pose of this step, not of the one before.
    one.pose({{7, 2, 3}, {8, 5, 6}});
    one.step();
    one.particleAt(0, 7, 2, 3);

    // Another list while it plays. The missing one in the middle keeps its number, and the line goes past it.
    const auto message = one.bones("foot_l, tail, foot_r", kSkeleton, chosen);
    LIBERAFX_CHECK(chosen == Bones{3, kLbMissingBone, 4} && message.find("'tail' was not found") != std::string::npos);
    one.pose({{10, 0, 0}, {99, 99, 99}, {12, 0, 0}});
    one.step();
    one.particleAt(0, 10, 0, 0);
    one.particleAt(1, 0, 0, 0); // it never had a place
    one.particleAt(2, 12, 0, 0);
    LIBERAFX_CHECK(one.line() == std::vector<float>{10, 12});

    // Said once. When it comes it is there; when it goes again it stays where it was last.
    LIBERAFX_CHECK(one.bones("foot_l, tail, foot_r", kSkeleton, chosen).empty());
    auto tailed = kSkeleton;
    tailed.insert(tailed.begin(), "tail");
    LIBERAFX_CHECK(one.bones("foot_l, tail, foot_r", tailed, chosen).empty() && chosen == Bones{4, 0, 5});
    one.pose({{10, 0, 0}, {11, 1, 1}, {12, 0, 0}});
    one.step();
    LIBERAFX_CHECK(one.line() == std::vector<float>{10, 11, 12});
    LIBERAFX_CHECK(one.bones("foot_l, tail, foot_r", kSkeleton, chosen).empty());
    one.pose({{20, 0, 0}, {99, 99, 99}, {22, 0, 0}});
    one.step();
    one.particleAt(1, 11, 1, 1);
    LIBERAFX_CHECK(one.line() == std::vector<float>{20, 22});

    // An empty list empties the slot. A pose has to fit the list.
    const float matrix[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    LIBERAFX_CHECK(one.host->setPointSetBonePose("Bullets", matrix, 1) == Result::InvalidArgument);
    LIBERAFX_CHECK(one.host->setPointSetBonePose("Other", matrix, 1) == Result::InvalidArgument);
    LIBERAFX_CHECK(one.bones("", {}, chosen).empty() && chosen.empty());
    one.step();
    LIBERAFX_CHECK(one.line().empty());
}

// A package that brings its own list ("hand_l, hand_r; foot_l, foot_r"): the engine reads it from the host. Its points have
// Alive and Group, each group is a line, and another list from the placed effect replaces it.
void packageList(const Fixture& fixture, const CoordinateBasis& basis)
{
    auto placed = Placed(fixture, basis);
    const auto reads = placed.host->pointSetBoneReads();
    LIBERAFX_CHECK(reads.size() == 1 && reads[0].slot == "Bullets" && reads[0].columns.alive != reads[0].columns.group);
    LIBERAFX_CHECK(reads[0].columns.rotation == bone_points::kLbNoColumn && reads[0].columns.velocity == bone_points::kLbNoColumn);
    LIBERAFX_CHECK(placed.host->pointSetPointSlots().empty());
    const auto lists = placed.host->pointSetBoneLists();
    LIBERAFX_CHECK(lists.size() == 1 && lists[0].first == "Bullets" && lists[0].second == "hand_l, hand_r; foot_l, foot_r");
    const auto column = [&](std::uint8_t index) {
        const auto set = SpawnableHostTestAccess::set(*placed.host, bone_points::setKey(reads[0]));
        LIBERAFX_CHECK(set);
        auto out = std::vector<double>{};
        for (auto point = std::uint32_t{}; point < set->count(point_set::Domain::Point); ++point)
        {
            double value[4]{};
            LIBERAFX_CHECK(set->read({0, point_set::Domain::Point, point, 0, 0}, point_set::kLbUserColumnBase + index, value) == Result::Ok);
            out.push_back(value[0]);
        }
        return out;
    };
    const auto strips = [&] {
        auto snapshots = std::array<CpuParticleSnapshot, 16>{};
        auto timings = std::array<CpuParticleTiming, 16>{};
        auto written = std::size_t{};
        LIBERAFX_CHECK(placed.host->cpuFieldRead({}, kLbPointSetTopologySource, 0, snapshots.data(), timings.data(), 16, written) == Result::Ok);
        auto out = Bones{};
        for (auto index = std::size_t{}; index < written; ++index) out.push_back(static_cast<std::uint32_t>(snapshots[index].id >> 32));
        return out;
    };
    auto chosen = Bones{};
    const auto message = placed.bones(lists[0].second.c_str(), {"foot_r", "foot_l", "hand_l"}, chosen);
    LIBERAFX_CHECK(chosen == Bones{2, kLbMissingBone, 1, 0} && message.find("'hand_r' was not found") != std::string::npos);
    LIBERAFX_CHECK(message.find("slot") == std::string::npos);
    // Twice, so that a set that is used again has the columns too.
    for (auto time = 0; time < 4; ++time)
    {
        placed.pose({{1.0 + time, 2, 3}, {99, 99, 99}, {3, 0, .5}, {4, 0, .25}});
        placed.step();
        placed.particleAt(0, 1 + time, 2, 3);
        placed.particleAt(3, 4, 0, .25);
        LIBERAFX_CHECK(column(reads[0].columns.alive) == std::vector<double>{1, 0, 1, 1} && column(reads[0].columns.group) == std::vector<double>{0, 0, 1, 1});
        LIBERAFX_CHECK(strips() == Bones{0, 1, 1} && placed.line() == std::vector<float>{1.0f + time, 3, 4});
    }
    // The same names in other groups are another set.
    placed.bones("hand_l; hand_r; foot_l; foot_r", {"foot_r", "foot_l", "hand_l"}, chosen);
    placed.step();
    LIBERAFX_CHECK(strips() == Bones{0, 2, 3} && column(reads[0].columns.group) == std::vector<double>{0, 1, 2, 3});
    auto wrong = std::string{};
    LIBERAFX_CHECK(placed.host->setPointSetBones("Bones", "", nullptr, 0, chosen, wrong) == Result::Ok);
    LIBERAFX_CHECK(wrong.find("slot 'Bones'. It has: Bullets.") != std::string::npos);
}

using Matrix = std::array<double, 16>;
auto times(const Matrix& a, const Matrix& b) -> Matrix
{
    auto out = Matrix{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column)
            for (auto lane = 0; lane < 4; ++lane) out[row * 4 + column] += a[row * 4 + lane] * b[lane * 4 + column];
    return out;
}
// A turn of `degrees` about an axis of the effect (0 right, 1 up, 2 forward), then a scale, at a place.
auto turned(int axis, double degrees, std::array<double, 3> place = {}, double scale = 1) -> Matrix
{
    const auto angle = degrees * 3.14159265358979323846 / 180, c = std::cos(angle), s = std::sin(angle);
    auto out = Matrix{1, 0, 0, place[0], 0, 1, 0, place[1], 0, 0, 1, place[2], 0, 0, 0, 1};
    const auto j = (axis + 1) % 3, k = (axis + 2) % 3;
    out[j * 5] = c;
    out[k * 5] = c;
    out[j * 4 + k] = -s;
    out[k * 4 + j] = s;
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 3; ++column) out[row * 4 + column] *= scale;
    return out;
}
auto lanes(const CoordinateBasis& basis, const std::vector<Matrix>& matrices) -> std::vector<float>
{
    auto out = std::vector<float>{};
    for (auto matrix : matrices)
    {
        // The matrix of a missing point is all zero: no transform, so nothing to convert.
        LIBERAFX_CHECK(matrix == Matrix{} || convertCoordinates(basis, SpatialValueKind::Transform, true, matrix.data(), 16, matrix.data()) == Result::Ok);
        for (auto lane = 0; lane < 12; ++lane) out.push_back(static_cast<float>(matrix[lane]));
    }
    return out;
}
void sameNumbers(const std::vector<double>& got, const std::vector<double>& expected)
{
    LIBERAFX_CHECK(got.size() == expected.size());
    for (auto lane = std::size_t{}; lane < got.size(); ++lane)
    {
        if (std::abs(got[lane] - expected[lane]) >= 1e-4) std::fprintf(stderr, "lane %zu: %g, not %g\n", lane, got[lane], expected[lane]);
        LIBERAFX_CHECK(std::abs(got[lane] - expected[lane]) < 1e-4);
    }
}
auto columnOf(const Placed& placed, std::uint8_t index, int width) -> std::vector<double>
{
    const auto set = SpawnableHostTestAccess::set(*placed.host, bone_points::setKey(placed.host->pointSetBoneReads()[0]));
    LIBERAFX_CHECK(set);
    auto out = std::vector<double>{};
    for (auto point = std::uint32_t{}; point < set->count(point_set::Domain::Point); ++point)
    {
        double value[4]{};
        LIBERAFX_CHECK(set->read({0, point_set::Domain::Point, point, 0, 0}, point_set::kLbUserColumnBase + index, value) == Result::Ok);
        out.insert(out.end(), value, value + width);
    }
    return out;
}
constexpr auto kHalf = .70710678118654752440;

// Point 0 is a bone whose rest pose has a turn of its own, point 1 a socket that is turned on that bone, point 2 is missing.
// The bone turns by 90 degrees about up. The numbers are the effect's, so they are the same in every engine.
void rotations(const Fixture& relative, const Fixture& absolute, const CoordinateBasis& basis)
{
    auto chosen = Bones{};
    const auto names = Names{"hand", "blade"};
    const auto rest = times(turned(0, 35, {.5, 1, 0}), turned(2, -20));
    const auto socket = times(turned(2, 90, {0, .3, 0}), turned(0, 10));
    // The character is twice as large, and lies on its side in the owner's space: both turns are given in that space.
    const auto character = turned(0, 90, {5, 0, 0}, 2);
    const auto bone = times(turned(1, 90), rest);
    const auto restOfBone = lanes(basis, {times(character, rest), times(character, rest), Matrix{}});
    const auto boneNow = lanes(basis, {times(character, bone), times(character, bone), Matrix{}});
    const auto points = lanes(basis, {times(character, bone), times(times(character, bone), socket), Matrix{}});

    auto one = Placed(relative, basis);
    LIBERAFX_CHECK(!one.host->pointSetBoneTurns("Bullets"));
    one.bones("hand, blade, tail", names, chosen);
    LIBERAFX_CHECK(one.host->pointSetBoneTurns("Bullets") && one.host->pointSetBoneTurns(sharedName("Bullets")) && !one.host->pointSetBoneTurns("Other") && !one.host->pointSetBoneTurns(nullptr));
    const auto column = one.host->pointSetBoneReads()[0].columns;
    LIBERAFX_CHECK(!column.absolute && column.rotation != bone_points::kLbNoColumn && column.velocity != bone_points::kLbNoColumn);
    LIBERAFX_CHECK(one.host->setPointSetBonePose("Bullets", points.data(), 3) == Result::InvalidArgument);
    // In the rest pose nothing has turned, although the bone, the socket and the character have.
    const auto atRest = lanes(basis, {times(character, rest), times(times(character, rest), socket), Matrix{}});
    LIBERAFX_CHECK(one.host->setPointSetBonePose("Bullets", atRest.data(), 3, restOfBone.data(), restOfBone.data()) == Result::Ok);
    one.step();
    sameNumbers(columnOf(one, column.rotation, 4), {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1});
    LIBERAFX_CHECK(one.host->setPointSetBonePose("Bullets", points.data(), 3, boneNow.data(), restOfBone.data()) == Result::Ok);
    one.step();
    // Up of the character is forward in the owner's space: character * turn * inverse(character).
    sameNumbers(columnOf(one, column.rotation, 4), {0, 0, kHalf, kHalf, 0, 0, kHalf, kHalf, 0, 0, 0, 1});

    auto two = Placed(absolute, basis);
    two.bones("hand, blade, tail", names, chosen);
    LIBERAFX_CHECK(!two.host->pointSetBoneTurns("Bullets") && two.host->pointSetBoneReads()[0].columns.absolute);
    const auto plain = lanes(basis, {turned(1, 90), turned(2, 180), Matrix{}});
    LIBERAFX_CHECK(two.host->setPointSetBonePose(sharedName("Bullets"), plain.data(), 3) == Result::Ok); // #593: by number
    two.step();
    sameNumbers(columnOf(two, column.rotation, 4), {0, kHalf, 0, kHalf, 0, 0, 1, 0, 0, 0, 0, 1});
    // The particle's offset (.25, .5, 1) turns with it: forward goes to the right.
    two.particleAt(0, 1, .5, -.25);
    two.particleAt(1, -.25, -.5, 1);
    // Every axis and sign, with a scale: applied to the three axes, the quaternion gives those of the matrix.
    for (auto axis = 0; axis < 3; ++axis)
        for (auto degrees = -170.0; degrees <= 180; degrees += 25)
        {
            const auto matrix = times(turned(axis, degrees), turned((axis + 1) % 3, degrees * .7 + 10));
            const auto pose = lanes(basis, {times(matrix, turned(0, 0, {}, .01)), matrix, matrix});
            LIBERAFX_CHECK(two.host->setPointSetBonePose("Bullets", pose.data(), 3) == Result::Ok);
            two.step();
            const auto got = columnOf(two, column.rotation, 4);
            for (auto point = 0; point < 2; ++point)
            {
                const auto x = got[point * 4], y = got[point * 4 + 1], z = got[point * 4 + 2], w = got[point * 4 + 3];
                LIBERAFX_CHECK(w >= 0);
                sameNumbers({1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                         2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)},
                    {matrix[0], matrix[1], matrix[2], matrix[4], matrix[5], matrix[6], matrix[8], matrix[9], matrix[10]});
            }
        }
    // A bone that is hidden with a scale of 0 keeps its last rotation.
    const auto before = columnOf(two, column.rotation, 4);
    const auto none = lanes(basis, {turned(0, 0, {1, 0, 0}, 0), turned(0, 0, {1, 0, 0}, 0), Matrix{}});
    LIBERAFX_CHECK(two.host->setPointSetBonePose("Bullets", none.data(), 3) == Result::Ok);
    two.step();
    sameNumbers(columnOf(two, column.rotation, 4), before);
}

// The velocity of a point in the world, in the owner's space: the bone's own way and the owner's, in metres a second.
void velocities(const Fixture& fixture, const CoordinateBasis& basis)
{
    auto placed = Placed(fixture, basis);
    auto chosen = Bones{};
    placed.bones("hand, tail", {"hand"}, chosen);
    const auto column = placed.host->pointSetBoneReads()[0].columns.velocity;
    auto x = 0.0;
    const auto owner = [&](const Matrix& matrix, bool jumped = false) {
        auto host = Matrix{};
        LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Transform, true, matrix.data(), 16, host.data()) == Result::Ok);
        LIBERAFX_CHECK(placed.host->setBoneOwner(host.data(), jumped) == Result::Ok);
    };
    const auto frame = [&](std::vector<double> expected) {
        const auto pose = lanes(basis, {turned(0, 0, {x, 0, 0}), Matrix{}});
        LIBERAFX_CHECK(placed.host->setPointSetBonePose("Bullets", pose.data(), 2) == Result::Ok);
        placed.step();
        expected.insert(expected.end(), {0, 0, 0}); // the missing one
        const auto got = columnOf(placed, column, 3);
        LIBERAFX_CHECK(got.size() == expected.size());
        for (auto lane = std::size_t{}; lane < got.size(); ++lane) LIBERAFX_CHECK(std::abs(got[lane] - expected[lane]) < 2e-3);
    };
    owner(turned(1, 0, {100, 0, 0}));
    frame({0, 0, 0}); // the first step does not know a way
    x += .1;
    frame({6, 0, 0});
    // The hand has it at once, not a step later: it is the way to this step.
    x += .2;
    frame({12, 0, 0});
    // A standing hand on a running character that looks to the right: forward of the owner is right of the world.
    owner(turned(1, 90, {100, 0, 0}), true);
    frame({0, 0, 0}); // it jumped there
    owner(turned(1, 90, {100.05, 0, 0}));
    frame({0, 0, 3});
    // Nothing moves any more: no speed, and then no new set.
    frame({0, 0, 0});
    const auto key = bone_points::setKey(placed.host->pointSetBoneReads()[0]);
    const auto still = SpawnableHostTestAccess::set(*placed.host, key);
    frame({0, 0, 0});
    LIBERAFX_CHECK(SpawnableHostTestAccess::set(*placed.host, key) == still);
    // Twice as large: the velocity in the owner's space, times the Owner Matrix, is the world's.
    owner(turned(1, 0, {0, 0, 0}, 2), true);
    frame({0, 0, 0});
    owner(turned(1, 0, {.1, 0, 0}, 2));
    frame({3, 0, 0});
    // Time stands still while the character walks: the way of the pause is no speed.
    LIBERAFX_CHECK(placed.host->setTimeScale(0) == Result::Ok);
    owner(turned(1, 0, {50, 0, 0}, 2));
    frame({3, 0, 0});
    LIBERAFX_CHECK(placed.host->setTimeScale(1) == Result::Ok);
    owner(turned(1, 0, {50.2, 0, 0}, 2));
    frame({6, 0, 0});
    // The bone goes and comes back at another place.
    placed.bones("hand, tail", {}, chosen);
    frame({0, 0, 0});
    x += 5;
    placed.bones("hand, tail", {"hand"}, chosen);
    frame({0, 0, 0});
    x += .1;
    frame({6, 0, 0});
    // The same names are looked for again (every half second while one is missing): the velocity goes on.
    placed.bones("hand, tail", {"root", "hand"}, chosen);
    x += .1;
    frame({6, 0, 0});
}

// A character that stands still makes no new set.
void unchangedPoseKeepsItsSet(const Fixture& fixture)
{
    auto placed = Placed(fixture, CoordinateBasis::unreal());
    auto chosen = Bones{};
    placed.bones("hand_l, hand_r", kSkeleton, chosen);
    placed.pose({{1, 2, 3}, {4, 5, 6}});
    const auto before = SpawnableHostTestAccess::set(*placed.host, pointSetPointsKey("Bullets"));
    placed.pose({{1, 2, 3}, {4, 5, 6}});
    LIBERAFX_CHECK(before && SpawnableHostTestAccess::set(*placed.host, pointSetPointsKey("Bullets")) == before);
    placed.pose({{1, 2, 4}, {4, 5, 6}});
    LIBERAFX_CHECK(SpawnableHostTestAccess::set(*placed.host, pointSetPointsKey("Bullets")) != before);
}

// Every point's every column, as bits, and its key.
auto content(const point_set::PointSet& set) -> std::vector<std::uint32_t>
{
    auto words = std::vector<std::uint32_t>{};
    const auto* one = &set;
    point_set::packGpu(&one, 1, words);
    LIBERAFX_CHECK(set.chains());
    for (const auto key : set.chains()->keys) words.push_back(static_cast<std::uint32_t>(key));
    for (const auto point : set.chains()->points) words.push_back(point);
    return words;
}

// A new pose is written into the set before the live one, but never into a set that a reader holds. A pose written so is
// the same, bit for bit, as the pose of a host that has just begun.
void aHeldSetNeverChanges(const Fixture& fixture, const CoordinateBasis& basis)
{
    auto placed = Placed(fixture, basis);
    auto chosen = Bones{};
    placed.bones("hand_l, tail, hand_r", kSkeleton, chosen);
    const auto set = [](Placed& one) { return SpawnableHostTestAccess::set(*one.host, pointSetPointsKey("Bullets")); };
    const auto pose = [](Placed& one, int step) {
        const auto at = static_cast<float>(step);
        one.pose({{-.1f * at, 0, .3f}, {9, 9, 9}, {4, at * at, -0.0f}});
    };
    pose(placed, 1);
    const auto held = set(placed);
    const auto before = content(*held);
    auto copy = point_set::PointSet(*held); // shares the geometry only, as a weighted reader does
    auto places = std::vector<const point_set::PointSet*>{};
    for (auto step = 2; step < 8; ++step)
    {
        pose(placed, step);
        if (step % 2) placed.step(); // a world reads some of them
        LIBERAFX_CHECK(set(placed) != held && content(*held) == before && content(copy) == before);
        auto fresh = Placed(fixture, basis);
        fresh.bones("hand_l, tail, hand_r", kSkeleton, chosen);
        pose(fresh, step);
        LIBERAFX_CHECK(content(*set(placed)) == content(*set(fresh)));
        places.push_back(set(placed).get());
    }
    std::sort(places.begin(), places.end());
    // Not a new set for each pose: that is what the cost was.
    LIBERAFX_CHECK(std::unique(places.begin(), places.end()) - places.begin() < 6);
    // Another list has its own sets.
    placed.bones("hand_r", kSkeleton, chosen);
    placed.pose({{1, 2, 3}});
    placed.pose({{1, 2, 4}});
    LIBERAFX_CHECK(set(placed)->count(point_set::Domain::Point) == 1 && content(*held) == before);
}

// A slot name the effect does not have is said once, with the names it has.
void unknownSlotIsSaidOnce(const Fixture& fixture)
{
    auto placed = Placed(fixture, CoordinateBasis::unity());
    auto chosen = Bones{};
    auto message = std::string{};
    LIBERAFX_CHECK(placed.host->setPointSetBones("Bulets", "", nullptr, 0, chosen, message) == Result::Ok);
    LIBERAFX_CHECK(message == "the effect has no External Points slot 'Bulets'. It has: Bullets.");
    LIBERAFX_CHECK(placed.host->setPointSetBones("Bulets", "", nullptr, 0, chosen, message) == Result::Ok && message.empty());
    LIBERAFX_CHECK(placed.host->setPointSetBones("Bullets", "", nullptr, 0, chosen, message) == Result::Ok && message.empty());
}

void timings(const Fixture& fixture)
{
    auto characters = std::vector<Placed>{};
    auto chosen = Bones{};
    auto names = kSkeleton;
    for (auto bone = 0; bone < 60; ++bone) names.push_back("finger_" + std::to_string(bone));
    const auto now = [] { return std::chrono::steady_clock::now(); };
    const auto ms = [](auto from, auto to) { return std::chrono::duration<double, std::milli>(to - from).count(); };
    for (auto index = 0; index < 100; ++index) characters.emplace_back(fixture, CoordinateBasis::unreal());
    const auto start = now();
    for (auto& character : characters) character.bones("hand_l, hand_r, foot_l, foot_r, finger_1, finger_2, finger_3, finger_4", names, chosen);
    const auto found = now();
    auto matrices = std::vector<float>(8 * 12);
    constexpr auto kFrames = 200;
    for (auto frame = 0; frame < kFrames; ++frame)
        for (auto& character : characters)
        {
            for (auto point = 0; point < 8; ++point)
            {
                matrices[point * 12] = matrices[point * 12 + 5] = matrices[point * 12 + 10] = 1;
                matrices[point * 12 + 3] = static_cast<float>(frame + point);
            }
            LIBERAFX_CHECK(character.host->setPointSetBonePose("Bullets", matrices.data(), 8) == Result::Ok);
        }
    const auto posed = now();
    std::printf("100 characters, 8 bones each: names %.3f ms once, poses %.4f ms a frame\n", ms(start, found), ms(found, posed) / kFrames);
}
} // namespace bone_points_tests_detail

int main(int argc, char** argv)
{
    using namespace bone_points_tests_detail;
    if (argc < 2)
    {
        lists();
        std::puts("Bone lists passed.");
        return 0;
    }
    const auto root = std::string(argv[1]);
    auto fixture = Fixture{};
    const auto data = bytes(root + "/BulletHell.lfxp"), id = bytes(root + "/BulletHell.id");
    LIBERAFX_CHECK(loadSpawnablePackage(data.data(), data.size(), fixture.package) == Result::Ok && id.size() == 16);
    std::copy(id.begin(), id.end(), fixture.system.begin());
    for (const auto& basis : {CoordinateBasis::unreal(), CoordinateBasis::unity(), CoordinateBasis::godot()}) slots(fixture, basis);
    for (const auto& basis : {CoordinateBasis::unreal(), CoordinateBasis::unity(), CoordinateBasis::godot()}) aHeldSetNeverChanges(fixture, basis);
    auto own = Fixture{};
    const auto ownData = bytes(root + "/BulletHellBones.lfxp");
    LIBERAFX_CHECK(loadSpawnablePackage(ownData.data(), ownData.size(), own.package) == Result::Ok);
    own.system = fixture.system;
    for (const auto& basis : {CoordinateBasis::unreal(), CoordinateBasis::unity(), CoordinateBasis::godot()}) packageList(own, basis);
    auto turns = Fixture{}, axes = Fixture{};
    for (auto [file, into] : {std::pair{"/BulletHellTurns.lfxp", &turns}, std::pair{"/BulletHellAxes.lfxp", &axes}})
    {
        const auto content = bytes(root + file);
        LIBERAFX_CHECK(loadSpawnablePackage(content.data(), content.size(), into->package) == Result::Ok);
        into->system = fixture.system;
    }
    for (const auto& basis : {CoordinateBasis::unreal(), CoordinateBasis::unity(), CoordinateBasis::godot()})
    {
        rotations(turns, axes, basis);
        velocities(axes, basis);
    }
    // A package cut anywhere is refused, never read past its end.
    for (auto size = std::size_t{}; size < ownData.size(); size += 7)
    {
        auto cut = SpawnablePackage{};
        LIBERAFX_CHECK(loadSpawnablePackage(ownData.data(), size, cut) != Result::Ok);
    }
    unknownSlotIsSaidOnce(fixture);
    unchangedPoseKeepsItsSet(fixture);
    if (argc > 2 && std::strcmp(argv[2], "--timings") == 0) timings(fixture);
    std::puts("Bone slots passed.");
    return 0;
}
