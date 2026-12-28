// #150: the size of the fake lights' sum (LbFakeLight.h), and the numbers of a fake light, run as C++ from the shader's text
// (Core/Shared/Shaders/FakeLight/FakeLightMath.lsl) beside Core's own falloff.

#include "../TestCheck.h"
#include "../../Source/Gpu/LbLslCpp.h"
#include "liberafx/engine/Renderer/LbFakeLight.h"
#include "liberafx/engine/Renderer/LbLights.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace liberafx::gpu_reference
{
inline float3 max(const float3& a, const float3& b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)}; }
#include "FakeLightMath.lsl.inl"
}

namespace fake_light_tests
{
using namespace liberafx;
using draw::fakeLightStep;

void fixedSizes()
{
    // The nearest whole step; between two equally near ones the larger sum.
    LIBERAFX_CHECK(fakeLightStep(1, 1920, 1080, 0) == 1 && fakeLightStep(7, 1920, 1080, 0) == 1);
    LIBERAFX_CHECK(fakeLightStep(0.5, 1920, 1080, 0) == 2 && fakeLightStep(0.75, 1920, 1080, 0) == 1 && fakeLightStep(0.74, 1920, 1080, 0) == 2);
    LIBERAFX_CHECK(fakeLightStep(0.33, 1920, 1080, 0) == 3 && fakeLightStep(0.25, 1920, 1080, 0) == 4 && fakeLightStep(0.01, 64, 64, 1) == 4);
    LIBERAFX_CHECK(fakeLightStep(-0.5, 1920, 1080, 2) == 0 && fakeLightStep(std::nan(""), 1920, 1080, 2) == 0);
    LIBERAFX_CHECK(fakeLightStep(std::numeric_limits<double>::infinity(), 1920, 1080, 2) == 0);
}

void automaticSizes()
{
    // The table of docs/design/light-renderer.md section 7.6.
    struct { std::uint32_t width, height, step; } const views[] = {{256, 256, 1}, {640, 360, 1}, {960, 540, 2}, {1280, 720, 2}, {1920, 540, 2},
        {1920, 1080, 2}, {1080, 1920, 2}, {2560, 1440, 3}, {3840, 2160, 4}, {7680, 4320, 4}, {0, 0, 1}};
    for (const auto& view : views) LIBERAFX_CHECK(fakeLightStep(0, view.width, view.height, 0) == view.step);
    // A render size that goes over a limit and back: 1/2 becomes 1/3 above 1404 lines, and 1/2 again below 1296.
    const auto at = [](std::uint32_t lines, std::uint32_t previous) { return fakeLightStep(0, lines * 16 / 9, lines, previous); };
    LIBERAFX_CHECK(at(1390, 2) == 2 && at(1420, 2) == 3 && at(1310, 3) == 3 && at(1280, 3) == 2);
    LIBERAFX_CHECK(at(1390, 0) == 3 && at(2160, 1) == 4 && at(300, 4) == 1);
    LIBERAFX_CHECK(at(400, 1) == 1 && at(420, 1) == 2 && at(320, 2) == 2 && at(300, 2) == 1);
}

// What lies behind the camera is no light, whatever the projection; and a camera has a limit.
void rows()
{
    const auto toCamera = std::array<double, 12>{1, 0, 0, -10, 0, 1, 0, 0, 0, 0, 1, 5}; // the camera stands at (10, 0, -5)
    const auto at = [](double x, double z) {
        auto light = draw::Light{};
        light.position = {x, 1, z};
        light.radius = 3;
        light.color = {1, 0.5f, 0};
        return light;
    };
    const draw::Light lights[]{at(12, 0), at(12, -7.5), at(12, -8), at(12, -20)}; // 5 in front, 2.5 behind but within 3, on the edge, behind
    auto rows = std::vector<float>{};
    auto limit = false;
    draw::addFakeLights(lights, 4, toCamera, 100, rows, limit);
    LIBERAFX_CHECK(rows.size() == 16 && !limit);
    LIBERAFX_CHECK(rows[0] == 2 && rows[1] == 1 && rows[2] == 5 && rows[3] == 3 && rows[4] == 10000 && rows[5] == 5000 && rows[7] == 20);
    LIBERAFX_CHECK(rows[10] == -2.5f);
    draw::addFakeLights(lights, 1, toCamera, 1, rows, limit); // of an effect with other units: the light brings its own nearest distance
    LIBERAFX_CHECK(rows.size() == 24 && rows[7] == 20 && rows[23] == 0.2f);
    rows.resize(16);
    const auto many = std::vector<draw::Light>(draw::kLbMaxCameraLights, at(12, 0));
    draw::addFakeLights(many.data(), many.size() - 2, toCamera, 1, rows, limit);
    LIBERAFX_CHECK(rows.size() == std::size_t{draw::kLbMaxCameraLights} * 8 && !limit);
    draw::addFakeLights(lights + 3, 1, toCamera, 1, rows, limit); // behind the camera: nothing is lost
    LIBERAFX_CHECK(!limit && !draw::fakeLightNotice(limit));
    draw::addFakeLights(lights, 1, toCamera, 1, rows, limit);
    LIBERAFX_CHECK(rows.size() == std::size_t{draw::kLbMaxCameraLights} * 8 && limit);
    limit = false;
    LIBERAFX_CHECK(draw::fakeLightRoom(10, 65526, limit) == 65536 && !limit);
    LIBERAFX_CHECK(draw::fakeLightRoom(10, 5000000000ull, limit) == 65536 && limit);
    LIBERAFX_CHECK(draw::fakeLightNotice(limit) && !draw::fakeLightNotice(limit)); // once
}

// A point goes through the camera and comes back: the constants undo each kind of projection.
void constants()
{
    for (const auto orthographic : {false, true})
        for (const auto flipped : {false, true})
            for (const auto reversed : {false, true})
            {
                auto view = draw::FakeLightView{};
                view.width = 1919;
                view.height = 1080;
                view.step = 2;
                view.orthographic = orthographic;
                view.flipped = flipped;
                view.scale = {1.2, 2.1};
                view.shift = {0.1, -0.2};
                const auto near = 0.5, far = 200.0;
                const auto first = reversed ? far : near, last = reversed ? near : far; // the distances of depth 0 and 1
                if (orthographic) view.depth = {first / (first - last), 1 / (last - first)};
                else view.depth = {last / (last - first), -first * last / (last - first)};
                const auto made = draw::fakeLightConstants(view);
                LIBERAFX_CHECK(made.screen[0] == 1919 && made.sum[0] == 2 && made.sum[1] == 960 && made.sum[2] == 540);
                const double x = 1.5, y = -0.7, distance = 7;
                const auto divide = orthographic ? 1.0 : distance;
                const auto u = (view.scale[0] * x / divide + view.shift[0] + 1) / 2;
                const auto up = (view.scale[1] * y / divide + view.shift[1] + 1) / 2;
                const auto v = flipped ? 1 - up : up;
                const auto depth = view.depth[0] + (orthographic ? view.depth[1] * distance : view.depth[1] / distance);
                LIBERAFX_CHECK(depth > 0 && depth < 1);
                const auto& read = made.depthRead; // FakeLight.lsl
                const auto back = read[2] > 0.5f ? (depth + read[1]) * read[0] : read[0] / (depth + read[1]);
                LIBERAFX_CHECK(std::fabs(back - distance) < 1e-3);
                LIBERAFX_CHECK(std::fabs((u * made.unproject[0] + made.unproject[2]) * divide - x) < 1e-4);
                LIBERAFX_CHECK(std::fabs((v * made.unproject[1] + made.unproject[3]) * divide - y) < 1e-4);
            }
}

void light()
{
    using namespace gpu_reference;
    // Straight above a surface it is Core's falloff, so a fake light is as strong as an engine light.
    for (const auto distance : {0.05f, 0.2f, 0.7f, 1.0f, 2.0f, 2.9f, 3.0f, 4.0f})
    {
        const auto arrives = LiberaFakeLightArrives(float3(0, distance, 0), 3.0f, float3(0, 0, 0), float3(0, 1, 0), 0.2f);
        LIBERAFX_CHECK(std::fabs(arrives - draw::lightFalloff(distance, 3, 0.2)) < 1e-4 * (1 + arrives));
    }
    // It goes a quarter around: at a right angle a fifth arrives, on the far side nothing.
    const auto front = LiberaFakeLightArrives(float3(0, 1, 0), 3.0f, float3(0, 0, 0), float3(0, 1, 0), 0.2f);
    LIBERAFX_CHECK(std::fabs(LiberaFakeLightArrives(float3(0, 1, 0), 3.0f, float3(0, 0, 0), float3(1, 0, 0), 0.2f) / front - 0.2f) < 1e-5f);
    LIBERAFX_CHECK(LiberaFakeLightArrives(float3(0, 1, 0), 3.0f, float3(0, 0, 0), float3(0, -1, 0), 0.2f) == 0);
    // A surface at the light's own place: finite.
    LIBERAFX_CHECK(std::isfinite(LiberaFakeLightArrives(float3(1, 1, 1), 3.0f, float3(1, 1, 1), float3(0, 1, 0), 0.2f)));

    // The surface: a grey of 0.4 with the hue of the picture, weaker where the picture is almost black.
    const auto grey = LiberaFakeLightSurface(float3(0.5f, 0.5f, 0.5f));
    LIBERAFX_CHECK(std::fabs(grey.x - 0.4f) < 0.01f && grey.x == grey.y && grey.y == grey.z);
    const auto red = LiberaFakeLightSurface(float3(0.5f, 0.05f, 0.0f));
    LIBERAFX_CHECK(std::fabs(red.x - 0.4f) < 0.01f && red.y < 0.06f && red.z < 0.01f);
    const auto black = LiberaFakeLightSurface(float3(0, 0, 0));
    LIBERAFX_CHECK(std::fabs(black.x - 0.08f) < 1e-4f && LiberaFakeLightSurface(float3(-1, -1, -1)).x == black.x);
}
}

int main()
{
    fake_light_tests::fixedSizes();
    fake_light_tests::automaticSizes();
    fake_light_tests::rows();
    fake_light_tests::constants();
    fake_light_tests::light();
    std::puts("fake light: ok");
    return 0;
}
