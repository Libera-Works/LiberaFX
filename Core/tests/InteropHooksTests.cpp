// #139: debug hooks, profile event names and profile apply through the C ABI (liberafx/LbInteropHooks.h,
// liberafx/LbInteropProfile.h).
#include "liberafx/LbInteropHooks.h"
#include "liberafx/LbInteropProfile.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {

int visits = 0;

LiberaResult LIBERA_INTEROP_CALL visit(void* context, const LiberaDebugNodeVisit* node)
{
    require(context == &visits && node && node->structSize == sizeof(LiberaDebugNodeVisit) && node->nodeId);
    for (auto i = uint64_t{}; i < node->inputCount; ++i) require(node->inputs[i].width <= 4);
    ++visits;
    return LIBERA_OK;
}

void profile()
{
    require(std::strcmp(libera_profile_event_name(LIBERA_PROFILE_EVENT_EVALUATE), "Libera.Evaluate") == 0);
    require(std::strcmp(libera_profile_event_name(999), "Libera.Unknown") == 0);
    const auto text = std::string("[limits]\nmaxEffects = 7\nmaxActivePerTemplate = 5\n[tier.Low]\nmaxEffects = 3\n");
    auto handle = LiberaRuntimeProfileHandle{};
    char error[128];
    require(libera_runtime_profile_parse(text.data(), static_cast<uint32_t>(text.size()), &handle, error,
        sizeof(error)) == LIBERA_OK);
    auto host = LiberaSpawnableHostOptions{};
    host.structSize = sizeof(host);
    require(libera_runtime_profile_apply_host(handle, 2, &host) == LIBERA_OK);
    require(host.maxActivePerTemplate == 5 && host.memoryBudgetBytesPerTemplate == 0 && host.eventCapacity == 0);
    auto world = LiberaEffectWorldOptions{};
    world.structSize = sizeof(world);
    require(libera_runtime_profile_apply_world(handle, 2, &world) == LIBERA_OK && world.maximumEffects == 7);
    require(libera_runtime_profile_apply_world(handle, 0, &world) == LIBERA_OK && world.maximumEffects == 3);
    require(libera_runtime_profile_apply_world(handle, 9, &world) == LIBERA_INVALID_ARGUMENT);
    require(libera_runtime_profile_release(handle) == LIBERA_OK);
    require(libera_runtime_profile_apply_host(handle, 2, &host) == LIBERA_INVALID_HANDLE);
}

void debugHook(const char* path)
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good());
    const auto bytes = std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    auto host = LiberaSpawnableHostHandle{};
    require(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 64 * 1024 * 1024, 1024, 10000, &host) ==
        LIBERA_OK);
    require(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
    auto generation = uint64_t{};
    require(libera_spawnable_debug_generation(host, &generation) == LIBERA_OK);
    require(libera_spawnable_host_set_debug_hook(host, generation + 1, nullptr, 0, visit, &visits) ==
        LIBERA_INVALID_HANDLE);
    require(libera_spawnable_host_set_debug_hook(host, generation, nullptr, 0, visit, &visits) == LIBERA_OK);
    for (auto frame = 1; frame <= 5; ++frame)
        require(libera_spawnable_host_advance(host, frame / 60.0, 1 / 60.0) == LIBERA_OK);
    const auto seen = visits;
    require(seen > 0);
    require(libera_spawnable_host_set_debug_hook(host, generation, nullptr, 0, nullptr, nullptr) == LIBERA_OK);
    require(libera_spawnable_host_advance(host, 6 / 60.0, 1 / 60.0) == LIBERA_OK && visits == seen);
    require(libera_spawnable_host_release(host) == LIBERA_OK);
    std::printf("debug hook: %d node visits\n", seen);
}

} // namespace

int main(int argc, char** argv)
{
    profile();
    if (argc >= 2) debugHook(argv[1]);
    std::puts("interop hooks: ok");
    return 0;
}
