#include "../../Source/Package/LbBake.h"
#include "liberafx/engine/PointSets/LbPointSet.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using liberafx::Result;
using namespace liberafx::bake;

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

Header sequence()
{
    auto h = Header{};
    h.kind = Kind::FieldSequence;
    h.channels = 3;
    h.dims = {4, 2, 2};
    h.frames = 3;
    h.frameRate = 30;
    h.semantics = {1, 0, 0, 0};
    h.boxMin = {-1, -0.5, -0.5};
    h.boxSize = {2, 1, 1};
    h.sourceHash[0] = 0xab;
    return h;
}
} // namespace

int main()
{
    try
    {
        auto h = sequence();
        auto values = std::vector<float>(h.valuesPerFrame() * h.frames);
        for (std::size_t i = 0; i < values.size(); ++i) values[i] = static_cast<float>(i) * 0.25f;
        auto bytes = std::vector<std::uint8_t>{};
        require(write(h, values.data(), values.size(), bytes) == Result::Ok, "write");
        require(bytes.size() == kLbHeaderBytes + values.size() * 4, "size");
        auto data = Data{};
        require(read(bytes.data(), bytes.size(), data) == Result::Ok, "read");
        require(data.header.dims[0] == 4 && data.header.frames == 3 && data.header.sourceHash[0] == 0xab &&
                data.header.boxSize[0] == 2 && data.values == values, "round trip");
        require(data.frame(2)[0] == values[2 * h.valuesPerFrame()], "frame pointer");

        // Malformed input is refused.
        auto broken = bytes;
        broken[0] = 'X';
        require(read(broken.data(), broken.size(), data) == Result::InvalidBinary, "magic");
        broken = bytes;
        broken.pop_back();
        require(read(broken.data(), broken.size(), data) == Result::InvalidBinary, "truncated");
        broken = bytes;
        broken[20] = 0; broken[21] = 2; // dims.x = 512
        require(read(broken.data(), broken.size(), data) == Result::InvalidBinary, "axis limit");
        auto bad = h;
        bad.frameRate = 0;
        require(write(bad, values.data(), values.size(), bytes) == Result::InvalidArgument, "multi-frame needs a rate");
        values[1] = std::nanf("");
        require(write(h, values.data(), values.size(), bytes) == Result::InvalidArgument, "finite values");

        // Frame selection: hold vs loop, linear blend.
        std::uint32_t a, b;
        double t;
        frameAt(h, 1.0 / 60, a, b, t);
        require(a == 0 && b == 1 && std::abs(t - 0.5) < 1e-9, "blend inside");
        frameAt(h, 10, a, b, t);
        require(a == 2 && b == 2 && t == 0, "hold the last frame");
        h.loop = true;
        frameAt(h, 3.5 / 30, a, b, t);
        require(a == 0 && b == 1 && std::abs(t - 0.5) < 1e-9, "loop wraps");
        frameAt(h, 2.5 / 30, a, b, t);
        require(a == 2 && b == 0, "loop blends back to the first frame");
        // #110 Point Set: 12 floats a point and the primitives after the payload; freeze and thaw round trip.
        {
            std::vector<float> points{0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0,
                                      1, 0, 0, 0, 0, 1, 0, 1, 0, 1, 1, 0,
                                      0, 1, 0, 0, 0, 1, 0, 0, 1, 1, 0, 1};
            std::vector<std::uint32_t> tri{0, 1, 2};
            auto ph = Header{};
            ph.boxSize = {1, 1, 0};
            require(writePoints(ph, points.data(), points.size(), Primitive::Triangles, tri.data(), tri.size(), bytes) == Result::Ok,
                "write points");
            auto pd = Data{};
            require(read(bytes.data(), bytes.size(), pd) == Result::Ok && pd.header.kind == Kind::PointSet &&
                pd.header.dims[0] == 3 && pd.primitive == Primitive::Triangles && pd.indices == tri && pd.values == points,
                "read points back");
            auto cut = bytes;
            cut.pop_back();
            require(read(cut.data(), cut.size(), pd) == Result::InvalidBinary, "a cut index block is refused");
            std::vector<std::uint32_t> far{0, 1, 3};
            require(writePoints(ph, points.data(), points.size(), Primitive::Triangles, far.data(), far.size(), bytes) ==
                Result::InvalidArgument, "an index past the points is refused");
            // #116: named columns after the primitives.
            auto columns = std::vector<PointColumn>{{"Letter", 1, {0, 1, 2}}, {"Place", 2, {0, 0, 1, 0, 0, 1}}};
            const auto writeColumns = [&] {
                return writePoints(ph, points.data(), points.size(), Primitive::Triangles, tri.data(), tri.size(), bytes, columns);
            };
            require(writeColumns() == Result::Ok, "write columns");
            require(read(bytes.data(), bytes.size(), pd) == Result::Ok && pd.columns.size() == 2 && pd.columns[0].name == "Letter" &&
                pd.columns[0].values == columns[0].values && pd.columns[1].width == 2 && pd.columns[1].values == columns[1].values,
                "read columns back");
            const auto start = bytes.size() - (4 + 4 + 6 + 4 + 12 + 4 + 5 + 4 + 24); // the column count
            for (auto size = start; size < bytes.size(); ++size)
                require(read(bytes.data(), size, pd) == Result::InvalidBinary, "a column block cut anywhere is refused");
            const auto damaged = [&](std::size_t at, std::uint8_t value) {
                auto copy = bytes;
                copy[at] = value;
                return read(copy.data(), copy.size(), pd) == Result::InvalidBinary;
            };
            require(damaged(start, 1) && damaged(start, 3) && damaged(start, 17) && damaged(start + 3, 0x7f), "a wrong column count is refused");
            require(damaged(start + 4, 0) && damaged(start + 4, 65) && damaged(start + 7, 0xff), "a wrong name length is refused");
            require(damaged(start + 8, '1') && damaged(start + 8, 0), "a name that is no attribute name is refused");
            require(damaged(start + 14, 0) && damaged(start + 14, 4) && damaged(start + 14, 5) && damaged(start + 17, 0x40),
                "a wrong width is refused");
            require(damaged(start + 21, 0x7f) == false && damaged(start + 21, 0xff) == false, "large finite values are kept");
            {
                // #356: as many columns as one wants.
                const auto two = columns;
                for (auto index = 0; index < 40; ++index) columns.push_back({"More" + std::to_string(index), 1, {1, 2, static_cast<float>(index)}});
                require(writeColumns() == Result::Ok && read(bytes.data(), bytes.size(), pd) == Result::Ok && pd.columns.size() == 42 &&
                    pd.columns[41].values[2] == 39, "42 columns");
                columns = two;
            }
            columns[1].name = "Letter";
            require(writeColumns() == Result::InvalidArgument, "two columns of one name are refused");
            columns[1].name = "Place";
            columns[1].values.pop_back();
            require(writeColumns() == Result::InvalidArgument, "a column has a value for every point");
            auto set = liberafx::point_set::PointSet{};
            require(liberafx::point_set::thaw(points.data(), 3, tri.data(), 3, 2, set) == Result::Ok &&
                set.count(liberafx::point_set::Domain::Primitive) == 1 && std::abs(set.area() - 0.5) < 1e-9, "thaw a triangle");
            std::vector<float> again;
            std::vector<std::uint32_t> corners;
            std::uint8_t primitive = 9;
            require(liberafx::point_set::freeze(set, again, corners, primitive) == Result::Ok && primitive == 2 &&
                corners == tri && again == points, "freeze gives the same data back");
            std::vector<std::uint32_t> line{0, 2};
            require(liberafx::point_set::thaw(points.data(), 3, line.data(), 2, 1, set) == Result::Ok && set.lines() &&
                liberafx::point_set::freeze(set, again, corners, primitive) == Result::Ok && primitive == 1 && corners == line,
                "lines round trip as pairs");
        }
        std::cout << "Bake container tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
