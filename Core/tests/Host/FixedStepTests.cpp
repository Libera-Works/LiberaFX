// #147 Fixed step, the C ABI the engines use to run GPU programs once per step (docs/design/time-determinism.md,
// "GPU per step"): libera_spawnable_host_fixed_step_info / _gpu_step /
// _fixed_step_value. The fixture's GPU emission total (30 per second, bursts of 5 and 3 inside a 30 fps frame) is an
// input of a GPU program; at 30 and 60 fps every step reports its end time n / 60 and the counter Core recorded after it,
// the same at both rates. Fixture: `CommentImageSmokeTests --fixed-step-fixtures <root>/fixed-step` (fixed-step.lfxp
// and fixed-step.txt). Without the fixture folder the test skips (77).
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/Live.h"
#include "../TestCheck.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>
#include <cstring>
#include <string>
#include <vector>

namespace {
constexpr auto kLbRate = 60;

// "<role> <guid>" lines; the GUID's hex digits in order are the node id bytes (big-endian, as the compiler writes).
std::array<std::uint8_t, 16> readId(const std::filesystem::path& file, const std::string& role)
{
    auto input = std::ifstream(file);
    auto name = std::string{};
    auto text = std::string{};
    while (input >> name >> text) {
        if (name != role) continue;
        auto id = std::array<std::uint8_t, 16>{};
        auto digits = std::string{};
        for (const auto c : text)
            if (c != '-') digits.push_back(c);
        LIBERAFX_CHECK(digits.size() == 32);
        for (auto index = 0u; index < 16; ++index) id[index] = static_cast<std::uint8_t>(std::stoul(digits.substr(index * 2, 2), nullptr, 16));
        return id;
    }
    LIBERAFX_CHECK(false);
    return {};
}

// Plays one second at fps; returns the counter after every step and checks each step's time.
std::vector<double> play(const std::vector<std::uint8_t>& bytes, const std::array<std::uint8_t, 16>& counter, int fps)
{
    auto host = LiberaSpawnableHostHandle{};
    LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 32, 64 * 1024 * 1024, 4096, 10000, &host) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
    auto info = LiberaFixedStepInfo{};
    LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(host, &info) == LIBERA_OK);
    LIBERAFX_CHECK(info.stepSeconds == 1.0 / kLbRate && info.stepsLastAdvance == 0);
    auto value = LiberaValue{};
    auto step0 = LiberaGpuStep{};
    LIBERAFX_CHECK(libera_spawnable_host_fixed_step_value(host, nullptr, 0, counter.data(), 0, &value) != LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_gpu_step(host, nullptr, 0, 0, &step0) != LIBERA_OK);
    auto counters = std::vector<double>{};
    for (auto frame = 1; frame <= fps; ++frame) {
        LIBERAFX_CHECK(libera_spawnable_host_advance(host, static_cast<double>(frame) / fps, 1.0 / fps) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(host, &info) == LIBERA_OK);
        for (auto step = 0u; step < info.stepsLastAdvance; ++step) {
            LIBERAFX_CHECK(libera_spawnable_host_gpu_step(host, nullptr, 0, step, &step0) == LIBERA_OK);
            LIBERAFX_CHECK(step0.runs && step0.emissionOpen && step0.fluids && std::abs(step0.delta - 1.0 / kLbRate) < 1e-12);
            const auto n = counters.size() + 1;
            LIBERAFX_CHECK(std::abs(step0.time - static_cast<double>(n) / kLbRate) < 1e-9);
            LIBERAFX_CHECK(libera_spawnable_host_fixed_step_value(host, nullptr, 0, counter.data(), step, &value) == LIBERA_OK);
            counters.push_back(value.x);
        }
        LIBERAFX_CHECK(libera_spawnable_host_gpu_step(host, nullptr, 0, info.stepsLastAdvance, &step0) != LIBERA_OK);
    }
    LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(LiberaSpawnableHostHandle{}, &info) != LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    return counters;
}

// ---- #250 render interpolation (docs/design/time-determinism.md, "Fixed step") ----

struct Particle final {
    float position[3]{};
    double age = 0;
};
using Particles = std::map<std::uint64_t, Particle>;
constexpr std::uint8_t kLbRootContainer[16]{};

// The CPU particles as the scoped reader returns them (interpolated or not, as the host is set).
Particles readParticles(LiberaSpawnableHostHandle host, const std::array<std::uint8_t, 16>& cpu)
{
    LiberaCpuParticleSnapshot snapshots[64]{};
    LiberaCpuParticleTiming timings[64]{};
    auto written = 0u;
    LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_read(host, kLbRootContainer, 0, cpu.data(), 0, snapshots,
        timings, 64, &written) == LIBERA_OK);
    LIBERAFX_CHECK(written < 64);
    auto out = Particles{};
    for (auto index = 0u; index < written; ++index) {
        auto& particle = out[snapshots[index].id];
        std::copy(std::begin(snapshots[index].position), std::end(snapshots[index].position), particle.position);
        particle.age = timings[index].age;
    }
    return out;
}

double mix(double previous, double current, double alpha) { return previous + (current - previous) * alpha; }

// What an interpolating host must draw: each particle of `current` mixed with its `previous` step by alpha (bit for
// bit the same arithmetic as Core), or `current` as it is when it has no previous step.
Particles expected(const Particles& previous, const Particles& current, double alpha)
{
    auto out = current;
    for (auto& [id, particle] : out) {
        const auto found = previous.find(id);
        if (found == previous.end()) continue;
        for (auto lane = 0u; lane < 3; ++lane)
            particle.position[lane] = static_cast<float>(mix(found->second.position[lane], current.at(id).position[lane], alpha));
        particle.age = mix(found->second.age, current.at(id).age, alpha);
    }
    return out;
}

bool same(const Particles& a, const Particles& b)
{
    if (a.size() != b.size()) return false;
    for (const auto& [id, particle] : a) {
        const auto found = b.find(id);
        if (found == b.end() || std::memcmp(particle.position, found->second.position, sizeof(particle.position)) != 0 ||
            particle.age != found->second.age)
            return false;
    }
    return true;
}

LiberaSpawnableHostHandle createHost(const std::vector<std::uint8_t>& bytes, bool interpolate)
{
    auto host = LiberaSpawnableHostHandle{};
    LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 32, 64 * 1024 * 1024, 4096, 10000, &host) == LIBERA_OK);
    auto on = int32_t{-1};
    LIBERAFX_CHECK(libera_spawnable_host_render_interpolation(host, &on) == LIBERA_OK);
    LIBERAFX_CHECK(on == (liberafx::kLbRenderInterpolationDefault ? 1 : 0)); // a new host starts with the default
    LIBERAFX_CHECK(libera_spawnable_host_set_render_interpolation(host, interpolate ? 1 : 0) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_render_interpolation(host, &on) == LIBERA_OK && on == (interpolate ? 1 : 0));
    LIBERAFX_CHECK(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
    return host;
}

// At 144 fps (at most one 60 Hz step a frame) an interpolating host draws each particle between its last two steps
// by alpha, read through cpu_particle_read, _read_render, _read_material and _at; a host that does not interpolate
// reads the last step. Turning it off at the end gives the same particles bit for bit: the simulation never changed.
// A CPU ribbon builds its topology from the particles the host reads (ribbon_adapter::Geometry::updateParticles reads
// them with cpuParticleRead, as every engine does): each strip point is a drawn particle. Returns how many strip
// points sit where no particle of the last step is, i.e. between steps.
std::size_t ribbonBetweenSteps(LiberaSpawnableHostHandle host, const std::array<std::uint8_t, 16>& cpu,
    LiberaRibbonTopologyHandle topology, double time, const Particles& drawn, const Particles& last)
{
    LiberaCpuParticleSnapshot snapshots[64]{};
    auto written = 0u;
    LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_read(host, kLbRootContainer, 0, cpu.data(), 0, snapshots,
        nullptr, 64, &written) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, time, snapshots, written) == LIBERA_OK);
    const LiberaRibbonPoint* points = nullptr;
    const std::uint32_t* starts = nullptr;
    auto pointCount = 0u, stripCount = 0u;
    LIBERAFX_CHECK(libera_ribbon_topology_strips(topology, &points, &pointCount, &starts, &stripCount) == LIBERA_OK);
    const auto at = [](const Particles& particles, const LiberaRibbonPoint& point) {
        return std::any_of(particles.begin(), particles.end(), [&](const auto& entry) {
            const auto& p = entry.second.position;
            return p[0] == point.x && p[1] == point.y && p[2] == point.z;
        });
    };
    auto between = std::size_t{};
    for (auto index = 0u; index < pointCount; ++index) {
        LIBERAFX_CHECK(at(drawn, points[index]));
        if (!at(last, points[index])) ++between;
    }
    return between;
}

void interpolatesBetweenSteps(const std::vector<std::uint8_t>& bytes, const std::array<std::uint8_t, 16>& cpu)
{
    auto ribbonDesc = LiberaRibbonTopologyDesc{};
    ribbonDesc.rule = LIBERA_RIBBON_TOPOLOGY_CHAIN;
    ribbonDesc.maxParticles = 64;
    ribbonDesc.tailWidth = ribbonDesc.tailAlpha = 1;
    ribbonDesc.subdivisions = 1;
    LiberaRibbonTopologyHandle ribbon{};
    LIBERAFX_CHECK(libera_ribbon_topology_create(&ribbonDesc, &ribbon) == LIBERA_OK);
    auto ribbonPointsBetween = std::size_t{};
    const auto on = createHost(bytes, true);
    const auto off = createHost(bytes, false);
    auto current = readParticles(off, cpu);
    auto previous = Particles{};
    auto mixedFrames = 0;
    constexpr auto kLbFps = 144;
    for (auto frame = 1; frame <= kLbFps; ++frame) {
        const auto time = static_cast<double>(frame) / kLbFps;
        LIBERAFX_CHECK(libera_spawnable_host_advance(on, time, 1.0 / kLbFps) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_advance(off, time, 1.0 / kLbFps) == LIBERA_OK);
        auto info = LiberaFixedStepInfo{};
        auto infoOn = LiberaFixedStepInfo{};
        LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(off, &info) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(on, &infoOn) == LIBERA_OK);
        LIBERAFX_CHECK(info.alpha == infoOn.alpha && info.stepsLastAdvance <= 1);
        auto blendOn = 0.0, blendOff = 0.0; // what a GPU renderer mixes its own copy by
        LIBERAFX_CHECK(libera_spawnable_host_render_blend(on, &blendOn) == LIBERA_OK && blendOn == info.alpha);
        LIBERAFX_CHECK(libera_spawnable_host_render_blend(off, &blendOff) == LIBERA_OK && blendOff == 1);
        if (info.stepsLastAdvance == 1) {
            previous = current;
            current = readParticles(off, cpu);
        }
        LIBERAFX_CHECK(same(readParticles(off, cpu), current));
        const auto want = expected(previous, current, info.alpha);
        const auto drawn = readParticles(on, cpu);
        LIBERAFX_CHECK(same(drawn, want));
        if (!same(drawn, current)) ++mixedFrames;
        ribbonPointsBetween += ribbonBetweenSteps(on, cpu, ribbon, time, want, current);
        // The Render Graph reader and the material reader mix the same way (doubles, float age), as does _at.
        LiberaRenderParticle render[64]{};
        LiberaCpuParticleMaterialValues material[64]{};
        auto written = 0u;
        LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_read_render(on, kLbRootContainer, 0, cpu.data(), 0,
            render, 64, &written, nullptr, 0) == LIBERA_OK && written == want.size());
        for (auto index = 0u; index < written; ++index) {
            const auto found = previous.find(render[index].id);
            const auto& now = current.at(render[index].id);
            for (auto lane = 0u; lane < 3; ++lane)
                LIBERAFX_CHECK(render[index].position[lane] == (found == previous.end() ? static_cast<double>(now.position[lane])
                    : mix(found->second.position[lane], now.position[lane], info.alpha)));
        }
        LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_read_material(on, kLbRootContainer, 0, cpu.data(), 0,
            material, 64, &written) == LIBERA_OK && written == want.size());
        for (auto index = 0u; index < written; ++index)
            LIBERAFX_CHECK(material[index].standard[1] == static_cast<float>(want.at(render[index].id).age));
        if (!want.empty()) {
            auto first = LiberaCpuParticleSnapshot{};
            LIBERAFX_CHECK(libera_spawnable_host_cpu_particle_at(on, cpu.data(), 0, &first) == LIBERA_OK);
            LIBERAFX_CHECK(std::memcmp(first.position, want.at(first.id).position, sizeof(first.position)) == 0);
        }
    }
    LIBERAFX_CHECK(mixedFrames > kLbFps / 2); // the test sees particles drawn between steps
    LIBERAFX_CHECK(ribbonPointsBetween > 0); // and CPU ribbons drawn through them
    libera_ribbon_topology_destroy(ribbon);
    LIBERAFX_CHECK(libera_spawnable_host_set_render_interpolation(on, 0) == LIBERA_OK);
    LIBERAFX_CHECK(same(readParticles(on, cpu), readParticles(off, cpu)));
    LIBERAFX_CHECK(libera_spawnable_host_set_render_interpolation(LiberaSpawnableHostHandle{}, 1) != LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_render_interpolation(on, nullptr) != LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_release(on) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_release(off) == LIBERA_OK);
}

// At 30 fps every frame runs two steps and alpha is 0: the previous step is the first step of the frame (captured just
// before the last one), so the drawn particles are the 60 fps simulation one step earlier; particles born in the
// last step draw their only step.
void capturesBeforeTheLastStep(const std::vector<std::uint8_t>& bytes, const std::array<std::uint8_t, 16>& cpu)
{
    const auto at30 = createHost(bytes, true);
    const auto at60 = createHost(bytes, false);
    for (auto frame = 1; frame <= 30; ++frame) {
        LIBERAFX_CHECK(libera_spawnable_host_advance(at60, (2.0 * frame - 1) / 60, 1.0 / 60) == LIBERA_OK);
        const auto first = readParticles(at60, cpu);
        LIBERAFX_CHECK(libera_spawnable_host_advance(at60, 2.0 * frame / 60, 1.0 / 60) == LIBERA_OK);
        const auto second = readParticles(at60, cpu);
        LIBERAFX_CHECK(libera_spawnable_host_advance(at30, static_cast<double>(frame) / 30, 1.0 / 30) == LIBERA_OK);
        auto info = LiberaFixedStepInfo{};
        LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(at30, &info) == LIBERA_OK);
        LIBERAFX_CHECK(info.stepsLastAdvance == 2 && info.alpha == 0);
        LIBERAFX_CHECK(same(readParticles(at30, cpu), expected(first, second, 0)));
    }
    LIBERAFX_CHECK(libera_spawnable_host_release(at30) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_release(at60) == LIBERA_OK);
}

// ---- #283 owner-attached draws (docs/design/time-determinism.md, "Attached effects") ----
// Fixture owner-follow.lfxp (FixedStepFixtures.OwnerFollowGraph): 30 Hz steps; "cpu" draws at Owner x Translate(offset),
// "gpu" at Owner; "world" emits at the owner and draws in the world. At 144 fps most frames run no step: an
// interpolating host draws the two attached Draw Matrices at the owner's present pose (moving 20 m/s and turning
// 90 deg/s), a host that does not interpolate draws them where the last step left them, and the simulation is the same.

using Id = std::array<std::uint8_t, 16>;
using Matrix = std::array<double, 16>;

Id parseId(const std::string& text)
{
    auto id = Id{};
    auto digits = std::string{};
    for (const auto c : text)
        if (c != '-') digits.push_back(c);
    LIBERAFX_CHECK(digits.size() == 32);
    for (auto index = 0u; index < 16; ++index) id[index] = static_cast<std::uint8_t>(std::stoul(digits.substr(index * 2, 2), nullptr, 16));
    return id;
}

// The owner at time t (host coordinates, 4x4 row-major): at (100 + 20 t, 50, 3), turned 90 t degrees about Z, or
// standing at t = 0.
Matrix ownerAt(double t, bool moving)
{
    if (!moving) t = 0;
    const auto angle = 3.14159265358979323846 / 2 * t;
    const auto c = std::cos(angle), s = std::sin(angle);
    return {c, -s, 0, 100 + 20 * t, s, c, 0, 50, 0, 0, 1, 3, 0, 0, 0, 1};
}

Matrix multiply(const Matrix& a, const Matrix& b)
{
    auto out = Matrix{};
    for (auto r = 0u; r < 4; ++r)
        for (auto c = 0u; c < 4; ++c) {
            auto sum = 0.0;
            for (auto k = 0u; k < 4; ++k) sum += a[r * 4 + k] * b[k * 4 + c];
            out[r * 4 + c] = sum;
        }
    return out;
}

Matrix readMatrix(LiberaSpawnableHostHandle host, const std::array<Id, 4>& rows)
{
    auto out = Matrix{};
    for (auto row = 0u; row < 4; ++row) {
        auto value = LiberaValue{};
        LIBERAFX_CHECK(libera_spawnable_host_root_value(host, rows[row].data(), &value) == LIBERA_OK);
        out[row * 4 + 0] = value.x;
        out[row * 4 + 1] = value.y;
        out[row * 4 + 2] = value.z;
        out[row * 4 + 3] = value.w;
    }
    return out;
}

double largestDifference(const Matrix& a, const Matrix& b)
{
    auto largest = 0.0;
    for (auto lane = 0u; lane < 16; ++lane) largest = std::max(largest, std::abs(a[lane] - b[lane]));
    return largest;
}

void ownerFollow(const std::filesystem::path& directory)
{
    auto file = std::ifstream(directory / "owner-follow.lfxp", std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    auto groups = std::vector<std::array<Id, 4>>{};
    auto offset = Matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto systems = std::map<std::string, Id>{};
    auto text = std::ifstream(directory / "owner-follow.txt");
    for (auto line = std::string{}; std::getline(text, line);) {
        auto words = std::istringstream(line);
        auto role = std::string{};
        words >> role;
        if (role == "draw") {
            auto group = std::array<Id, 4>{};
            for (auto& row : group) {
                auto word = std::string{};
                words >> word;
                row = parseId(word);
            }
            groups.push_back(group);
        } else if (role == "offset") {
            words >> offset[3] >> offset[7] >> offset[11];
        } else if (!role.empty()) {
            auto word = std::string{};
            words >> word;
            systems[role] = parseId(word);
        }
    }
    LIBERAFX_CHECK(groups.size() == 2 && systems.count("cpu") == 1 && systems.count("world") == 1);
    // What each group follows: cpu = Owner x offset, gpu = Owner.
    const Matrix local[2] = {offset, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};

    const auto make = [&](bool interpolate, bool moving) {
        auto host = LiberaSpawnableHostHandle{};
        LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 32, 64 * 1024 * 1024, 4096, 10000, &host) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_set_render_interpolation(host, interpolate ? 1 : 0) == LIBERA_OK);
        const auto owner = ownerAt(0, moving);
        LIBERAFX_CHECK(libera_spawnable_host_set_owner_matrix(host, owner.data()) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
        return host;
    };
    const auto following = make(true, true);  // interpolates: draws at the owner's present pose
    const auto lagging = make(false, true);   // does not interpolate: draws where the last step left the owner
    const auto standing = make(true, false);  // interpolates, owner never moves: nothing to correct
    const auto origin = ownerAt(0, true);     // the first owner fixes the origin O at its translation
    const auto relative = [&](Matrix m) {
        m[3] -= origin[3];
        m[7] -= origin[7];
        m[11] -= origin[11];
        return m;
    };
    auto corrected = 0, lagged = 0;
    constexpr auto kLbFps = 144;
    for (auto frame = 1; frame <= kLbFps; ++frame) {
        const auto t = static_cast<double>(frame) / kLbFps;
        for (const auto host : {following, lagging, standing}) {
            const auto owner = ownerAt(t, host != standing);
            LIBERAFX_CHECK(libera_spawnable_host_set_owner_matrix(host, owner.data()) == LIBERA_OK);
            LIBERAFX_CHECK(libera_spawnable_host_advance(host, t, 1.0 / kLbFps) == LIBERA_OK);
        }
        auto info = LiberaFixedStepInfo{};
        LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(following, &info) == LIBERA_OK);
        const auto stepped = info.stepsLastAdvance != 0;
        for (auto group = 0u; group < groups.size(); ++group) {
            const auto drawn = readMatrix(following, groups[group]);
            const auto last = readMatrix(lagging, groups[group]);
            const auto present = multiply(relative(ownerAt(t, true)), local[group]);
            // The interpolating host draws at the owner's present pose (the Draw Matrix rows are float values).
            LIBERAFX_CHECK(largestDifference(drawn, present) < 1e-3);
            // A frame that ran a step read the owner it draws at: the rows are the step's, bit for bit.
            if (stepped) LIBERAFX_CHECK(drawn == last);
            if (!stepped && largestDifference(last, present) > 0.05) ++lagged; // without it the draw lags the owner
            if (!stepped) ++corrected;
            const auto still = readMatrix(standing, groups[group]);
            LIBERAFX_CHECK(largestDifference(still, multiply(relative(ownerAt(0, true)), local[group])) < 1e-3);
        }
    }
    LIBERAFX_CHECK(corrected > 0 && lagged > 0);
    // The simulation never saw the correction: with interpolation off both hosts read the same particles.
    LIBERAFX_CHECK(libera_spawnable_host_set_render_interpolation(following, 0) == LIBERA_OK);
    for (const auto& name : {std::string("cpu"), std::string("world")}) {
        const auto a = readParticles(following, systems[name]);
        LIBERAFX_CHECK(!a.empty() && same(a, readParticles(lagging, systems[name])));
    }
    for (const auto host : {following, lagging, standing}) LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    std::cout << "PASS: owner-attached Draw Matrices are drawn at the owner's present pose between fixed steps (#283)\n";
}
} // namespace

// #647 F5: 200 times of the live preview, 1/144 s apart. At once: more than its clock holds (PreviewClock), so the oldest merge.
struct Followed final {
    std::vector<double> counters; // after every fixed step
    std::size_t frames = 0;
    Particles particles;
};

Followed follow(const std::vector<std::uint8_t>& bytes, const std::array<std::uint8_t, 16>& counter, const std::array<std::uint8_t, 16>& cpu, bool atOnce)
{
    const auto host = createHost(bytes, false);
    auto clock = LiberaPreviewClockHandle{};
    LIBERAFX_CHECK(libera_preview_clock_create(&clock) == LIBERA_OK);
    auto out = Followed{};
    auto time = 0.0, delta = 0.0;
    const auto play = [&] {
        for (auto order = uint32_t{};;) {
            LIBERAFX_CHECK(libera_preview_clock_next(clock, time, 0, 0.0, &order, &delta) == LIBERA_OK && order != LIBERA_PREVIEW_CLOCK_RESTART);
            if (order == LIBERA_PREVIEW_CLOCK_DONE) break;
            time += delta;
            ++out.frames;
            LIBERAFX_CHECK(libera_spawnable_host_advance(host, time, delta) == LIBERA_OK);
            auto info = LiberaFixedStepInfo{};
            LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(host, &info) == LIBERA_OK);
            auto value = LiberaValue{};
            for (auto step = 0u; step < info.stepsLastAdvance; ++step) {
                LIBERAFX_CHECK(libera_spawnable_host_fixed_step_value(host, nullptr, 0, counter.data(), step, &value) == LIBERA_OK);
                out.counters.push_back(value.x);
            }
        }
    };
    for (auto state = 1; state <= 200; ++state) {
        LIBERAFX_CHECK(libera_preview_clock_set_time(clock, state / 144.0) == LIBERA_OK);
        if (!atOnce) play();
    }
    play();
    LIBERAFX_CHECK(std::abs(time - 200 / 144.0) < 1e-6);
    out.particles = readParticles(host, cpu);
    LIBERAFX_CHECK(libera_preview_clock_release(clock) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    return out;
}

// With a fixed step the effect is the same bit for bit. Without one the merged times are longer frames: what is born in a frame is
// born at other places on the way, and so the particles are elsewhere.
void fullPreviewClock(const std::vector<std::uint8_t>& fixed, const std::vector<std::uint8_t>& free, const std::array<std::uint8_t, 16>& counter,
    const std::array<std::uint8_t, 16>& cpu)
{
    const auto one = follow(fixed, counter, cpu, false), merged = follow(fixed, counter, cpu, true);
    LIBERAFX_CHECK(one.frames == 200 && merged.frames < 200);
    LIBERAFX_CHECK(one.counters.size() == 83 && one.counters == merged.counters && !one.particles.empty() && same(one.particles, merged.particles));
    const auto freeOne = follow(free, counter, cpu, false), freeMerged = follow(free, counter, cpu, true);
    std::cout << "a full preview clock, no fixed step: " << freeOne.particles.size() << " and " << freeMerged.particles.size() << " particles, "
              << freeOne.frames << " and " << freeMerged.frames << " frames\n";
    LIBERAFX_CHECK(!freeOne.particles.empty() && !same(freeOne.particles, freeMerged.particles));
}

int main(int argc, char** argv)
{
    if (argc < 2 || !std::filesystem::exists(std::filesystem::path(argv[1]) / "fixed-step.lfxp")) {
        std::cout << "SKIP: fixed step fixtures are missing\n";
        return 77;
    }
    const auto directory = std::filesystem::path(argv[1]);
    auto file = std::ifstream(directory / "fixed-step.lfxp", std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    const auto counter = readId(directory / "fixed-step.txt", "counter");
    const auto at60 = play(bytes, counter, 60);
    const auto at30 = play(bytes, counter, 30);
    LIBERAFX_CHECK(at60.size() == kLbRate && at30 == at60);
    // Step n ends at n / 60 s: 30 per second asks for floor(n / 2), burst A (5) joins in step 31, burst B (3) in 34.
    for (auto n = 1u; n <= at60.size(); ++n)
        LIBERAFX_CHECK(at60[n - 1] == std::floor(n / 2.0) + (n >= 31 ? 5 : 0) + (n >= 34 ? 3 : 0));
    std::cout << "PASS: each fixed step reports its time and its recorded counter, the same at 30 and 60 fps\n";
    const auto cpu = readId(directory / "fixed-step.txt", "cpu");
    interpolatesBetweenSteps(bytes, cpu);
    capturesBeforeTheLastStep(bytes, cpu);
    std::cout << "PASS: render interpolation draws the CPU particles between their last two steps (#250)\n";
    auto freeFile = std::ifstream(directory / "free-step.lfxp", std::ios::binary);
    fullPreviewClock(bytes, std::vector<std::uint8_t>(std::istreambuf_iterator<char>(freeFile), {}), counter, cpu);
    ownerFollow(directory);
    return 0;
}
