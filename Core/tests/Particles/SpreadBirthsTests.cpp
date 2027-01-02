// #437 (docs/design/spread-births.md): the births of a step are spread along the way of a moving emitter. The owner flies
// straight and turns evenly, so a particle born at time b must be where an owner at b would have put it, at every frame rate.
// #624: so must one of an emitter that stands still, of which only the age tells its time.
// Fixture: `CommentImageSmokeTests --spread-births-fixtures <root>/spread-births`. Without it the fixture tests skip (77).
#include "liberafx/LiberaFX.h"
#include "../../Source/Particles/LbBirthSpread.h"
#include "../TestCheck.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {
using Id = std::array<std::uint8_t, 16>;
using Matrix = std::array<double, 16>;
constexpr auto kLbRate = 600; // SpreadBirthsFixtures.Rate
constexpr auto kLbSpeed = 20.0;
constexpr auto kLbTurn = 3.141592653589793; // radians a second
constexpr auto kLbNear = 2e-4;
constexpr std::uint8_t kLbRoot[16]{};
const std::array<double, 3> kLbStart{3, 2, 1};

struct Particle final {
    std::uint64_t id = 0;
    std::array<double, 3> position{};
    double age = 0;
};

Id readId(const std::filesystem::path& file, const std::string& role)
{
    auto input = std::ifstream(file);
    auto name = std::string{}, text = std::string{};
    while (input >> name >> text) {
        if (name != role) continue;
        text.erase(std::remove(text.begin(), text.end(), '-'), text.end());
        LIBERAFX_CHECK(text.size() == 32);
        auto id = Id{};
        for (auto index = 0u; index < 16; ++index) id[index] = static_cast<std::uint8_t>(std::stoul(text.substr(index * 2, 2), nullptr, 16));
        return id;
    }
    LIBERAFX_CHECK(false);
    return {};
}

// The owner `t` seconds on its way: a turn about (1, 1, 1), and a straight flight along X.
Matrix ownerAt(double t, double speed = kLbSpeed, double turn = kLbTurn)
{
    const auto c = std::cos(turn * t), s = std::sin(turn * t), k = (1 - c) / 3, a = 1 / std::sqrt(3.0);
    return {c + k, k - a * s, k + a * s, kLbStart[0] + speed * t, k + a * s, c + k, k - a * s, kLbStart[1],
        k - a * s, k + a * s, c + k, kLbStart[2], 0, 0, 0, 1};
}

// Where a particle born by `owner` is `age` seconds later, from the effect's origin (the first place of the owner).
std::array<double, 3> placed(const Matrix& owner, double age)
{
    auto out = std::array<double, 3>{};
    for (auto r = 0u; r < 3; ++r) out[r] = owner[r * 4 + 1] + owner[r * 4 + 3] - kLbStart[r] + owner[r * 4 + 2] * 2 * age;
    return out;
}

bool near(const std::array<double, 3>& a, const std::array<double, 3>& b, double tolerance = kLbNear)
{
    return std::fabs(a[0] - b[0]) < tolerance && std::fabs(a[1] - b[1]) < tolerance && std::fabs(a[2] - b[2]) < tolerance;
}

class Player final {
public:
    explicit Player(const std::vector<std::uint8_t>& bytes)
    {
        LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 32, 64 * 1024 * 1024, 4096, 10000, &host) == LIBERA_OK);
        LIBERAFX_CHECK(libera_frame_inputs_create(&inputs) == LIBERA_OK);
    }
    ~Player()
    {
        libera_frame_inputs_destroy(inputs);
        libera_spawnable_host_release(host);
    }
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    void advance(double time, double delta, const Matrix& owner, bool teleport = false)
    {
        LIBERAFX_CHECK(libera_frame_inputs_begin_frame(inputs) == LIBERA_OK);
        LIBERAFX_CHECK(libera_frame_inputs_set_owner(inputs, owner.data(), 1) == LIBERA_OK);
        if (teleport) LIBERAFX_CHECK(libera_frame_inputs_report_discontinuity(inputs, LIBERA_DISCONTINUITY_TELEPORT) == LIBERA_OK);
        LIBERAFX_CHECK(libera_frame_inputs_advance(inputs, host, time, delta, nullptr, nullptr) == LIBERA_OK);
    }
    // Plays `frames` frames of 1 / fps with the owner on its way.
    void fly(int fps, int frames, double speed = kLbSpeed, double turn = kLbTurn)
    {
        advance(0, 0, ownerAt(0, speed, turn));
        for (auto frame = 1; frame <= frames; ++frame) advance(static_cast<double>(frame) / fps, 1.0 / fps, ownerAt(static_cast<double>(frame) / fps, speed, turn));
    }
    void drawLastStep() { LIBERAFX_CHECK(libera_spawnable_host_set_render_interpolation(host, 0) == LIBERA_OK); }
    void quality(std::uint8_t tier) { LIBERAFX_CHECK(libera_spawnable_host_set_quality(host, 1, tier, 1, ++serial) == LIBERA_OK); }
    void freeze(bool on) { LIBERAFX_CHECK(libera_spawnable_host_set_frozen(host, on ? 1 : 0) == LIBERA_OK); }
    void pause(bool on) { LIBERAFX_CHECK(libera_spawnable_host_set_owner_state(host, 0, on ? 1 : 0) == LIBERA_OK); }
    std::vector<Particle> read(const Id& system) const
    {
        auto out = std::vector<Particle>{};
        for (;;) {
            LiberaCpuParticleSnapshot snapshots[256]{};
            LiberaCpuParticleTiming timings[256]{};
            auto written = 0u;
            LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_read(host, kLbRoot, 0, system.data(),
                static_cast<std::uint32_t>(out.size()), snapshots, timings, 256, &written) == LIBERA_OK);
            for (auto index = 0u; index < written; ++index)
                out.push_back({snapshots[index].id, {snapshots[index].position[0], snapshots[index].position[1], snapshots[index].position[2]}, timings[index].age});
            if (written < 256) break;
        }
        std::sort(out.begin(), out.end(), [](const Particle& a, const Particle& b) { return a.id < b.id; });
        return out;
    }
    // Row 0 .. 7 of the GPU system's births of `step`; false when they are not spread.
    bool gpu(const Id& system, std::uint32_t step, std::array<float, 32>& rows) const
    {
        auto spread = std::int32_t{};
        LIBERAFX_CHECK(libera_spawnable_host_gpu_birth_spread(host, nullptr, 0, system.data(), step, rows.data(), &spread) == LIBERA_OK);
        return spread != 0;
    }

private:
    LiberaSpawnableHostHandle host{};
    LiberaFrameInputsHandle inputs = nullptr;
    std::uint64_t serial = 0;
};

struct Fixture final {
    std::vector<std::uint8_t> free, fixed, together;
    Id cpu{}, gpu{}, mixed{}, brief{}, off{}, follow{};
};

std::vector<std::uint8_t> readFile(const std::filesystem::path& path)
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    return {std::istreambuf_iterator<char>(file), {}};
}

// #632: every fixed step reads the owner at its own time, on the line between two frames. So at any frame rate, also one that does not match
// the steps and one that changes, a birth is where the owner was at its moment and inherits how fast the owner goes: within 1 percent, and on
// a curve within what the line between two frames leaves of it. In the step of a teleport nothing is inherited.
void trueSpeed(const Fixture& fixture, const std::filesystem::path& directory)
{
    constexpr auto kLbStep = 1.0 / 60, kLbRadius = 2.0, kLbSpin = 3.141592653589793;
    const auto inherit = readId(directory / "stopped-births.txt", "inherit");
    const auto package = readFile(directory / "stopped-births-fixed.lfxp");
    struct Path final { const char* name; double speed; bool bends; bool jumps; };
    for (const auto& path : {Path{"straight", kLbSpeed, false, false}, Path{"curved", kLbRadius * kLbSpin, true, false}, Path{"teleport", kLbSpeed, false, true}})
        for (const auto fps : {24, 30, 60, 75, 90, 144, 0}) { // 0: a frame time that changes
            const auto length = [fps](int frame) { return fps ? 1.0 / fps : std::array<double, 7>{0.011, 0.023, 0.016, 0.0071, 0.041, 0.0167, 0.0293}[frame % 7]; };
            const auto placeAt = [&](double t) {
                auto owner = ownerAt(t, path.bends ? 0 : path.speed, 0);
                if (path.bends) owner[3] += kLbRadius * std::sin(kLbSpin * t), owner[7] += kLbRadius * (1 - std::cos(kLbSpin * t));
                if (path.jumps && t > 0.25) owner[3] += 500;
                return owner;
            };
            auto births = Player(fixture.fixed), speeds = Player(package);
            births.drawLastStep();
            speeds.drawLastStep();
            speeds.quality(2);
            births.advance(0, 0, placeAt(0));
            speeds.advance(0, 0, placeAt(0));
            auto now = 0.0, worst = 0.0, longest = 0.0, jumpBefore = 0.0, jumpAfter = 0.0;
            auto measured = 0, still = 0;
            auto before = std::vector<Particle>{};
            for (auto frame = 0; now < 0.6; ++frame) {
                const auto delta = length(frame), last = now;
                now += delta;
                longest = std::max(longest, delta);
                const auto jump = path.jumps && last <= 0.25 && now > 0.25;
                if (jump) jumpBefore = last, jumpAfter = now;
                births.advance(now, delta, placeAt(now), jump);
                speeds.advance(now, delta, placeAt(now), jump);
                const auto after = speeds.read(inherit);
                for (const auto& old : before)
                    for (const auto& particle : after) {
                        if (particle.id != old.id || particle.age <= old.age) continue;
                        const auto born = now - particle.age; // at most one step early
                        const auto time = (particle.age - old.age) / kLbStep;
                        // Its Velocity is the way of the emitter in a step, so that is what it flies in a second.
                        const auto x = (particle.position[0] - old.position[0]) / time / kLbStep / kLbStep, y = (particle.position[1] - old.position[1]) / time / kLbStep / kLbStep;
                        const auto speed = std::hypot(x, y);
                        if (path.jumps && born > jumpBefore - kLbStep && born < jumpAfter + kLbStep) { // in the step of the teleport or beside it
                            still += speed < 1e-6;
                            LIBERAFX_CHECK(speed < path.speed * 1.01);
                            continue;
                        }
                        worst = std::max(worst, std::fabs(speed / path.speed - 1));
                        if (path.bends) {
                            const auto turn = kLbSpin * born;
                            LIBERAFX_CHECK(std::hypot(x - path.speed * std::cos(turn), y - path.speed * std::sin(turn)) < path.speed * kLbSpin * (longest + 2 * kLbStep));
                        }
                        ++measured;
                    }
                before = after;
            }
            if (worst >= 0.01) std::cout << path.name << ", " << fps << " frames a second: an inherited speed is " << worst * 100 << " percent wrong\n";
            LIBERAFX_CHECK(measured > 100 && worst < 0.01 && (!path.jumps || still > 0));
            if (path.jumps) continue;
            auto farthest = 0.0;
            for (const auto& particle : births.read(fixture.cpu)) {
                const auto born = static_cast<double>(particle.id) / kLbRate;
                const auto should = placed(placeAt(born), particle.age);
                farthest = std::max(farthest, std::hypot(particle.position[0] - should[0], particle.position[1] - should[1], particle.position[2] - should[2]));
            }
            const auto bend = path.bends ? kLbRadius * kLbSpin * kLbSpin * (longest + kLbStep) * (longest + kLbStep) / 8 : 0; // a line between two points of a circle
            if (farthest >= kLbNear + bend) std::cout << path.name << ", " << fps << " frames a second: a birth is " << farthest << " m from its place\n";
            LIBERAFX_CHECK(farthest < kLbNear + bend);
        }
    std::cout << "PASS: in fixed steps births have the place and the speed of the emitter at any frame rate\n";
}

// Every particle is where its own moment of birth puts it, with the age it has, whatever the frame rate.
void even(const Fixture& fixture)
{
    for (const auto fps : {30, 60, 120}) {
        auto player = Player(fixture.free);
        player.fly(fps, fps / 2);
        const auto particles = player.read(fixture.cpu);
        LIBERAFX_CHECK(particles.size() + 1 >= kLbRate / 2 && particles.size() <= kLbRate / 2);
        for (const auto& particle : particles) {
            const auto born = static_cast<double>(particle.id) / kLbRate;
            LIBERAFX_CHECK(std::fabs(particle.age - (0.5 - born)) < 1e-6);
            LIBERAFX_CHECK(near(particle.position, placed(ownerAt(born), 0.5 - born)));
        }
        // The switch off: all births of a frame at its end.
        auto clumped = 0;
        const auto off = player.read(fixture.off);
        LIBERAFX_CHECK(off.size() == particles.size());
        for (auto index = 1u; index < off.size(); ++index) clumped += near(off[index].position, off[index - 1].position, 1e-6);
        LIBERAFX_CHECK(clumped >= static_cast<int>(off.size()) - fps / 2 - 1);
    }
    std::cout << "PASS: births lie evenly on the way at 30, 60 and 120 frames a second; off keeps them together\n";
}

void teleport(const Fixture& fixture)
{
    constexpr auto kLbFps = 30;
    auto player = Player(fixture.free);
    player.fly(kLbFps, 5);
    const auto before = player.read(fixture.cpu).size();
    auto far = ownerAt(6.0 / kLbFps);
    far[3] += 500;
    player.advance(6.0 / kLbFps, 1.0 / kLbFps, far, true);
    auto rows = std::array<float, 32>{};
    LIBERAFX_CHECK(!player.gpu(fixture.gpu, 0, rows));
    LIBERAFX_CHECK(std::all_of(rows.begin(), rows.end(), [](float value) { return value == 0; }));
    const auto particles = player.read(fixture.cpu);
    LIBERAFX_CHECK(particles.size() > before);
    for (auto index = before; index < particles.size(); ++index)
        LIBERAFX_CHECK(near(particles[index].position, placed(far, 0)) && particles[index].age == 0);
    // The next frame goes on from the new place.
    auto next = ownerAt(7.0 / kLbFps);
    next[3] += 500;
    player.advance(7.0 / kLbFps, 1.0 / kLbFps, next);
    const auto after = player.read(fixture.cpu);
    LIBERAFX_CHECK(after.size() > particles.size());
    for (auto index = particles.size(); index < after.size(); ++index) {
        const auto born = static_cast<double>(after[index].id) / kLbRate;
        auto owner = ownerAt(born);
        owner[3] += 500;
        LIBERAFX_CHECK(near(after[index].position, placed(owner, 7.0 / kLbFps - born)));
    }
    std::cout << "PASS: a teleport spreads nothing, and the next frame starts at the new place\n";
}

void moments(const Fixture& fixture)
{
    // The first step has no way: a host that starts late has all births at its owner.
    {
        auto player = Player(fixture.free);
        player.advance(1.0 / 30, 1.0 / 30, ownerAt(0));
        const auto particles = player.read(fixture.cpu);
        LIBERAFX_CHECK(!particles.empty());
        for (const auto& particle : particles) LIBERAFX_CHECK(near(particle.position, placed(ownerAt(0), 0)) && particle.age == 0);
    }
    // A burst stays together, among births that are spread. Its Delay ends inside a frame, which cuts the frame in two: the
    // owner is at its place of that time, and the births on both sides of the cut are as even as ever.
    {
        constexpr auto kLbFps = 30;
        const auto now = 16.0 / kLbFps;
        auto player = Player(fixture.free);
        player.fly(kLbFps, 16);
        auto together = 0, spread = 0;
        for (const auto& particle : player.read(fixture.mixed)) {
            LIBERAFX_CHECK(near(particle.position, placed(ownerAt(now - particle.age), particle.age)));
            if (particle.age < 1e-6) ++together;
            else if (particle.age < 1.0 / kLbFps - 1e-6) ++spread;
        }
        LIBERAFX_CHECK(together == 6 && spread >= 19 && spread <= 20); // the last birth of the rate comes at the end of the frame too
    }
    // While the effect stands still its owner goes elsewhere: that is no way for births.
    {
        auto player = Player(fixture.free);
        player.fly(30, 6);
        const auto before = player.read(fixture.cpu).size();
        auto far = ownerAt(0.2);
        far[3] += 50;
        player.freeze(true);
        player.advance(7.0 / 30, 1.0 / 30, far);
        player.freeze(false);
        player.advance(8.0 / 30, 1.0 / 30, far);
        const auto particles = player.read(fixture.cpu);
        LIBERAFX_CHECK(particles.size() > before);
        for (auto index = before; index < particles.size(); ++index) LIBERAFX_CHECK(near(particles[index].position, placed(far, 0)));
    }
    // A life that ends inside the step of its birth: only those young enough are left.
    {
        auto player = Player(fixture.free);
        player.fly(30, 6);
        const auto particles = player.read(fixture.brief);
        LIBERAFX_CHECK(particles.size() >= 5 && particles.size() <= 7);
        for (const auto& particle : particles) LIBERAFX_CHECK(particle.age < 0.01);
    }
    // A particle that follows the emitter by its Delta Matrix gets only the way since its birth, so it is at the owner.
    {
        auto player = Player(fixture.free);
        player.fly(30, 6);
        const auto particles = player.read(fixture.follow);
        LIBERAFX_CHECK(particles.size() > 100);
        for (const auto& particle : particles) LIBERAFX_CHECK(near(particle.position, placed(ownerAt(0.2), 0), 1e-3));
    }
    // #502: so is one that is not spread. It is born at the owner's new place, and the emitter has not moved since.
    {
        auto player = Player(fixture.together);
        player.fly(30, 6);
        const auto particles = player.read(fixture.follow);
        LIBERAFX_CHECK(particles.size() > 100);
        for (const auto& particle : particles) LIBERAFX_CHECK(near(particle.position, placed(ownerAt(0.2), 0), 1e-3));
    }
    // Standing still, one birth a step at most (600 a second, 1000 steps): births are whole steps as ever.
    {
        auto player = Player(fixture.free);
        player.fly(1000, 100, 0, 0);
        const auto on = player.read(fixture.cpu), off = player.read(fixture.off);
        LIBERAFX_CHECK(!on.empty() && on.size() == off.size());
        for (auto index = 0u; index < on.size(); ++index) LIBERAFX_CHECK(on[index].position == off[index].position && on[index].age == off[index].age);
        auto rows = std::array<float, 32>{};
        LIBERAFX_CHECK(!player.gpu(fixture.gpu, 0, rows));
    }
    std::cout << "PASS: the first step, a burst, a short life and an emitter that stands still\n";
}

// #624: an emitter that stands still, with a matrix and without one: the births of a long step have the ages of many small ones.
void standing(const Fixture& fixture, const std::filesystem::path& directory)
{
    const auto unwired = readFile(directory / "standing-births.lfxp");
    const auto names = directory / "standing-births.txt";
    const auto cpu = readId(names, "cpu"), gpu = readId(names, "gpu");
    for (const auto wired : {true, false}) {
        const auto system = wired ? fixture.cpu : cpu;
        for (const auto fps : {5, 10, 30, 120}) {
            auto player = Player(wired ? fixture.free : unwired);
            player.fly(fps, fps, 0, 0);
            const auto particles = player.read(system);
            LIBERAFX_CHECK(particles.size() + 1 >= kLbRate && particles.size() <= kLbRate);
            for (const auto& particle : particles) {
                const auto age = 1 - static_cast<double>(particle.id) / kLbRate;
                LIBERAFX_CHECK(std::fabs(particle.age - age) < 1e-6);
                LIBERAFX_CHECK(near(particle.position, {0, 1, 2 * age}));
            }
            // The GPU gets the same times, and is told that there is no way.
            auto rows = std::array<float, 32>{};
            LIBERAFX_CHECK(player.gpu(wired ? fixture.gpu : gpu, 0, rows) && rows[31] == 1 && rows[3] == 0);
            const auto count = static_cast<std::size_t>(rows[0]);
            LIBERAFX_CHECK(count + 1 >= static_cast<std::size_t>(kLbRate / fps) && count <= static_cast<std::size_t>(kLbRate / fps + 1));
            for (auto birth = std::size_t{0}; birth < count; ++birth) {
                const auto part = std::min(1.0, (static_cast<double>(birth) + 1 - rows[1]) * rows[2]);
                LIBERAFX_CHECK(std::fabs(particles[particles.size() - count + birth].age - (1 - part) / fps) < 1e-5);
            }
        }
    }
    auto player = Player(fixture.free);
    player.fly(10, 5, 0, 0);
    const auto now = 0.5;
    // Off: all of one age. A burst stays together, among births that are spread. A life that is over within the step leaves none behind.
    for (const auto& particle : player.read(fixture.off)) {
        const auto steps = particle.age * 10;
        LIBERAFX_CHECK(std::fabs(steps - std::round(steps)) < 1e-6);
    }
    auto together = 0;
    player.advance(now + 0.1, 0.1, ownerAt(0));
    for (const auto& particle : player.read(fixture.mixed)) together += particle.age < 1e-6;
    LIBERAFX_CHECK(together == 6); // the last birth of the rate comes at the end of the frame too
    const auto brief = player.read(fixture.brief);
    LIBERAFX_CHECK(brief.size() >= 5 && brief.size() <= 7);
    // The first step, a jump that the game reports and the step after a rest.
    auto first = Player(fixture.free);
    first.advance(0.1, 0.1, ownerAt(0));
    for (const auto& particle : first.read(fixture.cpu)) LIBERAFX_CHECK(particle.age == 0);
    const auto before = player.read(fixture.cpu).size();
    player.advance(now + 0.2, 0.1, ownerAt(0), true);
    const auto jumped = player.read(fixture.cpu);
    LIBERAFX_CHECK(jumped.size() > before);
    for (auto index = before; index < jumped.size(); ++index) LIBERAFX_CHECK(jumped[index].age == 0);
    std::cout << "PASS: an emitter that stands still gives the births of a long step the ages of small ones\n";
}

// Fixed steps of 1 / 60 s in frames of 1 / 30 s: each step has its own part of the owner's way.
void fixedStep(const Fixture& fixture)
{
    for (const auto fps : {30, 60}) {
        auto player = Player(fixture.fixed);
        player.drawLastStep();
        player.fly(fps, fps / 2);
        const auto particles = player.read(fixture.cpu);
        LIBERAFX_CHECK(particles.size() > kLbRate / 2 - 2 * kLbRate / 60);
        const auto now = 0.5;
        for (const auto& particle : particles) {
            const auto born = static_cast<double>(particle.id) / kLbRate;
            // The owner of a frame is known at its end: up to one step of time may lie between the two.
            const auto shift = particle.age - (now - born);
            LIBERAFX_CHECK(std::fabs(shift) < 1.0 / 60 + 1e-6);
        }
        auto largest = 0.0, smallest = 1e9;
        for (auto index = 1u; index < particles.size(); ++index) {
            const auto gap = std::fabs(particles[index].position[0] - particles[index - 1].position[0]);
            largest = std::max(largest, gap);
            smallest = std::min(smallest, gap);
        }
        LIBERAFX_CHECK(smallest > 0.01 && largest < 0.06); // 20 m/s at 600 a second: 0.033 m, and the particles' own speed
        auto rows = std::array<float, 32>{};
        LIBERAFX_CHECK(player.gpu(fixture.gpu, 0, rows) && (fps == 60 || player.gpu(fixture.gpu, 1, rows)));
    }
    std::cout << "PASS: every fixed step of a frame has its part of the way\n";
}

// The rows a GPU kernel reads say the same as the way itself; the last births of the CPU system are the check.
void gpuRows(const Fixture& fixture)
{
    constexpr auto kLbFps = 30;
    auto player = Player(fixture.free);
    player.fly(kLbFps, 10);
    auto rows = std::array<float, 32>{};
    LIBERAFX_CHECK(player.gpu(fixture.gpu, 0, rows));
    const auto particles = player.read(fixture.cpu);
    const auto count = static_cast<std::size_t>(rows[0]);
    LIBERAFX_CHECK(count >= 19 && count <= 21 && particles.size() > count);
    for (auto birth = std::size_t{0}; birth < count; ++birth) {
        const auto part = std::min(1.0, (static_cast<double>(birth) + 1 - rows[1]) * rows[2]);
        const auto& particle = particles[particles.size() - count + birth];
        LIBERAFX_CHECK(std::fabs(particle.age - (1 - part) / kLbFps) < 1e-5);
        // The matrix at `part`, as LiberaGpuPlaceBirth makes it.
        const auto turn = rows[3] * part, c = std::cos(turn), s = std::sin(turn);
        auto matrix = Matrix{};
        for (auto column = 0u; column < 4; ++column) {
            auto v = std::array<double, 3>{};
            for (auto r = 0u; r < 3; ++r) v[r] = rows[4 + r * 4 + column] + (rows[16 + r * 4 + column] - rows[4 + r * 4 + column]) * part;
            const auto along = (rows[28] * v[0] + rows[29] * v[1] + rows[30] * v[2]) * (1 - c);
            for (auto r = 0u; r < 3; ++r)
                matrix[r * 4 + column] = column == 3 ? v[r] + kLbStart[r]
                    : v[r] * c + (rows[28 + (r + 1) % 3] * v[(r + 2) % 3] - rows[28 + (r + 2) % 3] * v[(r + 1) % 3]) * s + rows[28 + r] * along;
        }
        LIBERAFX_CHECK(near(particle.position, placed(matrix, particle.age)));
    }
    std::cout << "PASS: the GPU rows put each birth where the CPU puts it\n";
}

// #562: particle n lives n / 60 s, a float. Whatever the frame rate, it is gone at the end of the first step that reaches its life:
// the number of the living is the exact one after every step.
void wholeSteps(const std::filesystem::path& directory)
{
    constexpr auto kLbLives = 240; // SpreadBirthsFixtures.LifeSteps
    const auto package = readFile(directory / "life-steps.lfxp");
    const auto system = readId(directory / "life-steps.txt", "cpu");
    for (const auto fps : {24, 30, 60, 120}) {
        auto player = Player(package);
        player.advance(0, 0, ownerAt(0));
        for (auto step = 1; step <= kLbLives * fps / 60; ++step) {
            player.advance(static_cast<double>(step) / fps, 1.0 / fps, ownerAt(0));
            const auto alive = kLbLives - std::min(kLbLives, step * 60 / fps);
            LIBERAFX_CHECK(player.read(system).size() == static_cast<std::size_t>(alive));
        }
    }
    std::cout << "PASS: a life of whole steps ends with its last step\n";
}

// An emitter that goes 10 m while its system is off (a Stop row of the quality tier) or while the effect rests (frozen, advanced by 0
// seconds, or paused and so not advanced at all), and a late start: the births
// after it are where the emitter is, not on a line over those 10 m, and they do not inherit the 10 m as velocity. The
// particles that lived through a rest still follow the emitter by them. In the step of a jump that the game reports Spawn has
// none either (#632; a graph reads it from Owner Discontinuity).
void away(const std::filesystem::path& directory)
{
    const auto names = directory / "stopped-births.txt";
    const auto cpu = readId(names, "cpu"), gpu = readId(names, "gpu"), follow = readId(names, "follow"), inherit = readId(names, "inherit");
    constexpr auto kLbFps = 60; // one fixed step a frame
    constexpr auto kLbStep = kLbSpeed / kLbFps; // the way of one frame, metres
    enum class Gap { Stop, Rest, NoTime, Pause, LateStart };
    for (const auto* name : {"stopped-births.lfxp", "stopped-births-fixed.lfxp"})
        for (const auto gap : {Gap::Stop, Gap::Rest, Gap::NoTime, Gap::Pause, Gap::LateStart}) {
            auto player = Player(readFile(directory / name));
            player.drawLastStep();
            player.quality(2);
            auto frame = gap == Gap::LateStart ? 90 : 0, stood = 0; // stood: the frames in which the clock did not go on
            auto stands = false;
            auto shift = 0.0, here = 0.0, origin = kLbStart[0] + frame * kLbStep; // the effect's origin is its owner's first place
            const auto advance = [&] {
                auto owner = ownerAt(static_cast<double>(frame) / kLbFps, kLbSpeed, 0);
                owner[3] += shift;
                here = owner[3] - origin;
                stood += stands;
                if (!stands || gap == Gap::NoTime)
                    player.advance(static_cast<double>(frame - stood) / kLbFps, frame && !stands ? 1.0 / kLbFps : 0, owner);
                ++frame;
            };
            const auto youngest = [&](const Id& system) {
                const auto all = player.read(system);
                return all.empty() ? std::uint64_t{0} : all.back().id;
            };
            if (gap != Gap::LateStart) {
                while (frame < 20) advance();
                stands = gap == Gap::NoTime || gap == Gap::Pause;
                if (gap == Gap::Stop) player.quality(0);
                else if (gap == Gap::Rest) player.freeze(true);
                else if (gap == Gap::Pause) player.pause(true);
                for (auto count = 0; count < 5; ++count) {
                    shift += 2;
                    advance();
                    LIBERAFX_CHECK(player.read(cpu).empty() == (gap == Gap::Stop));
                }
                stands = false;
                if (gap == Gap::Stop) player.quality(2);
                else if (gap == Gap::Rest) player.freeze(false);
                else if (gap == Gap::Pause) player.pause(false);
            }
            const auto oldest = youngest(cpu), oldestInherited = youngest(inherit);
            advance(); // the first frame back
            if (gap == Gap::LateStart && player.read(cpu).empty()) advance(); // with a fixed step the start has no time
            auto rows = std::array<float, 32>{};
            if (gap != Gap::LateStart) LIBERAFX_CHECK(!player.gpu(gpu, 0, rows));
            auto births = 0;
            for (const auto& particle : player.read(cpu)) {
                if (particle.id <= oldest) continue;
                ++births;
                LIBERAFX_CHECK(std::fabs(particle.position[0] - here) < (gap == Gap::LateStart ? kLbStep : 0) + kLbNear);
            }
            LIBERAFX_CHECK(births > 0);
            for (const auto& particle : player.read(follow)) LIBERAFX_CHECK(std::fabs(particle.position[0] - here) < 1e-3);
            const auto before = player.read(inherit);
            LIBERAFX_CHECK(!before.empty() && before.back().id > oldestInherited);
            advance();
            // From now on births have the way of their own frame, and so has the GPU.
            LIBERAFX_CHECK(player.gpu(gpu, 0, rows) && std::fabs(rows[19] - rows[7] - kLbStep) < 1e-4);
            const auto after = player.read(inherit);
            for (const auto& old : before) {
                if (old.id <= oldestInherited) continue;
                const auto same = std::find_if(after.begin(), after.end(), [&](const Particle& particle) { return particle.id == old.id; });
                LIBERAFX_CHECK(same != after.end());
                LIBERAFX_CHECK(std::fabs(same->position[0] - old.position[0]) * kLbFps < kLbStep + 1e-3);
            }
        }
    auto player = Player(readFile(directory / "stopped-births.lfxp"));
    for (auto frame = 0; frame < 20; ++frame) player.advance(static_cast<double>(frame) / kLbFps, frame ? 1.0 / kLbFps : 0, ownerAt(0));
    auto far = ownerAt(0);
    far[3] += 10;
    const auto oldest = player.read(inherit).back().id;
    player.advance(20.0 / kLbFps, 1.0 / kLbFps, far, true);
    const auto before = player.read(inherit);
    player.advance(21.0 / kLbFps, 1.0 / kLbFps, far);
    const auto after = player.read(inherit);
    LIBERAFX_CHECK(before.back().id > oldest);
    for (const auto& old : before)
        for (const auto& particle : after)
            if (old.id == particle.id && old.id > oldest) LIBERAFX_CHECK(std::fabs((particle.position[0] - old.position[0]) * kLbFps) < 1e-6);
    std::cout << "PASS: births after a stop, a rest and a late start are at the emitter and do not fly away, nor those of a reported jump\n";
}

// #632: a frame of one second has 4 fixed steps, the rest of its time is dropped, and the emitter goes on as fast as before. A birth in
// it inherits that speed and not 15 times as much. The births lie along the whole way, and what follows the emitter goes the whole way.
void longFrame(const std::filesystem::path& directory)
{
    constexpr auto kLbFps = 60;
    constexpr auto kLbStep = kLbSpeed / kLbFps; // the way of one step, metres; the velocity of "inherit", in metres a second
    const auto names = directory / "stopped-births.txt";
    const auto cpu = readId(names, "cpu"), gpu = readId(names, "gpu"), follow = readId(names, "follow"), inherit = readId(names, "inherit");
    for (const auto seconds : {0.1, 1.0}) {
        auto player = Player(readFile(directory / "stopped-births-fixed.lfxp"));
        player.drawLastStep();
        const auto advance = [&](double time, double delta) { player.advance(time, delta, ownerAt(time, kLbSpeed, 0)); };
        for (auto frame = 0; frame <= 20; ++frame) advance(static_cast<double>(frame) / kLbFps, frame ? 1.0 / kLbFps : 0);
        const auto oldest = player.read(inherit).back().id, oldestPlaced = player.read(cpu).back().id;
        const auto now = 20.0 / kLbFps + seconds, went = kLbSpeed * seconds;
        advance(now, seconds);
        const auto before = player.read(inherit), placed = player.read(cpu);
        auto lowest = 1e9, highest = -1e9, last = -1e9;
        for (const auto& particle : placed) {
            if (particle.id <= oldestPlaced) continue;
            lowest = std::min(lowest, particle.position[0]);
            highest = std::max(highest, particle.position[0]);
            if (last > -1e9) LIBERAFX_CHECK(particle.position[0] - last < went / 30); // no gap
            last = particle.position[0];
        }
        LIBERAFX_CHECK(highest - lowest > went * 0.9);
        for (const auto& particle : player.read(follow)) LIBERAFX_CHECK(std::fabs(particle.position[0] - kLbSpeed * now) < 1e-3);
        auto rows = std::array<float, 32>{};
        LIBERAFX_CHECK(player.gpu(gpu, 3, rows) && std::fabs(rows[19] - rows[7] - went / 4) < 1e-3);
        advance(now + 1.0 / kLbFps, 1.0 / kLbFps);
        const auto after = player.read(inherit);
        auto births = 0;
        for (const auto& old : before) {
            const auto same = std::find_if(after.begin(), after.end(), [&](const Particle& particle) { return particle.id == old.id; });
            LIBERAFX_CHECK(same != after.end());
            births += old.id > oldest;
            const auto speed = (same->position[0] - old.position[0]) * kLbFps;
            if (std::fabs(speed - kLbStep) >= 2e-3) std::cout << "a particle flies " << speed << " m/s after a frame of " << seconds << " s, the emitter's is " << kLbStep << '\n';
            LIBERAFX_CHECK(std::fabs(speed - kLbStep) < 2e-3);
        }
        LIBERAFX_CHECK(births > 30);
    }
    std::cout << "PASS: births of a frame that drops time inherit the speed of the emitter, along its whole way\n";
}

// The way itself: exact ends, scale, half a turn, matrices that cannot be inverted or are mirrored.
void way()
{
    using namespace liberafx::birth_spread;
    const auto from = ownerAt(0.1);
    auto to = ownerAt(0.4);
    for (auto r = 0u; r < 3; ++r)
        for (auto c = 0u; c < 3; ++c) to[r * 4 + c] *= 3; // 3 times as large
    const auto path = makeWay(from, to);
    const auto start = path.at(0), middle = path.at(0.5), end = path.at(1);
    for (auto index = 0u; index < 12; ++index) LIBERAFX_CHECK(std::fabs(start[index] - from[index]) < 1e-12 && end[index] == to[index]);
    const auto rest = path.rest(0.5); // middle, then the rest, is the end
    for (auto r = 0u; r < 3; ++r)
        for (auto c = 0u; c < 4; ++c)
            LIBERAFX_CHECK(std::fabs(rest[r * 4] * middle[c] + rest[r * 4 + 1] * middle[4 + c] + rest[r * 4 + 2] * middle[8 + c] +
                (c == 3 ? rest[r * 4 + 3] : 0) - end[r * 4 + c]) < 1e-9);
    const auto turned = ownerAt(0.25);
    for (auto index = 0u; index < 12; ++index)
        LIBERAFX_CHECK(std::fabs(middle[index] - turned[index] * (index % 4 == 3 ? 1 : 2)) < 1e-9);
    auto flat = to;
    for (auto c = 0u; c < 3; ++c) flat[c] = 0;
    auto mirrored = from;
    for (auto r = 0u; r < 3; ++r) mirrored[r * 4] = -mirrored[r * 4];
    for (const auto& other : {flat, mirrored}) {
        const auto even = makeWay(from, other);
        LIBERAFX_CHECK(even.angle == 0);
        const auto half = even.at(0.5);
        for (auto index = 0u; index < 12; ++index) LIBERAFX_CHECK(std::fabs(half[index] - 0.5 * (from[index] + other[index])) < 1e-12);
    }
    const auto half = makeWay(ownerAt(0), ownerAt(1)).at(0.5); // half a turn: either way round, still a rotation
    for (auto c = 0u; c < 3; ++c)
        LIBERAFX_CHECK(std::fabs(half[c] * half[c] + half[4 + c] * half[4 + c] + half[8 + c] * half[8 + c] - 1) < 1e-6);
    std::cout << "PASS: the way between two matrices\n";
}
} // namespace

int main(int argc, char** argv)
{
    way();
    const auto directory = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
    if (directory.empty() || !std::filesystem::exists(directory / "spread-births.txt")) {
        std::cout << "SKIP: no spread births fixtures\n";
        return 77;
    }
    const auto ids = directory / "spread-births.txt";
    const auto fixture = Fixture{readFile(directory / "spread-births.lfxp"), readFile(directory / "spread-births-fixed.lfxp"),
        readFile(directory / "spread-births-off.lfxp"),
        readId(ids, "cpu"), readId(ids, "gpu"), readId(ids, "mixed"), readId(ids, "short"), readId(ids, "off"), readId(ids, "follow")};
    even(fixture);
    teleport(fixture);
    moments(fixture);
    fixedStep(fixture);
    gpuRows(fixture);
    wholeSteps(directory);
    standing(fixture, directory);
    trueSpeed(fixture, directory);
    away(directory);
    longFrame(directory);
    return 0;
}
