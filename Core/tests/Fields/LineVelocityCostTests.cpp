// #350: what an effect holds and allocates when a Derived Field reads the lines of a Trail, and when a Line Velocity Field
// does (docs/design/line-velocity-field.md, Cost). The two packages differ in the kind of that Field only.
#include "../CountingAllocator.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbPreparedPlayback.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace
{
using namespace liberafx;
namespace counting = counting_allocator;

struct Cost final
{
    std::int64_t held = 0;             // after 120 frames, more than before the first one
    std::uint64_t allocations = 0;     // of the last 30 frames
};

Cost play(const std::string &path)
{
    auto stream = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(stream.good());
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    LIBERAFX_CHECK(SpawnableHostPool::create(package, SpawnableHostPoolOptions{}, pool) == Result::Ok);
    auto lease = SpawnableHostLease{};
    SpawnableHost *host = nullptr;
    LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
    auto cost = Cost{};
    const auto before = counting::liveBytes();
    auto warm = std::uint64_t{};
    for (auto frame = 0; frame < 120; ++frame)
    {
        if (frame == 90) warm = counting::allocations();
        LIBERAFX_CHECK(host->advance(frame / 60.0, frame != 0 ? 1 / 60.0 : 0) == Result::Ok);
    }
    cost.allocations = counting::allocations() - warm;
    cost.held = counting::liveBytes() - before;
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
    return cost;
}

// #559: what a Field does not read is told once, in a message with `words`, in one of the frames from `from` to `to`.
void toldOnce(const std::string &path, const char *words, int from, int to)
{
    auto stream = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(stream.good());
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    LIBERAFX_CHECK(SpawnableHostPool::create(package, SpawnableHostPoolOptions{}, pool) == Result::Ok);
    auto lease = SpawnableHostLease{};
    SpawnableHost *host = nullptr;
    LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
    auto told = 0, first = 0;
    for (auto frame = 0; frame < to + 30; ++frame)
    {
        LIBERAFX_CHECK(host->advance(frame / 60.0, frame != 0 ? 1 / 60.0 : 0) == Result::Ok);
        for (auto text = std::string{}; host->nextPointSetMessage(text);)
        {
            std::fprintf(stderr, "frame %d: %s\n", frame, text.c_str());
            if (text.find(words) == std::string::npos) continue;
            ++told;
            first = frame;
        }
    }
    LIBERAFX_CHECK(told == 1 && first >= from && first <= to);
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
}
} // namespace

int main(int argc, char **argv)
{
    if (argc < 2) return 77;
    const auto only = argc > 2 ? std::string(argv[2]) : std::string{};
    // The stream of 4200 particles is born in the first step. 24 lines that get a point a frame have 4096 after 171 frames.
    if (only.empty() || only == "crowded")
        toldOnce(std::string(argv[1]) + "/line-crowded.lfxp", "ribbon segments in reach of one place", 0, 2);
    if (only.empty() || only == "dropped") toldOnce(std::string(argv[1]) + "/line-dropped.lfxp", "takes at most 4096 points", 165, 190);
    if (!only.empty()) return 0;
    const auto derived = play(std::string(argv[1]) + "/line-derived.lfxp");
    const auto velocity = play(std::string(argv[1]) + "/line-velocity.lfxp");
    std::printf("Derived Field: %lld bytes held after 120 frames, %llu allocations in 30 frames; Line Velocity Field: %lld, %llu\n",
                static_cast<long long>(derived.held), static_cast<unsigned long long>(derived.allocations),
                static_cast<long long>(velocity.held), static_cast<unsigned long long>(velocity.allocations));
    LIBERAFX_CHECK(derived.held < velocity.held && derived.allocations <= velocity.allocations);
    // The velocities of two Trails of 120 points: 16 bytes a line point and 24 a captured one, in vectors that grow by halves.
    LIBERAFX_CHECK(velocity.held - derived.held < 64 * 1024);
    return 0;
}
