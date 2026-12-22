#include "../Vm/ProgramFixture.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include <algorithm>
#include <array>
#include "../TestCheck.h"
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace {
using namespace liberafx;
void coordinates() {
    const auto original = std::array<double, 3>{1.25, -2.5, 4};
    auto permutation = std::array<int, 3>{1, 2, 3};
    do {
        for (auto signs = 0u; signs < 8; ++signs) {
            auto basis = CoordinateBasis{permutation, 100};
            for (auto i = 0u; i < 3; ++i) if (signs & (1u << i)) basis.axes[i] *= -1;
            for (const auto kind : {SpatialValueKind::Position, SpatialValueKind::Vector,
                SpatialValueKind::Direction, SpatialValueKind::Normal, SpatialValueKind::AngularVector}) {
                auto values = original;
                LIBERAFX_CHECK(convertCoordinates(basis, kind, true, values.data(), 3, values.data()) == Result::Ok);
                LIBERAFX_CHECK(convertCoordinates(basis, kind, false, values.data(), 3, values.data()) == Result::Ok);
                for (auto i = 0u; i < 3; ++i) LIBERAFX_CHECK(std::abs(values[i] - original[i]) < 1e-10);
            }
            // #375 a direction turned by a quaternion in the effect is the host's direction turned by the host's quaternion.
            const auto turn = std::array<double, 4>{0.18, -0.54, 0.36, std::sqrt(1 - 0.18 * 0.18 - 0.54 * 0.54 - 0.36 * 0.36)};
            const auto rotate = [](const std::array<double, 4>& q, const std::array<double, 3>& v) {
                const double t[3]{2 * (q[1] * v[2] - q[2] * v[1]), 2 * (q[2] * v[0] - q[0] * v[2]), 2 * (q[0] * v[1] - q[1] * v[0])};
                return std::array<double, 3>{v[0] + q[3] * t[0] + q[1] * t[2] - q[2] * t[1], v[1] + q[3] * t[1] + q[2] * t[0] - q[0] * t[2],
                    v[2] + q[3] * t[2] + q[0] * t[1] - q[1] * t[0]};
            };
            auto hostTurn = turn;
            auto hostAim = original, turned = rotate(turn, original);
            LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Rotation, true, hostTurn.data(), 4, hostTurn.data()) == Result::Ok);
            LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Direction, true, hostAim.data(), 3, hostAim.data()) == Result::Ok);
            LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Direction, true, turned.data(), 3, turned.data()) == Result::Ok);
            const auto hostTurned = rotate(hostTurn, hostAim);
            for (auto i = 0u; i < 3; ++i) LIBERAFX_CHECK(std::abs(hostTurned[i] - turned[i]) < 1e-10);
            LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Rotation, false, hostTurn.data(), 4, hostTurn.data()) == Result::Ok);
            for (auto i = 0u; i < 4; ++i) LIBERAFX_CHECK(std::abs(hostTurn[i] - turn[i]) < 1e-10);
            auto matrix = std::array<double, 16>{2,0,0,1, 0,3,0,2, 0,0,4,3, 0,0,0,1};
            const auto saved = matrix;
            LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Transform, true, matrix.data(), 16, matrix.data()) == Result::Ok);
            LIBERAFX_CHECK(convertCoordinates(basis, SpatialValueKind::Transform, false, matrix.data(), 16, matrix.data()) == Result::Ok);
            for (auto i = 0u; i < 16; ++i) LIBERAFX_CHECK(std::abs(matrix[i] - saved[i]) < 1e-10);
        }
    } while (std::next_permutation(permutation.begin(), permutation.end()));
    auto position = std::array<double, 3>{1,2,3};
    LIBERAFX_CHECK(convertCoordinates(CoordinateBasis::unreal(), SpatialValueKind::Position, true, position.data(), 3, position.data()) == Result::Ok);
    LIBERAFX_CHECK((position == std::array<double,3>{300,100,200})); // Z-up basis: depth X, horizontal Y, up Z.
    auto direction = std::array<double,3>{0,1,0};
    LIBERAFX_CHECK(convertCoordinates(CoordinateBasis::unreal(), SpatialValueKind::Direction, true, direction.data(), 3, direction.data()) == Result::Ok);
    LIBERAFX_CHECK((direction == std::array<double,3>{0,0,1}));
    for (auto width = std::size_t{1}; width <= 4; ++width) { // #375 every number of a Length is a distance
        auto lengths = std::array<double, 4>{.25, 1, 2, 3};
        LIBERAFX_CHECK(convertCoordinates(CoordinateBasis::unreal(), SpatialValueKind::Length, true, lengths.data(), width, lengths.data()) == Result::Ok);
        LIBERAFX_CHECK(lengths[0] == 25 && lengths[3] == (width == 4 ? 300 : 3));
    }
    auto wide = std::array<double, 5>{1, 1, 1, 1, 1};
    LIBERAFX_CHECK(convertCoordinates({}, SpatialValueKind::Length, true, wide.data(), 5, wide.data()) == Result::InvalidArgument);
    LIBERAFX_CHECK(convertCoordinates({}, SpatialValueKind::Rotation, true, wide.data(), 3, wide.data()) == Result::InvalidArgument);
    LIBERAFX_CHECK(convertCoordinates({}, static_cast<SpatialValueKind>(9), true, wide.data(), 3, wide.data()) == Result::InvalidArgument);
    LIBERAFX_CHECK(hostSpatialKind(SpatialValueKind::Length) && !hostSpatialKind(SpatialValueKind::CanonicalDrawTransform));
    auto unchanged = position;
    LIBERAFX_CHECK(convertCoordinates({{1,1,3},1}, SpatialValueKind::Position, true, original.data(), 3, position.data()) == Result::InvalidArgument);
    LIBERAFX_CHECK(position == unchanged);
    LIBERAFX_CHECK(!validCoordinateBasis({{1,2,3}, std::numeric_limits<double>::infinity()}));
}

// A Time node followed by the five shipped host clock nodes. No external fixture
// or engine host is needed, so pause/rate changes are exercised in every Core CI.
auto clocks() -> SpawnablePackage {
    auto package = SpawnablePackage{};
    package.autoDestroyWhenIdle = false;
    auto& bytes = package.parentBytecode;
    bytes.resize(16 + 6 * 256);
    std::memcpy(bytes.data(), "LFXB", 4); bytes[4] = 5; bytes[6] = 1; bytes[8] = 6; bytes[13] = 1;
    for (auto index = 0u; index < 6; ++index) {
        auto* op = bytes.data() + 16 + index * 256;
        op[15] = static_cast<std::uint8_t>(index + 1);
        op[16] = index == 0 ? 2 : 40; op[17] = 1;
        if (index == 0) { std::memset(op + 24, 255, 8); continue; }
        const auto type = std::array<std::uint8_t,16>{0xc9,0x82,0xe1,0xbe,0x8f,0x78,0x4d,0x28,
            0x9a,0x65,0x4f,0x4a,0xa4,0x52,0x49,static_cast<std::uint8_t>(0xe5 + index)};
        std::copy(type.begin(), type.end(), op + 24); op[40] = 1;
        for (auto input = 0u; input < 4; ++input) std::memset(op + 48 + input * 8, 255, 4);
        std::memset(op + 208, 255, 16);
    }
    package.parentBytecode = runtime_test_fixture::promoteSimpleProgram(package.parentBytecode);
    return package;
}
void timeScale() {
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(clocks(), {}, host) == Result::Ok);
    LIBERAFX_CHECK(host->setTimeScale(.25) == Result::Ok);
    LIBERAFX_CHECK(host->advance(0,0) == Result::Ok);
    LIBERAFX_CHECK(host->advance(4,4) == Result::Ok);
    auto verify = [&host](std::array<double,6> expected) {
        for (auto i = 0u; i < 6; ++i) {
            auto id = std::array<std::uint8_t,16>{}; id[15] = static_cast<std::uint8_t>(i + 1);
            auto value = std::array<double,4>{}; auto width = std::uint8_t{};
            LIBERAFX_CHECK(host->rootValue(id.data(), value.data(), width) == Result::Ok && width == 1);
            LIBERAFX_CHECK(std::abs(value[0] - expected[i]) < 1e-9);
        }
    };
    verify({1,1,1,4,4,4});
    LIBERAFX_CHECK(host->setTimeScale(0) == Result::Ok);
    LIBERAFX_CHECK(host->advance(6,2) == Result::Ok);
    verify({1,1,0,6,6,2});
    LIBERAFX_CHECK(host->setTimeScale(2) == Result::Ok);
    LIBERAFX_CHECK(host->advance(7,1) == Result::Ok);
    verify({3,3,2,7,7,1});
    const auto clock = host->timeSnapshot();
    LIBERAFX_CHECK(clock.realTime == 7 && clock.effectTime == 3 && clock.timeScale == 2);
    LIBERAFX_CHECK(host->setTimeScale(-1) == Result::InvalidArgument);
    LIBERAFX_CHECK(host->advance(6,1) == Result::InvalidArgument);
    LIBERAFX_CHECK(host->timeSnapshot().realTime == 7);
}
}
int main() { coordinates(); timeScale(); }
