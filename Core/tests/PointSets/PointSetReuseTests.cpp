// An effect from a pool starts with the Point Sets of a new one, whatever the last one left (#193): Particle Points,
// Event Points and the CPU copy of a GPU source hold nothing of the last life, and the second life has the same points in
// every frame. Arguments: the compiled samples and the Point Set fixtures.
#include "../TestCheck.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/LiberaFX.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

namespace point_set_reuse_tests_detail {
using Points = std::vector<std::vector<float>>; // one entry a Point Set (empty for a curve)

// A pool of one host, so every life gets the same one.
struct Pool final {
    LiberaSpawnableHostPoolHandle pool = 0;
    LiberaSpawnableHostHandle host = 0;

    explicit Pool(const std::filesystem::path& path)
    {
        auto file = std::ifstream(path, std::ios::binary);
        LIBERAFX_CHECK(file.good());
        const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
        auto options = LiberaSpawnableHostPoolOptions{1, 1, 1024, 10000, 8, 0, 64 * 1024 * 1024, 1};
        LIBERAFX_CHECK(libera_spawnable_host_pool_create(bytes.data(), bytes.size(), &options, &pool) == LIBERA_OK);
    }
    ~Pool() { (void)libera_spawnable_host_pool_release(pool); }
    void acquire() { LIBERAFX_CHECK(libera_spawnable_host_pool_acquire(pool, &host) == LIBERA_OK); }
    void release() { LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK); }

    Points points() const
    {
        auto out = Points{};
        for (auto set = 0u; set < 64; ++set)
        {
            auto floats = std::uint64_t{}, indexCount = std::uint64_t{};
            auto primitive = std::uint32_t{};
            const auto size = libera_spawnable_host_point_set_freeze(host, set, nullptr, 0, &floats, nullptr, 0, &indexCount, &primitive);
            auto values = std::vector<float>(size == LIBERA_OK || size == LIBERA_INSUFFICIENT_WORK ? floats : 0);
            auto indices = std::vector<std::uint32_t>(values.empty() ? 0 : indexCount);
            if (!values.empty())
                LIBERAFX_CHECK(libera_spawnable_host_point_set_freeze(host, set, values.data(), values.size(), &floats, indices.data(),
                    indices.size(), &indexCount, &primitive) == LIBERA_OK);
            out.push_back(std::move(values));
        }
        return out;
    }
    std::vector<Points> life(int frames)
    {
        auto out = std::vector<Points>{};
        acquire();
        out.push_back(points());
        for (auto frame = 0; frame < frames; ++frame)
        {
            LIBERAFX_CHECK(libera_spawnable_host_advance(host, frame / 30.0, frame == 0 ? 0 : 1 / 30.0) == LIBERA_OK);
            out.push_back(points());
        }
        release();
        return out;
    }
};

// The first life ends in a frame that leaves points in a set that a new effect has empty (for events: a frame with one).
void runParticles(const std::filesystem::path& path)
{
    constexpr auto kShortest = 20, kLongest = 120;
    auto frames = 0;
    {
        auto probe = Pool{path};
        const auto life = probe.life(kLongest);
        for (auto frame = kShortest; frame <= kLongest && frames == 0; ++frame)
            for (auto set = std::size_t{}; set < life[0].size(); ++set)
                if (life[0][set].empty() && !life[frame][set].empty()) frames = frame;
    }
    LIBERAFX_CHECK(frames > 0);
    auto pool = Pool{path};
    const auto first = pool.life(frames), second = pool.life(frames);
    LIBERAFX_CHECK(second[0] == first[0]);
    LIBERAFX_CHECK(second == first);
}

// The CPU copy of a GPU source, as the engine's read-back delivers it.
void runGpuReadBack(const std::filesystem::path& path)
{
    const std::uint8_t root[16]{};
    auto pool = Pool{path};
    pool.acquire();
    const auto start = pool.points();
    auto particle = liberafx::gpu_point_set::Particle{};
    const auto write = [&](std::uint32_t offset, auto value) { std::memcpy(reinterpret_cast<std::uint8_t*>(&particle) + offset, &value, sizeof(value)); };
    write(liberafx::gpu::kLbGpuParticlePositionOffset, 3.0f); // x
    write(liberafx::gpu::kLbGpuParticleLifetimeOffset, 1.0f);
    write(liberafx::gpu::kLbGpuParticleAliveOffset, 1u);
    auto filled = 0;
    for (auto set = 0u; set < start.size(); ++set)
    {
        auto wanted = std::uint32_t{};
        if (libera_spawnable_host_gpu_point_set_read_back(pool.host, root, 0, set, &wanted) != LIBERA_OK || wanted == 0) continue;
        // The set takes only a region of its own capacity; a GPU topology takes none of these.
        auto region = std::vector<std::uint32_t>{};
        for (auto capacity = 1u; capacity <= 65536; ++capacity)
        {
            auto words = std::uint64_t{};
            (void)libera_gpu_point_set_reference_particles(&particle, 1, capacity, 0, nullptr, 0, &words);
            region.resize(words);
            LIBERAFX_CHECK(libera_gpu_point_set_reference_particles(&particle, 1, capacity, 0, region.data(), words, &words) == LIBERA_OK);
            if (libera_spawnable_host_set_gpu_point_set(pool.host, root, 0, set, region.data(), region.size()) != LIBERA_OK) continue;
            ++filled;
            break;
        }
    }
    LIBERAFX_CHECK(filled > 0 && pool.points() != start);
    pool.release();
    pool.acquire();
    LIBERAFX_CHECK(pool.points() == start);
    pool.release();
}
}

int main(int argc, char** argv)
{
    using namespace point_set_reuse_tests_detail;
    if (argc != 3) return 77;
    const auto samples = std::filesystem::path{argv[1]}, pointSets = std::filesystem::path{argv[2]};
    runParticles(pointSets / "particle-points.lfxp");
    runParticles(samples / "CpuPointSetFireworks.lfxp");
    runGpuReadBack(pointSets / "gpu-point-set-source.lfxp");
    std::cout << "Point Sets of a reused effect passed.\n";
    return 0;
}
