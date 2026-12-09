#include "liberafx/LbBake.h"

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
        require(bytes.size() == kHeaderBytes + values.size() * 4, "size");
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
        std::cout << "Bake container tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
