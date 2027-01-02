#include "../../Source/Fields/LbWorldField.h"
#include "../../Source/Fields/LbWorldFieldSdf.h"
#include "../TestCheck.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

// SDF Field (#111, docs/design/sdf.md): shapes and operations, the baked grid, normals, force modes, the
// effect's matrix, and the GPU pack layout.
namespace wf = liberafx::world_field;

namespace
{
bool near(double a, double b, double tolerance = 1e-6) { return std::abs(a - b) <= tolerance; }

float asFloat(std::uint32_t u)
{
    float f;
    std::memcpy(&f, &u, sizeof f);
    return f;
}

wf::SdfShape shape(wf::SdfPrimitive primitive, double x, double y, double z, double sx, double sy = 0, double sz = 0,
                   wf::SdfOp op = wf::SdfOp::Union, double smooth = 0)
{
    auto s = wf::SdfShape{};
    s.primitive = primitive;
    s.op = op;
    s.smooth = smooth;
    s.center = {x, y, z};
    s.size = {sx, sy, sz};
    return s;
}

wf::Definition sdf(std::vector<wf::SdfShape> shapes, wf::SdfForce force = wf::SdfForce::Repel, double radius = 2)
{
    auto definition = wf::Definition{};
    definition.kind = wf::Kind::Sdf;
    definition.radius = radius;
    definition.strength = 3;
    definition.sdfForce = force;
    definition.sdfShapes = std::move(shapes);
    return definition;
}

struct Bound
{
    wf::Frame frame;
    std::vector<wf::Definition> definitions;
    const wf::View *view = nullptr;
    explicit Bound(std::vector<wf::Definition> list, const wf::Matrix &world = wf::kLbIdentity) : definitions(std::move(list))
    {
        view = frame.bind(this, 1, definitions, world);
    }
    wf::Sample at(double x, double y, double z, std::size_t field = 0) const
    {
        const double p[3] = {x, y, z};
        return wf::sample(*view, field, p);
    }
};
} // namespace

int main()
{
    using P = wf::SdfPrimitive;
    // Sphere: signed distance, outward normal, nearest point, influence and Repel force.
    {
        Bound b({sdf({shape(P::Sphere, 0, 0, 0, 1)})});
        auto s = b.at(2, 0, 0);
        LIBERAFX_CHECK(near(s.distance, 1) && s.inside == 0 && near(s.direction[0], 1) && near(s.nearest[0], 1));
        LIBERAFX_CHECK(near(s.influence, 0.5) && s.count == 1 && near(s.force[0], 3 * 0.5));
        s = b.at(0, 0.5, 0);
        LIBERAFX_CHECK(near(s.distance, -0.5) && s.inside == 1 && near(s.direction[1], 1) && near(s.influence, 1) && near(s.nearest[1], 1));
        s = b.at(10, 0, 0);
        LIBERAFX_CHECK(near(s.distance, 9) && s.influence == 0 && s.count == 0 && s.force[0] == 0);
    }
    // Box, capsule, torus, plane.
    {
        LIBERAFX_CHECK(near(Bound({sdf({shape(P::Box, 0, 0, 0, 1, 2, 3)})}).at(0, 0, 5).distance, 2));
        LIBERAFX_CHECK(near(Bound({sdf({shape(P::Box, 0, 0, 0, 1, 1, 1)})}).at(2, 2, 1).distance, std::sqrt(2.0)));
        LIBERAFX_CHECK(near(Bound({sdf({shape(P::Box, 0, 0, 0, 1, 1, 1)})}).at(0.5, 0, 0).distance, -0.5));
        LIBERAFX_CHECK(near(Bound({sdf({shape(P::Capsule, 0, 0, 0, 0.5, 2)})}).at(0, 4, 0).distance, 1.5));
        LIBERAFX_CHECK(near(Bound({sdf({shape(P::Capsule, 0, 0, 0, 0.5, 2)})}).at(2, 1, 0).distance, 1.5));
        LIBERAFX_CHECK(near(Bound({sdf({shape(P::Torus, 0, 0, 0, 2, 0.5)})}).at(2, 1, 0).distance, 0.5));
        LIBERAFX_CHECK(near(Bound({sdf({shape(P::Torus, 0, 0, 0, 2, 0.5)})}).at(0, 0, 0).distance, 1.5));
        const auto plane = Bound({sdf({shape(P::Plane, 0, 1, 0, 0)})}).at(3, 4, 5);
        LIBERAFX_CHECK(near(plane.distance, 3) && near(plane.direction[1], 1));
    }
    // A rotated box: 90 degrees about Z turns its long X axis to Y.
    {
        auto box = shape(P::Box, 0, 0, 0, 3, 1, 1);
        box.rotation = {0, 0, std::sqrt(0.5), std::sqrt(0.5)};
        Bound b({sdf({box})});
        LIBERAFX_CHECK(near(b.at(0, 4, 0).distance, 1) && near(b.at(4, 0, 0).distance, 3));
    }
    // Operations: union, subtract, intersect, smooth union.
    {
        auto a = shape(P::Sphere, -1, 0, 0, 1), c = shape(P::Sphere, 1, 0, 0, 1);
        LIBERAFX_CHECK(near(Bound({sdf({a, c})}).at(3, 0, 0).distance, 1));
        auto cut = c;
        cut.op = wf::SdfOp::Subtract;
        LIBERAFX_CHECK(near(Bound({sdf({a, cut})}).at(-0.5, 0, 0).distance, -0.5) && Bound({sdf({a, cut})}).at(0.2, 0, 0).distance > 0);
        auto both = c;
        both.op = wf::SdfOp::Intersect;
        LIBERAFX_CHECK(near(Bound({sdf({a, both})}).at(0, 0, 0).distance, 0));
        auto smooth = c;
        smooth.op = wf::SdfOp::SmoothUnion;
        smooth.smooth = 0.5;
        // At the midpoint both are 0: smooth union digs in by k/4.
        LIBERAFX_CHECK(near(Bound({sdf({a, smooth})}).at(0, 0, 0).distance, -0.125));
        smooth.smooth = 0; // no blend radius: a hard union
        LIBERAFX_CHECK(near(Bound({sdf({a, smooth})}).at(0, 0, 0).distance, 0));
    }
    // Force modes: Attract holds at hover, Flow runs along the surface, None reads only.
    {
        auto attract = sdf({shape(P::Sphere, 0, 0, 0, 1)}, wf::SdfForce::Attract, 4);
        attract.hover = 0.5;
        Bound b({attract});
        auto s = b.at(3, 0, 0); // d = 2: pulled in by (2 - 0.5) / 4 × influence 0.5 × strength 3
        LIBERAFX_CHECK(near(s.force[0], -1.5 / 4 * 0.5 * 3));
        LIBERAFX_CHECK(near(b.at(1.5, 0, 0).force[0], 0)); // at hover: still
        auto flow = sdf({shape(P::Plane, 0, 0, 0, 0)}, wf::SdfForce::Flow);
        flow.direction = {1, 1, 0};
        s = Bound({flow}).at(0, 1, 0);
        LIBERAFX_CHECK(near(s.force[0], 3 * 0.5) && near(s.force[1], 0));
        s = Bound({sdf({shape(P::Sphere, 0, 0, 0, 1)}, wf::SdfForce::None)}).at(1.5, 0, 0);
        LIBERAFX_CHECK(s.force[0] == 0 && near(s.distance, 0.5));
    }
    // Offset and the effect's matrix: the Field moves and scales with the effect.
    {
        auto moved = sdf({shape(P::Sphere, 0, 0, 0, 1)});
        moved.offset = {5, 0, 0};
        LIBERAFX_CHECK(near(Bound({moved}).at(7, 0, 0).distance, 1));
        wf::Matrix world = {2, 0, 0, 10, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1}; // scale 2, then +10 on X
        Bound scaled({sdf({shape(P::Sphere, 0, 0, 0, 1)})}, world);
        // Samples take effect-space positions: effect (2, 0, 0) is world (14, 0, 0); the sphere is radius 2 in world.
        auto s = scaled.at(2, 0, 0);
        LIBERAFX_CHECK(near(s.distance, 2) && near(s.direction[0], 1) && near(s.nearest[0], 1));
    }
    // Baked grid: a sphere baked into 32³ cells over a 4 m box, read inside and outside the box.
    {
        auto data = std::make_shared<liberafx::bake::Data>();
        auto &h = data->header;
        h.kind = liberafx::bake::Kind::Sdf;
        h.channels = 1;
        h.dims = {32, 32, 32};
        h.boxMin = {-2, -2, -2};
        h.boxSize = {4, 4, 4};
        const auto ball = std::vector<wf::SdfShape>{shape(P::Sphere, 0, 0, 0, 1)};
        data->values.resize(32 * 32 * 32);
        for (auto z = 0; z < 32; ++z)
            for (auto y = 0; y < 32; ++y)
                for (auto x = 0; x < 32; ++x)
                {
                    const double q[3] = {-2 + (x + 0.5) / 8, -2 + (y + 0.5) / 8, -2 + (z + 0.5) / 8};
                    data->values[static_cast<std::size_t>((z * 32 + y) * 32 + x)] = static_cast<float>(wf::detail::sdfShapesDistance(ball, q));
                }
        auto cells = shape(P::Grid, 0, 0, 0, 0);
        cells.grid = data;
        Bound b({sdf({cells})});
        auto s = b.at(1.5, 0, 0);
        LIBERAFX_CHECK(near(s.distance, 0.5, 0.02) && near(s.direction[0], 1, 0.01));
        s = b.at(5, 0, 0); // outside the box: the edge value plus the gap
        LIBERAFX_CHECK(near(s.distance, 4, 0.05));
        // GPU pack: words 1 the normal's step, 4 shape count, 5 data offset; data = 12 matrix floats, the shape. The grid stands before it.
        std::vector<std::uint32_t> words;
        wf::pack(*b.view, words);
        const auto base = wf::kLbPackHeaderWords;
        LIBERAFX_CHECK(words[base] == 9 && asFloat(words[base + 1]) == 0.0625f && words[base + 4] == 1);
        const auto data0 = words[base + 5];
        const auto grid0 = base + wf::kLbPackFieldWords + 2;
        LIBERAFX_CHECK(asFloat(words[data0]) == 1 && asFloat(words[data0 + 13]) == 5 && words[data0 + 15] == grid0);
        LIBERAFX_CHECK(asFloat(words[grid0]) == -2 && asFloat(words[grid0 + 3]) == 0.125f && asFloat(words[grid0 + 4]) == 32 &&
               data0 == grid0 + 8 + 32 * 32 * 32 && words.size() == data0 + 12 + 16);
        // #513 a grid is a shape: it moves and turns as one, and a formula cuts it. The ball of the grid stands at x = 3 now.
        cells.center = {3, 0, 0};
        cells.rotation = {0, 0, std::sqrt(0.5), std::sqrt(0.5)};
        LIBERAFX_CHECK(near(Bound({sdf({cells})}).at(4.5, 0, 0).distance, 0.5, 0.02) && near(Bound({sdf({cells})}).at(3, 1.5, 0).direction[1], 1, 0.01));
        Bound cut({sdf({cells, shape(P::Box, 4, 0, 0, 1, 2, 2, wf::SdfOp::Subtract)})});
        LIBERAFX_CHECK(cut.at(3.5, 0, 0).distance > 0.45 && near(cut.at(2.5, 0, 0).distance, -0.5, 0.02));
        // Two grids, each with its own place in the words.
        auto second = cells;
        second.center = {-3, 0, 0};
        Bound two({sdf({cells, second})});
        LIBERAFX_CHECK(near(two.at(-4.5, 0, 0).distance, 0.5, 0.02) && near(two.at(4.5, 0, 0).distance, 0.5, 0.02));
        wf::pack(*two.view, words);
        const auto shapes = words[base + 5] + 12;
        LIBERAFX_CHECK(words[shapes + 3] == grid0 && words[shapes + 16 + 3] == grid0 + 8 + 32 * 32 * 32);
        // What never changes is sent once: it keeps its place and its key while the shapes move and another Field grows, and is not written again.
        namespace pack = liberafx::world_field_pack;
        const auto still = pack::stillWords(words.data(), words.size());
        LIBERAFX_CHECK(still.at == base + wf::kLbPackFieldWords && still.count == 2 + 2 * (8 + 32 * 32 * 32) && !(still == pack::StillWords{}));
        cells.center = {7, 0, 0};
        Bound moved({sdf({cells, second})});
        auto fresh = std::vector<std::uint32_t>{};
        wf::pack(*moved.view, fresh);
        words[grid0 + 8] ^= 1u; // a mark: the next call leaves it
        wf::pack(*moved.view, words);
        LIBERAFX_CHECK(pack::stillWords(words.data(), words.size()) == still && words[grid0 + 8] == (fresh[grid0 + 8] ^ 1u));
        words[grid0 + 8] ^= 1u;
        LIBERAFX_CHECK(words == fresh && words[0] == wf::kLbPackMagic && (words[1] & pack::kLbFieldCountMask) == 1);
        pack::hideFields(words.data(), words.size()); // no Field is there, and the words are still found
        LIBERAFX_CHECK((words[1] & pack::kLbFieldCountMask) == 0 && pack::stillWords(words.data(), words.size()) == still);
        // Another content, or a Field more before it: all is sent again. The key is made when a package is read.
        cells.gridKey = wf::detail::sdfGridKey(*data) + 1;
        wf::pack(*Bound({sdf({cells, second})}).view, words);
        LIBERAFX_CHECK(!(pack::stillWords(words.data(), words.size()) == still));
        auto other = *data;
        other.values[5] += 1;
        LIBERAFX_CHECK(wf::detail::sdfGridKey(other) != wf::detail::sdfGridKey(*data));
        wf::pack(*Bound({sdf({shape(P::Sphere, 0, 0, 0, 1)})}).view, words);
        LIBERAFX_CHECK(words[1] == 1 && pack::stillWords(words.data(), words.size()) == pack::StillWords{});
    }
    // GPU pack of shapes: 16 floats each after the matrix.
    {
        auto definition = sdf({shape(P::Box, 1, 2, 3, 0.5, 0.6, 0.7, wf::SdfOp::Union, 0), shape(P::Torus, 0, 0, 0, 2, 0.5, 0, wf::SdfOp::SmoothSubtract, 0.25)},
            wf::SdfForce::Flow);
        definition.hover = 0.75;
        Bound b({definition});
        std::vector<std::uint32_t> words;
        wf::pack(*b.view, words);
        const auto base = wf::kLbPackHeaderWords;
        LIBERAFX_CHECK(asFloat(words[base + 1]) == 1e-3f && words[base + 4] == 2 && words[base + 6] == 2 && asFloat(words[base + 7]) == 0.75f &&
               asFloat(words[base + 11]) == 1);
        const auto shapes = words[base + 5] + 12;
        LIBERAFX_CHECK(asFloat(words[shapes + 1]) == 1 && asFloat(words[shapes + 4]) == 1 && asFloat(words[shapes + 14]) == 0.7f);
        LIBERAFX_CHECK(asFloat(words[shapes + 16]) == 4 && asFloat(words[shapes + 17]) == 3 && asFloat(words[shapes + 18]) == 0.25f &&
               asFloat(words[shapes + 27]) == 1);
        LIBERAFX_CHECK(words.size() == shapes + 32);
    }
    std::puts("World Field SDF: shapes, operations, rotation, force modes, matrix, baked grid and GPU pack passed.");
    return 0;
}
