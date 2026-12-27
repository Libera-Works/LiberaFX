#include "../Vm/ProgramFixture.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "../../Source/Host/LbSpawnableHostInternal.h"
#include "../TestCheck.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace liberafx {

struct SpawnableHostTestAccess {
    static auto mesh(const SpawnableHost& host, const PointSetKey& key) -> std::shared_ptr<const point_set::PointSet> {
        for (const auto& entry : host.impl_->pointSetMeshes->sets) {
            if (entry.first == key) return entry.second;
        }
        return {};
    }
};

namespace point_set_basis_tests_detail {

auto near(double a, double b, double tol = 1e-4) -> bool {
    return std::fabs(a - b) <= tol * std::max(1.0, std::fabs(a));
}

auto near3(const double* v, double x, double y, double z, double tol = 1e-4) -> bool {
    return near(v[0], x, tol) && near(v[1], y, tol) && near(v[2], z, tol);
}

auto clocksPackage() -> SpawnablePackage {
    auto package = SpawnablePackage{};
    package.autoDestroyWhenIdle = false;
    auto& bytes = package.parentBytecode;
    bytes.resize(16 + 6 * 256);
    std::memcpy(bytes.data(), "LFXB", 4);
    bytes[4] = 5;
    bytes[6] = 1;
    bytes[8] = 6;
    bytes[13] = 1;
    for (auto index = 0u; index < 6; ++index) {
        auto* op = bytes.data() + 16 + index * 256;
        op[15] = static_cast<std::uint8_t>(index + 1);
        op[16] = index == 0 ? 2 : 40;
        op[17] = 1;
        if (index == 0) {
            std::memset(op + 24, 255, 8);
            continue;
        }
        const auto type = std::array<std::uint8_t, 16>{0xc9, 0x82, 0xe1, 0xbe, 0x8f, 0x78, 0x4d, 0x28,
            0x9a, 0x65, 0x4f, 0x4a, 0xa4, 0x52, 0x49, static_cast<std::uint8_t>(0xe5 + index)};
        std::copy(type.begin(), type.end(), op + 24);
        op[40] = 1;
        for (auto input = 0u; input < 4; ++input) std::memset(op + 48 + input * 8, 255, 4);
        std::memset(op + 208, 255, 16);
    }
    package.parentBytecode = runtime_test_fixture::promoteSimpleProgram(package.parentBytecode);
    return package;
}

struct EngineTreeSpec {
    CoordinateBasis basis;
    std::array<float, 3> right1m;
    std::array<float, 3> forward1m;
    std::array<float, 3> up2m;
    std::array<float, 3> upHalfM;
    std::array<float, 3> upNormal;
    std::array<float, 3> rightDir;
    std::array<float, 3> upShift1m;
    std::array<float, 3> forwardDir;
    // The binormal (normal x tangent * tangent.w) the host mesh has at the tip, in effect space.
    std::array<double, 3> binormal;
};

void verifyBasis(const EngineTreeSpec& spec) {
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(clocksPackage(), {}, host) == Result::Ok);
    LIBERAFX_CHECK(host->setCoordinateBasis(spec.basis) == Result::Ok);

    auto vertices = std::vector<LiberaProceduralModelVertex>(4);
    for (auto& v : vertices) {
        std::copy(spec.upNormal.begin(), spec.upNormal.end(), v.normal);
        std::copy(spec.rightDir.begin(), spec.rightDir.end(), v.tangent);
        v.tangent[3] = 1.0f;
        v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1.0f;
    }
    std::copy(spec.right1m.begin(), spec.right1m.end(), vertices[1].position);
    std::copy(spec.forward1m.begin(), spec.forward1m.end(), vertices[2].position);
    std::copy(spec.up2m.begin(), spec.up2m.end(), vertices[3].position);
    const std::uint32_t indices[] = {0, 1, 3, 0, 2, 3};

    LIBERAFX_CHECK(host->setPointSetMesh("mesh:tree", vertices.data(), 4, indices, 6) == Result::Ok);
    auto mesh = SpawnableHostTestAccess::mesh(*host, {"mesh:tree"});
    LIBERAFX_CHECK(mesh != nullptr);

    double p[4] = {};
    LIBERAFX_CHECK(mesh->read({0, point_set::Domain::Point, 0, 0, 0}, 0, p) == Result::Ok && near3(p, 0, 0, 0));
    LIBERAFX_CHECK(mesh->read({0, point_set::Domain::Point, 1, 0, 0}, 0, p) == Result::Ok && near3(p, 1, 0, 0));
    LIBERAFX_CHECK(mesh->read({0, point_set::Domain::Point, 2, 0, 0}, 0, p) == Result::Ok && near3(p, 0, 0, 1));
    LIBERAFX_CHECK(mesh->read({0, point_set::Domain::Point, 3, 0, 0}, 0, p) == Result::Ok && near3(p, 0, 2, 0));

    // Normal and tangent on tip vertex (index 3) in effect space.
    LIBERAFX_CHECK(mesh->read({0, point_set::Domain::Point, 3, 0, 0}, 1, p) == Result::Ok && near3(p, 0, 1, 0));
    LIBERAFX_CHECK(mesh->read({0, point_set::Domain::Point, 3, 0, 0}, 2, p) == Result::Ok && near3(p, 1, 0, 0));

    // #161 Binormal: the host's normal x tangent * w, turned into effect space. On a mirroring basis (Godot) the
    // tangent sign flips so the binormal keeps its direction on the mesh.
    LIBERAFX_CHECK(mesh->read({0, point_set::Domain::Point, 3, 0, 0},
        static_cast<std::uint32_t>(point_set::CurveAttribute::Binormal), p) == Result::Ok &&
        near3(p, spec.binormal[0], spec.binormal[1], spec.binormal[2]));

    // Point Set Weight height (effect-space Y in [1.8, 2.1]): selects only the tip vertex (index 3).
    {
        auto weighted = point_set::PointSet{*mesh};
        LIBERAFX_CHECK(weighted.weight(point_set::Weighting{0, 1, 1.8f, 2.1f}) == Result::Ok && weighted.weighted());
        for (int i = 0; i < 64; ++i) {
            auto location = point_set::Location{};
            LIBERAFX_CHECK(weighted.sample(0, point_set::Domain::Point, -1, (i + 0.5) / 64.0, 0, 0, location) == Result::Ok);
            LIBERAFX_CHECK(location.index == 3);
            LIBERAFX_CHECK(weighted.read(location, 0, p) == Result::Ok && near3(p, 0, 2, 0));
        }
    }

    // Morphs: lift tip vertex by +0.5 m effect Y and tilt normal toward +1 effect X.
    {
        std::vector<float> deltas(4 * 6, 0.0f);
        deltas[3 * 6 + 0] = spec.upHalfM[0];
        deltas[3 * 6 + 1] = spec.upHalfM[1];
        deltas[3 * 6 + 2] = spec.upHalfM[2];
        deltas[3 * 6 + 3] = spec.rightDir[0];
        deltas[3 * 6 + 4] = spec.rightDir[1];
        deltas[3 * 6 + 5] = spec.rightDir[2];
        LIBERAFX_CHECK(host->setPointSetMeshMorphs("mesh:tree", deltas.data(), 4, 1) == Result::Ok);
        const float full = 1.0f;
        LIBERAFX_CHECK(host->setPointSetMeshMorphWeights(sharedName("mesh:tree"), &full, 1) == Result::Ok);
        auto morphed = SpawnableHostTestAccess::mesh(*host, {"mesh:tree"});
        LIBERAFX_CHECK(morphed != nullptr);
        LIBERAFX_CHECK(morphed->read({0, point_set::Domain::Point, 3, 0, 0}, 0, p) == Result::Ok && near3(p, 0, 2.5, 0));
        const double invSqrt2 = 1.0 / std::sqrt(2.0);
        LIBERAFX_CHECK(morphed->read({0, point_set::Domain::Point, 3, 0, 0}, 1, p) == Result::Ok &&
            near3(p, invSqrt2, invSqrt2, 0));
        const float zero = 0.0f;
        LIBERAFX_CHECK(host->setPointSetMeshMorphWeights("mesh:tree", &zero, 1) == Result::Ok);
    }

    // Skeletal pose: bone 0 translates +1 m along host UP.
    {
        const std::uint16_t bones[16] = {};
        float weights[16] = {};
        for (int v = 0; v < 4; ++v) weights[v * 4 + 0] = 1.0f;
        LIBERAFX_CHECK(host->setPointSetMeshSkin("mesh:tree", bones, weights, 4, 1, nullptr, 0) == Result::Ok);
        const float pose[12] = {
            1, 0, 0, spec.upShift1m[0],
            0, 1, 0, spec.upShift1m[1],
            0, 0, 1, spec.upShift1m[2]
        };
        LIBERAFX_CHECK(host->setPointSetMeshPose(sharedName("mesh:tree"), pose, 1) == Result::Ok);
        auto posed = SpawnableHostTestAccess::mesh(*host, {"mesh:tree"});
        LIBERAFX_CHECK(posed != nullptr);
        LIBERAFX_CHECK(posed->read({0, point_set::Domain::Point, 3, 0, 0}, 0, p) == Result::Ok && near3(p, 0, 3, 0));
    }

    // Pivot: points are relative to the mesh's own origin. A tree whose origin is at its middle (1 m below and above)
    // reads -1 and +1 m; the effect is placed where its owner is, never where the mesh's own actor stands.
    {
        auto centred = std::vector<LiberaProceduralModelVertex>(2);
        for (auto lane = 0; lane < 3; ++lane)
        {
            centred[0].position[lane] = -spec.upShift1m[lane];
            centred[1].position[lane] = spec.upShift1m[lane];
        }
        for (auto& v : centred) v.tangent[3] = 1.0f;
        LIBERAFX_CHECK(host->setPointSetMesh("mesh:centred", centred.data(), 2, nullptr, 0) == Result::Ok);
        auto set = SpawnableHostTestAccess::mesh(*host, {"mesh:centred"});
        LIBERAFX_CHECK(set != nullptr);
        LIBERAFX_CHECK(set->read({0, point_set::Domain::Point, 0, 0, 0}, 0, p) == Result::Ok && near3(p, 0, -1, 0));
        LIBERAFX_CHECK(set->read({0, point_set::Domain::Point, 1, 0, 0}, 0, p) == Result::Ok && near3(p, 0, 1, 0));
    }

    // A mesh without points is an empty set, not an error: an engine may have no vertices yet, and then it has no array either.
    LIBERAFX_CHECK(host->setPointSetMesh("mesh:empty", nullptr, 0, nullptr, 0) == Result::Ok);
    {
        auto set = SpawnableHostTestAccess::mesh(*host, {"mesh:empty"});
        LIBERAFX_CHECK(set != nullptr);
        LIBERAFX_CHECK(set->count(point_set::Domain::Point) == 0);
    }

    // Engine Spline: two knots 2 m apart along the host's right, the second with a 0.5 m leave handle, up = the host's
    // forward. In effect space: along +X, handle 0.5 m, the frame's normal = +Z (the up, perpendicular to travel).
    {
        float knots[32] = {};
        for (auto lane = 0; lane < 3; ++lane)
        {
            knots[16 + lane] = 2 * spec.right1m[lane];
            knots[6 + lane] = 0.5f * spec.right1m[lane];
            knots[9 + lane] = spec.forwardDir[lane];
            knots[16 + 9 + lane] = spec.forwardDir[lane];
            knots[13 + lane] = knots[16 + 13 + lane] = 1.0f;
        }
        LIBERAFX_CHECK(host->setPointSetCurve(sharedName("Rail"), 0, 0, false, knots, 2) == Result::Ok);
        auto rail = SpawnableHostTestAccess::mesh(*host, pointSetCurveKey("Rail", 0));
        LIBERAFX_CHECK(rail != nullptr);
        auto frame = point_set::CurveFrame{};
        LIBERAFX_CHECK(rail->curveFrame({0, point_set::Domain::Point, 1, 0, 0}, frame) == Result::Ok);
        LIBERAFX_CHECK(near3(frame.position, 2, 0, 0) && near3(frame.tangent, 1, 0, 0, 1e-3) && near3(frame.normal, 0, 0, 1, 1e-3));
        LIBERAFX_CHECK(near(frame.length, 2, 1e-3));
    }
}

} // namespace point_set_basis_tests_detail
} // namespace liberafx

int main() {
    using namespace liberafx;
    using namespace liberafx::point_set_basis_tests_detail;

    // Unreal: Z-up, cm, left-handed -> axes {2, 3, 1}, 100 cm/m (+X_eff=+Y_ue, +Y_eff=+Z_ue, +Z_eff=+X_ue)
    verifyBasis(EngineTreeSpec{
        CoordinateBasis::unreal(),
        {0, 100, 0},
        {100, 0, 0},
        {0, 0, 200},
        {0, 0, 50},
        {0, 0, 1},
        {0, 1, 0},
        {0, 0, 100},
        {1, 0, 0},
        {0, 0, -1}
    });

    // Unity: Y-up, m, left-handed -> axes {1, 2, 3}, 1 m/m
    verifyBasis(EngineTreeSpec{
        CoordinateBasis::unity(),
        {1, 0, 0},
        {0, 0, 1},
        {0, 2, 0},
        {0, 0.5f, 0},
        {0, 1, 0},
        {1, 0, 0},
        {0, 1, 0},
        {0, 0, 1},
        {0, 0, -1}
    });

    // Godot: Y-up, m, right-handed -> axes {1, 2, -3}, 1 m/m (+Z_eff=-Z_gd)
    verifyBasis(EngineTreeSpec{
        CoordinateBasis::godot(),
        {1, 0, 0},
        {0, 0, -1},
        {0, 2, 0},
        {0, 0.5f, 0},
        {0, 1, 0},
        {1, 0, 0},
        {0, 1, 0},
        {0, 0, -1},
        {0, 0, 1}
    });

    return 0;
}
