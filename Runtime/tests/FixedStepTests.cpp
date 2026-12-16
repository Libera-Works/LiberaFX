// #147 Fixed step, the C ABI the engines use to run GPU programs once per step (docs/design/time-determinism.md,
// "GPU per step"): libera_spawnable_host_fixed_step_info / _fixed_step_time / _watch_fixed_step_value /
// _fixed_step_value. The fixture's GPU emission total (30 per second, bursts of 5 and 3 inside a 30 fps frame) is
// watched at Play; at 30 and 60 fps every step reports its end time n / 60 and the counter Core recorded after it,
// the same at both rates. Fixture: `CommentImageSmokeTests --fixed-step-fixtures <root>/fixed-step` (fixed-step.lfxp
// and fixed-step.txt). Without the fixture folder the test skips (77).
#include "liberafx/LbInterop.h"
#include "TestCheck.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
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
    LIBERAFX_CHECK(libera_spawnable_host_watch_fixed_step_value(host, counter.data()) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_watch_fixed_step_value(host, counter.data()) == LIBERA_OK); // watching twice is fine
    LIBERAFX_CHECK(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
    auto info = LiberaFixedStepInfo{};
    LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(host, &info) == LIBERA_OK);
    LIBERAFX_CHECK(info.stepSeconds == 1.0 / kLbRate && info.stepsLastAdvance == 0);
    auto value = LiberaValue{};
    auto time = 0.0;
    LIBERAFX_CHECK(libera_spawnable_host_fixed_step_value(host, nullptr, 0, counter.data(), 0, &value) != LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_fixed_step_time(host, 0, &time) != LIBERA_OK);
    auto counters = std::vector<double>{};
    for (auto frame = 1; frame <= fps; ++frame) {
        LIBERAFX_CHECK(libera_spawnable_host_advance(host, static_cast<double>(frame) / fps, 1.0 / fps) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(host, &info) == LIBERA_OK);
        for (auto step = 0u; step < info.stepsLastAdvance; ++step) {
            LIBERAFX_CHECK(libera_spawnable_host_fixed_step_time(host, step, &time) == LIBERA_OK);
            const auto n = counters.size() + 1;
            LIBERAFX_CHECK(std::abs(time - static_cast<double>(n) / kLbRate) < 1e-9);
            LIBERAFX_CHECK(libera_spawnable_host_fixed_step_value(host, nullptr, 0, counter.data(), step, &value) == LIBERA_OK);
            counters.push_back(value.x);
        }
        LIBERAFX_CHECK(libera_spawnable_host_fixed_step_time(host, info.stepsLastAdvance, &time) != LIBERA_OK);
    }
    LIBERAFX_CHECK(libera_spawnable_host_fixed_step_info(LiberaSpawnableHostHandle{}, &info) != LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    return counters;
}
} // namespace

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
    return 0;
}
