// #399: the points that the water of a Fluid 3D throws (Core/Shared/Shaders/Fluid3DSurfaceEvents), run as C++ from the shader's
// text, on fields made by hand and on the water that the simulation's own shaders make.

#include "../TestCheck.h"
#include "../../Source/Gpu/LbFluid3DReference.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace fluid3d_events_tests
{
using namespace liberafx;
using namespace liberafx::gpu_reference;
using gpu::Fluid3DEventConstants;
using gpu::Fluid3DEvents;
using gpu::Fluid3DSettings;

constexpr auto kLbUnit = std::array<float, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

// The water preset of the editor in a box of 2 m. With the 4 steps a frame of the other fluids it would run in slow motion.
auto water(std::uint32_t cells) -> Fluid3DSettings
{
    auto s = Fluid3DSettings{};
    s.model = 2;
    s.maximumSubsteps = 16;
    s.velocityDissipation = s.densityDissipation = s.buoyancy = 0;
    s.sourceAmount = 1;
    s.width = s.height = s.depth = cells;
    s.domainWidth = s.domainHeight = s.domainDepth = 2;
    s.colorR = 0.25f;
    s.colorA = 0.5f;
    return s;
}

auto constants(const Fluid3DSettings& s, const Fluid3DEvents& e, double seconds, std::uint32_t step,
    const std::array<float, 16>& matrix = kLbUnit) -> Fluid3DEventConstants
{
    auto c = Fluid3DEventConstants{};
    LIBERAFX_CHECK(gpu::makeFluid3DEvents(s, e, matrix, seconds, 7, step, c));
    return c;
}

// Water up to `level` cells. The top `layer` cells of it have the velocity, what is below stands still.
auto pool(const Fluid3DSettings& s, std::uint32_t level, const float3& velocity, std::uint32_t layer = 1) -> std::vector<float4>
{
    auto cells = std::vector<float4>(std::size_t(gpu::fluid3DCellCount(s)) * 2);
    for (auto z = 0u; z < s.depth; ++z)
        for (auto y = 0u; y < level; ++y)
            for (auto x = 0u; x < s.width; ++x) cells[x + s.width * (y + s.height * z)] = float4(y + layer >= level ? velocity : float3(0, 0, 0), 1.0f);
    return cells;
}

auto alive(const std::vector<fluid3d_events::LiberaParticle>& records) -> int
{
    auto count = 0;
    for (const auto& record : records) count += LiberaParticleGetAlive(record);
    return count;
}

auto rules() -> void
{
    const auto s = water(16);
    auto c = Fluid3DEventConstants{};
    const auto ok = [&](const Fluid3DSettings& settings, const Fluid3DEvents& e, double seconds) {
        return gpu::makeFluid3DEvents(settings, e, kLbUnit, seconds, 0, 0, c);
    };
    LIBERAFX_CHECK(ok(s, {}, 0) && c.rule[0] == 0);
    LIBERAFX_CHECK(!ok(s, {64, 1, 1}, 0) && !ok(s, {0, -1, 1}, 0) && !ok(s, {0, 1, 0}, 0) && !ok(s, {}, -1) && !ok(s, {}, NAN));
    auto smoke = s;
    smoke.model = 0;
    LIBERAFX_CHECK(!ok(smoke, {}, 0));
    auto thin = water(8);
    thin.height = 9;
    LIBERAFX_CHECK(gpu::fluid3DEventPoints(thin) == 2 * 3 * 2);
    // Every grid that is allowed stays below the cap of a GPU Point Set.
    auto most = 0u;
    for (auto w = 8u; w <= 256; ++w)
        for (auto h = w; h <= 256 && w * h * h <= gpu::kLbFluid3DMaximumCells; ++h)
        {
            auto grid = water(w);
            grid.height = h;
            grid.depth = std::min(256u, gpu::kLbFluid3DMaximumCells / (w * h));
            most = std::max(most, gpu::fluid3DEventPoints(grid));
        }
    LIBERAFX_CHECK(most > 29000 && most <= 65536);
}

auto surface() -> void
{
    const auto s = water(16);
    const auto cell = 2.0f / 16;
    const auto always = Fluid3DEvents{0, 1000000, 1};
    const auto run = [&](const std::vector<float4>& field, const Fluid3DEvents& e, double seconds, std::uint32_t step) {
        return fluid3d_events::spray(s, constants(s, e, seconds, step), field, 1);
    };
    // Still, and slower than From speed whatever the direction: nothing.
    for (const auto& v : {float3(0, 0, 0), float3(0, -0.9f, 0), float3(0.9f, 0, 0), float3(0, 0.9f, 0)})
        LIBERAFX_CHECK(alive(run(pool(s, 6, v), always, 1, 0)) == 0);
    // All of the water falls as one, like the free part of a jet: nothing, at any speed.
    LIBERAFX_CHECK(alive(run(pool(s, 6, float3(0, -5, 0), 6), always, 1, 0)) == 0);
    // A sheet that shoots over standing water tears.
    LIBERAFX_CHECK(alive(run(pool(s, 6, float3(5, 0, 0)), always, 1, 0)) == 16);
    // It falls on water that stands: one point for each of the 4 x 4 blocks at the surface, on the surface, thrown up.
    const auto up = pool(s, 6, float3(0, -5, 0));
    const auto records = run(up, always, 1, 0);
    LIBERAFX_CHECK(alive(records) == 16);
    for (auto index = 0u; index < records.size(); ++index)
    {
        const auto& p = records[index];
        LIBERAFX_CHECK(LiberaParticleGetAlive(p) == (index / 4 % 4 == 1));
        if (!LiberaParticleGetAlive(p)) continue;
        const auto place = LiberaParticleGetPosition(p);
        LIBERAFX_CHECK(std::fabs(place.y - 6 * cell) < 1e-5f);
        LIBERAFX_CHECK(place.x >= float(index % 4) * 4 * cell && place.x <= float(index % 4 + 1) * 4 * cell);
        LIBERAFX_CHECK(std::fabs(LiberaParticleGetVelocity(p).y - 5) < 1e-5f && LiberaParticleGetSize(p).x == 5 && LiberaParticleGetSize(p).y == 1);
        LIBERAFX_CHECK(p.color.x == 0.25f && p.color.w == 0.5f);
    }
    // No step in the frame, and a field that is broken: cleared.
    LIBERAFX_CHECK(alive(run(up, always, 0, 0)) == 0);
    LIBERAFX_CHECK(alive(run(pool(s, 6, float3(0, NAN, 0)), always, 1, 0)) == 0);

    // The number for a second is Amount x surface x strength at every frame rate: 4 m² at 1.5 m/s is a quarter of the strength.
    const auto half = pool(s, 6, float3(0, -1.5f, 0));
    for (const auto rate : {30, 60, 240})
    {
        auto count = 0;
        for (auto step = 0; step < rate * 8; ++step) count += alive(run(half, {0, 120, 1}, 1.0 / rate, std::uint32_t(step)));
        std::printf("spray at %d frames a second: %.1f points a second (120 wanted)\n", rate, count / 8.0);
        LIBERAFX_CHECK(std::abs(count / 8.0 - 120) < 15);
    }
    // The same step gives the same points, another step others.
    const auto a = run(up, always, 1, 5), b = run(up, always, 1, 5), other = run(up, always, 1, 6);
    LIBERAFX_CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
    LIBERAFX_CHECK(std::memcmp(a.data(), other.data(), a.size() * sizeof(a[0])) != 0);

    // Another matrix: twice as wide, mirrored in z, moved. "Out of the water" stays right on a slope.
    const auto matrix = std::array<float, 16>{2, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 10, 20, 30, 1};
    const auto placed = fluid3d_events::spray(s, constants(s, always, 1, 0, matrix), up, 1);
    LIBERAFX_CHECK(alive(placed) == 16);
    for (const auto& p : placed)
    {
        const auto place = LiberaParticleGetPosition(p);
        if (LiberaParticleGetAlive(p)) LIBERAFX_CHECK(place.x >= 10 && place.x <= 14 && std::fabs(place.y - 20 - 6 * cell) < 1e-4f && place.z <= 30);
    }
}

// The water of the simulation: a pool with nothing falling in gives no point from the first frame on; a jet that falls into
// it does, and every point lies where the water's fraction goes from water to air.
auto simulated() -> void
{
    auto s = water(32);
    s.sourceEnabled = false;
    auto quiet = fluid3d_simulation::Simulation(s, 4);
    // Every engine starts water with this kernel (InitializeWater writes the pool into State).
    const auto start = [&](fluid3d_simulation::Simulation& run) {
        const auto c = gpu::makeFluid3DConstants(run.settings, 0, 0);
        fluid3d_simulation::bound.Grid = fluid3d_simulation::Simulation::vector(c.grid);
        fluid3d_simulation::bound.Domain = fluid3d_simulation::Simulation::vector(c.domain);
        fluid3d_simulation::bound.Model = fluid3d_simulation::Simulation::vector(c.model);
        fluid3d_simulation::bound.Write0 = run.fields[std::size_t(gpu::Fluid3DField::State)].data();
        fluid3d_draw::dispatch(32, 32, 32, 1, fluid3d_simulation::InitializeWaterMain);
    };
    const auto advance = [&](fluid3d_simulation::Simulation& run, std::uint32_t frame) {
        auto plan = gpu::Fluid3DFrame{};
        LIBERAFX_CHECK(gpu::makeFluid3DFrame(run.settings, 1.0 / 60, plan));
        for (auto index = 0u; index < plan.substeps; ++index) run.step(plan.stepDelta);
        return fluid3d_events::spray(run.settings, constants(run.settings, {}, double(plan.stepDelta) * plan.substeps, frame),
            run.fields[std::size_t(gpu::Fluid3DField::Published)], 4);
    };
    start(quiet);
    for (auto frame = 0u; frame < 30; ++frame) LIBERAFX_CHECK(alive(advance(quiet, frame)) == 0);

    s.sourceEnabled = true;
    s.sourceY = 0.8f;
    s.sourceRadius = 0.2f; // below about two cells no cell gets half full, and there is no jet
    s.sourceVelocityY = -3;
    auto jet = fluid3d_simulation::Simulation(s, 4);
    start(jet);
    // The jet falls 0.8 m, about a quarter of a second, before it meets the pool: neither its source nor its tip throws anything.
    auto total = 0, first = -1;
    auto lowest = 2.0f, highest = 0.0f, widest = 0.0f, steepest = 1.0f;
    for (auto frame = 0u; frame < 120; ++frame)
    {
        const auto records = advance(jet, frame);
        const auto& field = jet.fields[std::size_t(gpu::Fluid3DField::Published)];
        for (const auto& p : records)
        {
            if (!LiberaParticleGetAlive(p)) continue;
            ++total;
            const auto place = LiberaParticleGetPosition(p);
            if (first < 0) first = int(frame);
            lowest = std::min(lowest, place.y);
            highest = std::max(highest, place.y);
            widest = std::max(widest, std::hypot(place.x - 1, place.z - 1));
            steepest = std::min(steepest, LiberaParticleGetVelocity(p).y / LiberaParticleGetSize(p).x);
            // Within a cell of the point there is water, and there is air.
            const auto at = [&](float v) { return std::clamp(int(v / 2 * 32), 0, 31); };
            auto wet = false, dry = false;
            for (auto z = -1; z <= 1; ++z)
                for (auto y = -1; y <= 1; ++y)
                    for (auto x = -1; x <= 1; ++x)
                    {
                        const auto cx = std::clamp(at(place.x) + x, 0, 31), cy = std::clamp(at(place.y) + y, 0, 31),
                                   cz = std::clamp(at(place.z) + z, 0, 31);
                        const auto fraction = field[std::size_t(cx + 32 * (cy + 32 * cz))].w;
                        (fraction >= 0.5f ? wet : dry) = true;
                    }
            LIBERAFX_CHECK(wet && dry);
        }
    }
    std::printf("a jet into a pool: %d points from frame %d on, %.2f to %.2f m high, at most %.2f m from the jet's axis, upwards at least %.2f\n",
        total, first, lowest, highest, widest, steepest);
    LIBERAFX_CHECK(first > 8);
    LIBERAFX_CHECK(highest < 0.85f && widest < 0.4f);
    LIBERAFX_CHECK(total > 25);
}

// An engine without spray hears of each water once, however many instances ask after it has read the message.
auto messages() -> void
{
    auto text = std::string{};
    auto told = PointSetMessages{};
    LIBERAFX_CHECK(!told.next(text));
    told.addSpray("Water");
    told.addSpray("Water");
    LIBERAFX_CHECK(told.next(text) && text.find("'Water' throws no spray") != std::string::npos);
    told.addSpray("Water");
    LIBERAFX_CHECK(!told.next(text));
    told.addSpray("Lake");
    LIBERAFX_CHECK(told.next(text) && text.find("'Lake'") != std::string::npos && !told.next(text));
    // An engine that makes it hears nothing, whatever came first. Other messages stay.
    auto makes = PointSetMessages{};
    makes.addSpray("Water");
    makes.makesSpray();
    makes.addSpray("Water");
    LIBERAFX_CHECK(!makes.next(text));
}
} // namespace fluid3d_events_tests

int main()
{
    fluid3d_events_tests::messages();
    fluid3d_events_tests::rules();
    fluid3d_events_tests::surface();
    fluid3d_events_tests::simulated();
    return 0;
}
