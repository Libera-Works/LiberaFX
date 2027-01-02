// #135: nothing may grow because an effect plays for long. An effect with Spawnable Groups starts instances for as long as it plays, and a
// list that keeps something of each of them grows for ever: unseen in a short test, and slow when somebody goes over it in every frame.
// Plays every converted sample and some small packages, and compares the bytes that Core holds (operator new, so every list counts, also
// one that nobody thought of) at the quietest moment of a minute and of later, longer times.
//   liberafx_long_play_memory_tests                  the small packages, and that the test finds a list that grows
//   liberafx_long_play_memory_tests <folder> [name]  the samples; name: only those whose name has it in it. -v names every one,
//                                                   -long plays sixteen times as long (trails that live for a quarter of an hour)
#include "../CountingAllocator.h"
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbNamedIo.h"
#include "liberafx/engine/Renderer/LbDrawVisibility.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {
using namespace liberafx;

constexpr auto kLbStep = 0.1;           // seconds; an effect with fixed steps makes more of it
constexpr auto kLbSignalEvery = 5u;     // steps
constexpr auto kLbGrowth = std::int64_t{256}; // bytes from one time to the next: less than that is not followed
constexpr double kLbTimes[] = {60, 120, 240, 480}; // each is the end of a time; its second half is looked at
// A Spawnable Group without a Life Time goes on until the effect stops, in an engine too: nothing but Core ends an instance. It runs up to the
// limit, and then a start is left out and counted. A low limit is reached in the first minute, so what such an effect holds stands still.
constexpr auto kLbMostInstances = std::size_t{64};
auto longer = 1.0;

struct Outcome final {
    std::vector<std::int64_t> quietest; // of each time
    std::uint64_t instances = 0;
    std::uint64_t early = 0; // instances until the end of the second time, which every play reaches: how long it goes on then depends on the bytes
    std::size_t live = 0; // instances at the end
    bool ended = false, failed = false;
    auto grows() const -> bool
    {
        if (ended || failed || quietest.size() < std::size(kLbTimes)) return false;
        for (auto at = std::size_t{1}; at < quietest.size(); ++at)
            if (quietest[at] < quietest[at - 1] + kLbGrowth) return false;
        return true;
    }
};

// As an engine plays it: takes every event, fires the effect's Signals, and asks of each instance's draw whether it is to be built.
// group: one to start an instance of with each Signal. eachSpawn: what a faulty list would keep.
auto play(const SpawnablePackage& data, const std::uint8_t* group = nullptr, const std::function<void(std::uint64_t)>& eachSpawn = {}) -> Outcome
{
    auto out = Outcome{};
    out.quietest.reserve(std::size(kLbTimes));
    auto count = std::size_t{};
    const auto* nodes = cpuEmitterNodes(count);
    auto host = std::unique_ptr<SpawnableHost>{};
    auto options = SpawnableHostOptions{};
    options.maxActivePerTemplate = kLbMostInstances;
    if (SpawnableHost::create(data, options, nodes, count, host) != Result::Ok || host->setSeed(7) != Result::Ok) return out.failed = true, out;
    auto tracker = visibility::DrawVisibilityTracker{};
    auto live = std::vector<std::uint64_t>{};
    live.reserve(4096); // not a part of what is measured
    auto frame = std::uint64_t{};
    for (const auto until : kLbTimes) {
        auto least = INT64_MAX;
        const auto last = static_cast<std::uint64_t>(until * longer / kLbStep + 0.5);
        const auto first = frame, from = first + (last - first) / 2;
        while (frame < last) {
            ++frame;
            if (host->advance(static_cast<double>(frame) * kLbStep, kLbStep) != Result::Ok) return out.failed = true, out;
            auto event = SpawnableHostEvent{};
            while (host->popEvent(event)) {
                if (event.kind == SpawnableHostEventKind::Spawn) {
                    ++out.instances;
                    if (live.size() < live.capacity()) live.push_back(event.instanceId);
                    if (eachSpawn) eachSpawn(event.instanceId);
                }
                else if (event.kind == SpawnableHostEventKind::Destroy || event.kind == SpawnableHostEventKind::ForceTerminated)
                    live.erase(std::remove(live.begin(), live.end(), event.instanceId), live.end());
            }
            auto io = NamedIoEvent{};
            while (host->popGameIoEvent(io)) {}
            if (host->rootFinished() && host->activeCount() == 0) return out.ended = true, out;
            if (frame % kLbSignalEvery == 0 && group && host->dispatchSignal(group) != Result::Ok) return out.failed = true, out;
            if (frame % kLbSignalEvery == 0)
                for (const auto& port : data.gameIoPorts)
                    if (port.kind == static_cast<std::uint8_t>(NamedIoKind::InputSignal)) {
                        constexpr double kLbValues[16]{1, 1, 1, 1};
                        for (auto width : {1u, 2u, 3u, 4u})
                            if (host->fireGameSignal(port.name.c_str()) == Result::Ok ||
                                host->fireGameSignal(port.name.c_str(), kLbValues, width) == Result::Ok) break;
                    }
            tracker.beginFrame(frame, true);
            for (const auto instance : live) (void)tracker.update(instance, instance % 2 == 0);
            if (frame > from) least = std::min(least, counting_allocator::liveBytes());
        }
        out.quietest.push_back(least);
        if (out.quietest.size() == 2) out.early = out.instances;
        // The first two times tell enough of an effect that does not grow.
        if (out.quietest.size() > 1 && least < out.quietest[out.quietest.size() - 2] + kLbGrowth) break;
    }
    out.live = live.size();
    return out;
}

auto text(const Outcome& outcome) -> std::string
{
    auto line = std::to_string(outcome.instances) + " instances (" + std::to_string(outcome.early) + " in the first two times), " + std::to_string(outcome.live) + " live at the end, bytes";
    for (const auto bytes : outcome.quietest) line += ' ' + std::to_string(bytes);
    return line + (outcome.ended ? " (ends)" : outcome.failed ? " (cannot play here)" : "");
}

// Without fixtures: groups that start an instance twice a second, and the same with a list that forgets nothing.
void smallPackages()
{
    // early: how many instances it starts in the first two times, the same with every compiler.
    struct Case final { const char* name; SpawnablePackage data; bool signals; std::uint64_t early; };
    // In "delayed" the end of an instance starts the next one: with more Signals there would be more of them each time, for ever.
    const Case cases[] = {{"listening", scope_life_packages::listening(), true, 240}, {"delayed", scope_life_packages::listening(true), false, 27},
        {"launch", scope_life_packages::launch(), true, 473}, {"nested", scope_life_packages::nested(), true, 480}};
    const auto group = scoped_package_fixture::id(42);
    for (const auto& item : cases) {
        auto data = item.data;
        data.autoDestroyWhenIdle = false;
        const auto* signal = item.signals ? group.data() : nullptr;
        const auto good = play(data, signal);
        std::printf("%s: %s\n", item.name, text(good).c_str());
        LIBERAFX_CHECK(!good.failed && !good.ended && good.early == item.early && !good.grows());
        auto kept = std::vector<std::array<std::uint64_t, 4>>{};
        const auto keeps = play(data, signal, [&kept](std::uint64_t instance) { kept.push_back({instance}); });
        std::printf("  with a list of every instance: %s\n", text(keeps).c_str());
        LIBERAFX_CHECK(keeps.early == item.early && keeps.grows());
    }
    auto endless = scope_life_packages::listening();
    endless.autoDestroyWhenIdle = false;
    endless.templates[0].lifecycle->lifeNodeId.reset();
    const auto full = play(endless, group.data());
    std::printf("without a Life Time: %s\n", text(full).c_str());
    LIBERAFX_CHECK(!full.failed && !full.ended && full.live == kLbMostInstances && full.instances == kLbMostInstances && !full.grows());
}

auto samples(const std::filesystem::path& folder, const std::string& only, bool tell) -> bool
{
    auto files = std::vector<std::filesystem::path>{};
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder))
        if (entry.path().extension() == ".lfxp" && entry.path().stem().string().find(only) != std::string::npos) files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    auto played = 0u, withGroups = 0u, grown = 0u, refused = 0u, cannot = 0u;
    for (const auto& file : files) {
        auto input = std::ifstream(file, std::ios::binary);
        const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), {});
        auto data = SpawnablePackage{};
        if (loadSpawnablePackage(bytes.data(), bytes.size(), data) != Result::Ok) { ++refused; continue; }
        data.autoDestroyWhenIdle = false; // it plays on, and a Signal may start it again
        const auto start = std::chrono::steady_clock::now();
        const auto outcome = play(data);
        const auto took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        ++played;
        withGroups += outcome.instances > 0 ? 1u : 0u;
        grown += outcome.grows() ? 1u : 0u;
        cannot += outcome.failed ? 1u : 0u;
        if (tell || outcome.grows() || outcome.failed)
            std::printf("%s%s: %s, %.2f s\n", outcome.grows() ? "GROWS " : "", file.stem().string().c_str(), text(outcome).c_str(), took);
    }
    std::printf("%u played, %u with instances, %u grow; %u need an engine, %u do not load\n", played, withGroups, grown, cannot, refused);
    return played > cannot && withGroups > 0 && grown == 0;
}
} // namespace

auto main(int count, char** arguments) -> int
{
    auto tell = false;
    auto words = std::vector<std::string>{};
    for (auto index = 1; index < count; ++index)
        if (std::string(arguments[index]) == "-v") tell = true;
        else if (std::string(arguments[index]) == "-long") longer = 16;
        else words.emplace_back(arguments[index]);
    if (words.empty()) {
        smallPackages();
        return EXIT_SUCCESS;
    }
    return samples(words[0], words.size() > 1 ? words[1] : std::string{}, tell) ? EXIT_SUCCESS : EXIT_FAILURE;
}
