#pragma once

// Runs a compute kernel of a shader's own text as C++ (LbLslCpp.h) for every cell of a grid, its slices on a few threads.

#include "LbLslCpp.h"

#include <thread>
#include <vector>

namespace liberafx::gpu_reference
{
template <typename Kernel>
auto dispatch(int w, int h, int d, int threads, const Kernel& kernel) -> void
{
#if defined(__SANITIZE_ADDRESS__)
    threads = 1; // AddressSanitizer keeps a record of every thread that ever ran, and this starts new ones for each dispatch.
#endif
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    threads = 1; // the build for the web cannot start a thread
#endif
    const auto part = [&](int worker) {
        for (auto z = worker; z < d; z += threads)
            for (auto y = 0; y < h; ++y)
                for (auto x = 0; x < w; ++x) kernel(uint3(uint(x), uint(y), uint(z)));
    };
    if (threads <= 1) return part(0);
    auto workers = std::vector<std::thread>{}; // #259 exempt: only tests include this header, no game does
    for (auto worker = 0; worker < threads; ++worker) workers.emplace_back(part, worker);
    for (auto& worker : workers) worker.join();
}
} // namespace liberafx::gpu_reference
