// #139: per-frame rules through the C ABI (liberafx/LbInteropFrameInputs.h).
#include "liberafx/LbInteropFrameInputs.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

int main(int argc, char** argv)
{
    auto inputs = LiberaFrameInputsHandle{};
    require(libera_frame_inputs_create(&inputs) == LIBERA_OK && inputs);
    auto settings = LiberaFrameInputSettings{sizeof(LiberaFrameInputSettings), 1, 1, 0, 10, 5};
    require(libera_frame_inputs_set_settings(inputs, &settings) == LIBERA_OK);
    settings.reserved = 1;
    require(libera_frame_inputs_set_settings(inputs, &settings) == LIBERA_INVALID_ARGUMENT);
    require(libera_frame_inputs_set_settings(nullptr, &settings) == LIBERA_INVALID_HANDLE);
    if (argc < 2)
    {
        libera_frame_inputs_destroy(inputs);
        return 0;
    }
    auto file = std::ifstream(argv[1], std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
    auto host = LiberaSpawnableHostHandle{};
    require(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4 * 1024 * 1024, 128, 10000, &host) == LIBERA_OK);
    auto size = std::uint64_t{};
    char views[64]{};
    require(libera_frame_inputs_camera_views(host, reinterpret_cast<uint8_t*>(views), sizeof(views), &size) == LIBERA_OK &&
        size >= 4 && std::strncmp(views, "Game", 4) == 0);
    const double owner[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto frame = [&](double cameraX) {
        auto sample = LiberaCameraSample{};
        sample.structSize = sizeof(sample);
        sample.valid = 1;
        const double transform[16] = {1, 0, 0, cameraX, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::memcpy(sample.transform, transform, sizeof(transform));
        sample.projection[1] = 1;
        sample.projection[2] = 1;
        require(libera_frame_inputs_begin_frame(inputs) == LIBERA_OK);
        require(libera_frame_inputs_set_camera(inputs, nullptr, 0, &sample) == LIBERA_OK);
        require(libera_frame_inputs_set_owner(inputs, owner, 1) == LIBERA_OK);
        require(libera_frame_inputs_publish(inputs, host) == LIBERA_OK);
    };
    frame(0);
    frame(50);
    auto cut = 0u, discontinuity = 0u;
    auto kind = 0;
    require(libera_frame_inputs_state(inputs, reinterpret_cast<const uint8_t*>("Game"), 4, &cut, &discontinuity, &kind) ==
        LIBERA_OK && cut == 1 && discontinuity == 1 && kind == LIBERA_DISCONTINUITY_CAMERA_CUT);
    require(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
    auto open = 0u;
    auto seconds = -1.0;
    require(libera_spawnable_host_emission_window(host, 0, nullptr, 0, 0, 0, 0.5, &open, &seconds) == LIBERA_OK &&
        open == 1 && seconds == 0.5);
    const double instance[16] = {2, 0, 0, 10, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1};
    const double measured[6] = {-1, -1, -1, 1, 1, 1};
    double box[6]{};
    require(libera_draw_bounds_resolve(host, 0, 1, nullptr, nullptr, nullptr, nullptr, instance, measured, box) ==
        LIBERA_OK && box[0] == -1.5 && box[5] == 1.5);
    require(libera_draw_bounds_resolve(host, 3, 1, nullptr, nullptr, nullptr, nullptr, instance, measured, box) ==
        LIBERA_INVALID_ARGUMENT);
    require(libera_spawnable_host_release(host) == LIBERA_OK);
    libera_frame_inputs_destroy(inputs);
    return 0;
}
