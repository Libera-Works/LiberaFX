// #409: the Age and Life a GPU ribbon's Render Graph reads (RibbonStripLength.lsl, compiled as C++ by
// tests/cmake/ribbon.cmake). One walk per strip must give what a walk by every point gave, to the last bit, and its cost
// must grow with the strip's length, not with the square of it.
#include "../../TestCheck.h"
#include "../../../Source/Math/LbFloatPolicy.h"
#include "LbLslCpp.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace strip_length_test
{
using namespace liberafx::gpu_reference;
std::vector<float4> Points;
std::vector<float> Outputs;
std::size_t reads = 0;

template <class T>
T load(const std::vector<T>& resource, std::size_t index)
{
    ++reads;
    return resource.at(index);
}
float distance(const float3& a, const float3& b)
{
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z);
}
#define LIBERA_LOOP
#define LIBERA_LOAD(resource, index) load(resource, index)
#define LIBERA_STORE(resource, index, value) (resource.at(index) = (value))
#include "RibbonStripLength.lsl.inl"
#undef LIBERA_LOOP
#undef LIBERA_LOAD
#undef LIBERA_STORE

constexpr auto stride = 12u;

void place(const std::vector<float3>& strip, uint before)
{
    Points.assign((before + strip.size()) * 3, float4(9.0f, 9.0f, 9.0f, 9.0f));
    for (std::size_t i = 0; i < strip.size(); ++i) Points[(before + i) * 3] = float4(strip[i].x, strip[i].y, strip[i].z, 1.0f);
    Outputs.assign((before + strip.size()) * stride, -7.0f);
    reads = 0;
}

// The rule as every point worked it out for itself.
void expected(uint i, uint first, uint last, bool closed, float& age, float& life)
{
    const auto self = closed && i == last ? first : i;
    float total = 0.0f, before = 0.0f;
    for (auto k = first + 1u; k <= last; ++k)
    {
        const auto& a = Points[(k - 1u) * 3u];
        const auto& b = Points[k * 3u];
        const auto step = distance(float3(a.x, a.y, a.z), float3(b.x, b.y, b.z));
        total += step;
        if (k <= self) before += step;
    }
    age = total > 0.0f ? total - before : (last > first ? 1.0f - float(self - first) / float(last - first) : 0.0f);
    life = total > 0.0f ? total : 1.0f;
}

void check(const std::vector<float3>& strip, bool closed)
{
    const auto first = 5u; // other strips' points lie before it
    const auto last = first + static_cast<uint>(strip.size()) - 1u;
    place(strip, first);
    LiberaRibbonStoreLengths(first, last, closed, stride);
    LIBERAFX_CHECK(reads <= strip.size() * 4 + 1); // two walks of two reads a link
    for (auto i = first; i <= last; ++i)
    {
        float age = 0, life = 0;
        expected(i, first, last, closed, age, life);
        LIBERAFX_CHECK(std::memcmp(&Outputs[i * stride], &age, sizeof age) == 0);
        LIBERAFX_CHECK(std::memcmp(&Outputs[i * stride + 1u], &life, sizeof life) == 0);
        LIBERAFX_CHECK(Outputs[i * stride + 2u] == -7.0f); // nothing else of the row
    }
    LIBERAFX_CHECK(Outputs[(first - 1u) * stride] == -7.0f);
}
}

int main()
{
    using namespace strip_length_test;
    check({float3(1, 2, 3)}, false);
    check({float3(0, 0, 0), float3(0, 3, 4)}, false);
    check({float3(1, 1, 1), float3(1, 1, 1), float3(1, 1, 1)}, false); // no length: the point's place
    check({float3(1, 1, 1), float3(1, 1, 1), float3(1, 1, 1)}, true);
    check({float3(0, 0, 0), float3(1, 0, 0), float3(1, 1, 0), float3(0, 0, 0)}, true);
    auto curve = std::vector<float3>{};
    for (auto i = 0; i < 1000; ++i)
        curve.push_back(float3(std::sin(float(i) * 0.13f) * 3.0f, float(i) * 0.01f, std::cos(float(i) * 0.07f)));
    check(curve, false);
    curve.push_back(curve.front());
    check(curve, true);
    std::puts("ribbon strip length: OK");
    return 0;
}
