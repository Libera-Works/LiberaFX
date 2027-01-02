// #139: per-frame rules through the C ABI (liberafx/GameIo.h).
#include "liberafx/LiberaFX.h"

#include <cstdint>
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
    auto needed = uint32_t{};
    require(libera_frame_inputs_needs_game_camera(host, &needed) == LIBERA_OK && needed == 1);
    require(libera_frame_inputs_needs_game_camera(host, nullptr) == LIBERA_INVALID_ARGUMENT);
    require(libera_frame_inputs_needs_game_camera(0, &needed) != LIBERA_OK && needed == 0);
    // #529: this package has no Scene Light card, so a light is taken and changes nothing.
    require(libera_frame_inputs_needs_light(host, &needed) == LIBERA_OK && needed == 0);
    require(libera_frame_inputs_needs_light(host, nullptr) == LIBERA_INVALID_ARGUMENT);
    const auto light = LiberaSceneLight{1, {0, 1, 0}, {1, 1, 1}, {0, 0, 0}};
    require(libera_frame_inputs_set_light(inputs, &light) == LIBERA_OK);
    require(libera_frame_inputs_set_light(inputs, nullptr) == LIBERA_INVALID_ARGUMENT);
    require(libera_frame_inputs_set_light(nullptr, &light) == LIBERA_INVALID_HANDLE);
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
        // #593: by text and by number it is the same view.
        require((cameraX == 0 ? libera_frame_inputs_set_camera(inputs, nullptr, 0, &sample)
                              : libera_frame_inputs_set_camera_by_id(inputs, libera_shared_name("Game", 4), &sample)) == LIBERA_OK);
        require(libera_frame_inputs_set_owner(inputs, owner, 1) == LIBERA_OK);
        require(libera_frame_inputs_publish(inputs, host) == LIBERA_OK);
    };
    frame(0);
    frame(50);
    auto cut = 0u, discontinuity = 0u;
    auto kind = 0;
    require(libera_frame_inputs_state(inputs, reinterpret_cast<const uint8_t*>("Game"), 4, &cut, &discontinuity, &kind) ==
        LIBERA_OK && cut == 1 && discontinuity == 1 && kind == LIBERA_DISCONTINUITY_CAMERA_CUT);
    auto elsewhere = 2u; // #573: a camera's cut does not put the owner somewhere else
    require(libera_frame_inputs_put_elsewhere(inputs, &elsewhere) == LIBERA_OK && elsewhere == 0);
    require(libera_frame_inputs_put_elsewhere(inputs, nullptr) == LIBERA_INVALID_ARGUMENT);
    require(libera_frame_inputs_put_elsewhere(nullptr, &elsewhere) == LIBERA_INVALID_HANDLE);
    require(libera_frame_inputs_report_discontinuity(inputs, 0) == LIBERA_OK);
    frame(50);
    require(libera_frame_inputs_put_elsewhere(inputs, &elsewhere) == LIBERA_OK && elsewhere == 1);
    frame(50);
    require(libera_frame_inputs_put_elsewhere(inputs, &elsewhere) == LIBERA_OK && elsewhere == 0);
    require(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
    // One whole frame: drain runs outside the lock, so it may pop events through the same API.
    struct Drained { LiberaSpawnableHostHandle host; int calls; LiberaResult popped; } drained{host, 0, LIBERA_OK};
    auto drain = [](void* user) -> int32_t {
        auto& state = *static_cast<Drained*>(user);
        ++state.calls;
        auto event = LiberaSpawnableHostEvent{};
        auto has = 1u;
        while (has && state.popped == LIBERA_OK) state.popped = libera_spawnable_host_next_event(state.host, &event, &has);
        return 1;
    };
    require(libera_frame_inputs_begin_frame(inputs) == LIBERA_OK);
    require(libera_frame_inputs_set_owner(inputs, owner, 1) == LIBERA_OK);
    require(libera_frame_inputs_advance(inputs, host, 1.0 / 60, 1.0 / 60, drain, &drained) == LIBERA_OK &&
        drained.calls == 1 && drained.popped == LIBERA_OK);
    require(libera_frame_inputs_advance(inputs, host, 2.0 / 60, 1.0 / 60, nullptr, nullptr) == LIBERA_OK);
    require(libera_frame_inputs_advance(nullptr, host, 0, 0, nullptr, nullptr) == LIBERA_INVALID_HANDLE);
    auto open = 0u;
    auto seconds = -1.0;
    require(libera_spawnable_host_emission_window(host, 0, nullptr, 0, 0, 0, 0.5, &open, &seconds) == LIBERA_OK &&
        open == 1 && seconds == 0.5);
    const double instance[16] = {2, 0, 0, 10, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1};
    const double axes[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const double measured[6] = {-1, -1, -1, 1, 1, 1};
    double box[6]{};
    require(libera_draw_bounds_resolve(0, 1, nullptr, nullptr, axes, nullptr, nullptr, 0, instance, measured, box) == LIBERA_OK &&
        box[0] == -1.5 && box[5] == 1.5);
    require(libera_draw_bounds_resolve(3, 1, nullptr, nullptr, axes, nullptr, nullptr, 0, instance, measured, box) ==
        LIBERA_INVALID_ARGUMENT);
    const double none[3]{}, one[3] = {1, 1, 1}, cameras[6] = {14, 0, 0, -10, 6, 0};
    require(libera_draw_bounds_resolve(2, 0, none, one, axes, nullptr, cameras, 2, instance, nullptr, box) == LIBERA_OK &&
        box[0] == -10.5 && box[3] == 2.5 && box[4] == 3.5);
    require(libera_draw_bounds_resolve(2, 0, none, one, axes, nullptr, nullptr, 0, instance, nullptr, box) == LIBERA_INVALID_ARGUMENT);

    // #413: the kernels' words; a number of 0 or more has the highest bit set (DrawnBox.lsl).
    auto seen = LiberaDrawnBoxSeen{};
    const uint32_t nothing[6]{};
    const uint32_t two = 0xC0000000u, zero = 0x80000000u, minusOne = ~0xBF800000u;
    const uint32_t first[6]{two, two, two, zero, zero, zero};        // 0 .. 2
    const uint32_t second[6]{zero, two, two, two, minusOne, zero};   // x -2 .. 0, y 1 .. 2, z 0 .. 2
    const double eye[3] = {0, 0, 0}, moved[3] = {-2, 0, 0};
    require(libera_drawn_box_add(&seen, nothing, eye) == LIBERA_OK && seen.any == 0);
    require(libera_drawn_box_add(&seen, first, eye) == LIBERA_OK && seen.any == 1 && seen.min[0] == 0 && seen.max[0] == 2);
    require(libera_drawn_box_add(&seen, second, moved) == LIBERA_OK && seen.min[0] == -2 && seen.max[0] == 2 && seen.min[1] == 0 &&
        seen.nearMin[0] == 0 && seen.nearMax[0] == 2);
    require(libera_drawn_box_add(nullptr, first, eye) == LIBERA_INVALID_ARGUMENT);
    require(libera_spawnable_host_release(host) == LIBERA_OK);
    libera_frame_inputs_destroy(inputs);
    return 0;
}
