// #388: a Point Set that is filled again in its own memory is what a new one is, whatever it held before; a set that a reader
// holds stays as it is; and memory that is not needed any more is given back.
#include "../../Source/PointSets/LbSparePointSets.h"
#include "../TestCheck.h"
#include "liberafx/LiberaFX.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <random>
#include <vector>

namespace spare_point_sets_tests_detail
{
using liberafx::Result;
using liberafx::point_set::Domain;
using liberafx::point_set::Location;
using liberafx::point_set::PointSet;

// Everything a reader sees: the built-in and user columns of every point and primitive, the picks and the GPU words.
auto contents(const PointSet &set) -> std::vector<double>
{
    auto out = std::vector<double>{set.area(), double(set.lines()), double(set.stripCount()), double(set.weighted()), double(set.recolored())};
    for (const auto domain : {Domain::Point, Domain::Primitive})
    {
        out.push_back(set.count(domain));
        for (auto index = 0u; index < set.count(domain); ++index)
        {
            for (auto column = 0u; column < set.attributeCount(); ++column)
            {
                double value[4]{};
                LIBERAFX_CHECK(set.read(Location{0, domain, index, .25f, .5f}, column, value) == Result::Ok);
                out.insert(out.end(), value, value + 4);
            }
            std::uint32_t corners[3]{};
            if (domain == Domain::Primitive) LIBERAFX_CHECK(set.corners(index, corners));
            out.insert(out.end(), corners, corners + 3);
        }
        for (const auto r : {.1, .6, .95})
        {
            auto location = Location{};
            const auto status = set.sample(0, domain, -1, r, .3, .4, location);
            out.insert(out.end(), {double(status), double(location.index), location.u, location.v});
        }
    }
    if (const auto *columns = set.userColumns())
        for (const auto &column : *columns)
        {
            out.push_back(double(column.size()));
            out.insert(out.end(), column.begin(), column.end());
        }
    auto words = std::vector<std::uint32_t>{};
    std::uint32_t header[liberafx::point_set::kLbGpuSetWords]{};
    set.appendGpu(words, 0, header);
    out.insert(out.end(), words.begin(), words.end());
    out.insert(out.end(), std::begin(header), std::end(header));
    return out;
}

struct Model final
{
    std::vector<LiberaProceduralModelVertex> vertices;
    std::vector<std::uint32_t> indices;
    bool lines = false;

    Model(std::mt19937 &random, std::uint32_t points)
    {
        auto value = std::uniform_real_distribution<float>(-3, 3);
        vertices.resize(points);
        for (auto &vertex : vertices)
        {
            for (auto &lane : vertex.position) lane = value(random);
            vertex.normal[1] = 1;
            vertex.color[0] = value(random);
        }
        lines = random() % 2 == 0;
        for (auto k = random() % 2 != 0 && points > 2 ? points : 0u; k > 0; --k)
        {
            const auto a = random() % points, b = random() % points;
            const auto c = lines ? b : static_cast<std::uint32_t>(random() % points);
            indices.insert(indices.end(), {static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b), static_cast<std::uint32_t>(c)});
        }
    }
    auto fill(PointSet &set) const -> Result
    {
        auto view = LiberaProceduralModelView{};
        view.vertices = vertices.data();
        view.vertexCount = static_cast<std::uint32_t>(vertices.size());
        view.indices = indices.data();
        view.indexCount = static_cast<std::uint32_t>(indices.size());
        return set.configure(view, lines);
    }
};

void sameAsNew()
{
    auto random = std::mt19937{7};
    auto spare = liberafx::point_set::SparePointSets{}, moved = liberafx::point_set::SparePointSets{};
    auto held = std::shared_ptr<const PointSet>{};
    auto before = std::vector<double>{};
    for (auto frame = 0; frame < 400; ++frame)
    {
        const auto points = static_cast<std::uint32_t>(random() % 40);
        const auto model = Model(random, points);
        auto fresh = PointSet{};
        auto used = spare.take();
        LIBERAFX_CHECK(model.fill(fresh) == Result::Ok && model.fill(*used) == Result::Ok);
        const auto columns = random() % 3;
        if (columns != 0)
        {
            auto user = std::vector<std::vector<float>>(columns);
            for (auto column = std::size_t{}; column < columns; ++column) user[column].assign(points * std::size_t{4}, float(frame + column));
            LIBERAFX_CHECK(fresh.setUserColumns(user) == Result::Ok && used->setUserColumns(user) == Result::Ok);
        }
        if (random() % 3 == 0)
        {
            const auto weighting = liberafx::point_set::Weighting{};
            LIBERAFX_CHECK(fresh.weight(weighting) == used->weight(weighting));
        }
        LIBERAFX_CHECK(contents(fresh) == contents(*used));

        // The same set with other positions and a column of its own, as Constrain Points makes it.
        auto xyz = std::vector<float>(points * std::size_t{3});
        for (auto &lane : xyz) lane = float(random() % 100) / 7;
        auto copy = PointSet(*used);
        auto written = moved.take();
        const auto own = columns != 0 && points != 0;
        LIBERAFX_CHECK(copy.reposition(xyz.data(), points) == Result::Ok);
        LIBERAFX_CHECK(written->configureMoved(*used, xyz.data(), points, own) == Result::Ok);
        if (own)
        {
            const auto values = std::vector<float>(points * std::size_t{4}, 2.5f);
            LIBERAFX_CHECK(copy.writeUserColumn(0, values.data()) == Result::Ok && written->writeUserColumn(0, values.data()) == Result::Ok);
        }
        LIBERAFX_CHECK(contents(copy) == contents(*written));
        LIBERAFX_CHECK(contents(fresh) == contents(*used)); // what it was made from did not change

        // A reader that keeps a set for some frames still reads the same.
        if (held) LIBERAFX_CHECK(contents(*held) == before);
        if (frame % 5 == 0)
        {
            held = frame % 10 == 0 ? std::shared_ptr<const PointSet>(used) : std::shared_ptr<const PointSet>(written);
            before = contents(*held);
        }
    }
}

void refused()
{
    auto random = std::mt19937{3};
    auto model = Model(random, 5);
    auto spare = liberafx::point_set::SparePointSets{};
    auto set = spare.take();
    LIBERAFX_CHECK(model.fill(*set) == Result::Ok);
    const auto from = PointSet(*set);
    model.vertices[4].position[1] = NAN;
    set->reuse();
    LIBERAFX_CHECK(model.fill(*set) == Result::NonFinite && set->count(Domain::Point) == 0 && set->attributeCount() == PointSet{}.attributeCount());
    float xyz[15]{};
    xyz[14] = INFINITY;
    LIBERAFX_CHECK(set->configureMoved(from, xyz, 5, false) == Result::NonFinite);
    LIBERAFX_CHECK(set->configureMoved(from, xyz, 4, false) == Result::InvalidArgument);
    model.vertices[4].position[1] = 1;
    LIBERAFX_CHECK(model.fill(*set) == Result::Ok && contents(*set) != contents(from));
}

void keepsAndGivesBack()
{
    auto random = std::mt19937{5};
    const auto large = Model(random, 4000), small = Model(random, 10);
    auto spare = liberafx::point_set::SparePointSets{};
    auto current = std::shared_ptr<const PointSet>{};
    const auto advance = [&](const Model &model) {
        auto set = spare.take();
        LIBERAFX_CHECK(model.fill(*set) == Result::Ok);
        current = std::move(set);
    };
    for (auto frame = 0; frame < 4; ++frame) advance(large);
    const auto *const first = current.get();
    advance(large);
    LIBERAFX_CHECK(current.get() != first && current->keptPoints() >= 4000);
    advance(large);
    LIBERAFX_CHECK(current.get() == first); // two sets, in turn
    for (auto frame = 0; frame < 100; ++frame) advance(small);
    LIBERAFX_CHECK(current->keptPoints() >= 4000);
    for (auto frame = 0; frame < 300; ++frame) advance(small);
    LIBERAFX_CHECK(current->keptPoints() < 100);
    advance(small);
    LIBERAFX_CHECK(current->keptPoints() < 100);
}
} // namespace spare_point_sets_tests_detail

auto main() -> int
{
    using namespace spare_point_sets_tests_detail;
    sameAsNew();
    refused();
    keepsAndGivesBack();
    std::cout << "Point Sets that are filled again passed.\n";
    return 0;
}
