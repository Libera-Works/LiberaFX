// #150 the lights of a Light Renderer through the C ABI (liberafx/renderer/Light.h), as an own engine and Unity use it.
//   liberafx_interop_lights_tests <visual-check folder>
// lights.lfxp (Tests/LightsFixture.cs): five still particles of brightness 2 and radius 3 m, of which 3 are engine lights at once.
#include "liberafx/LiberaFX.h"
#include "../TestCheck.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char** argv)
{
    LIBERAFX_CHECK(argc == 2);
    auto file = std::ifstream(std::string(argv[1]) + "/lights.lfxp", std::ios::binary);
    LIBERAFX_CHECK(file.good());
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    auto host = LiberaSpawnableHostHandle{};
    LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4u << 20, 128, 10000, &host) == LIBERA_OK);
    const double owner[12]{1, 0, 0, 10, 0, 1, 0, 0, 0, 0, 1, 0};
    LIBERAFX_CHECK(libera_spawnable_host_set_owner_matrix(host, owner) == LIBERA_OK);
    for (auto step = 0; step < 3; ++step) LIBERAFX_CHECK(libera_spawnable_host_advance(host, step * 0.1, step ? 0.1 : 0) == LIBERA_OK);

    auto size = std::uint64_t{};
    libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, nullptr, 0, &size);
    auto json = std::vector<std::uint8_t>(static_cast<std::size_t>(size));
    LIBERAFX_CHECK(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, json.data(), size, &size) == LIBERA_OK);
    auto description = LiberaRenderDescriptionHandle{};
    LIBERAFX_CHECK(libera_render_describe(json.data(), json.size(), 0, 0, &description, nullptr, 0) == LIBERA_OK);
    auto lights = LiberaLightsHandle{};
    LIBERAFX_CHECK(libera_lights_create(description, 9, &lights) == LIBERA_INVALID_ARGUMENT && !lights);
    LIBERAFX_CHECK(libera_lights_create(description, 0, &lights) == LIBERA_OK && lights);
    libera_render_description_destroy(description); // not needed any more

    const LiberaLight* list = nullptr;
    auto count = 7u;
    LIBERAFX_CHECK(libera_lights_update(nullptr, host, nullptr, nullptr, &list, &count) == LIBERA_INVALID_HANDLE && count == 0 && !list);
    LIBERAFX_CHECK(libera_lights_update_all(nullptr, host, nullptr, nullptr, &list, &count) == LIBERA_INVALID_HANDLE);
    LIBERAFX_CHECK(libera_lights_update_all(lights, host, nullptr, nullptr, nullptr, &count) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_lights_update_all(lights, 0, nullptr, nullptr, &list, &count) != LIBERA_OK && count == 0);
    LIBERAFX_CHECK(libera_lights_update(lights, host, nullptr, nullptr, &list, &count) == LIBERA_OK && count == 3);
    // Fake lights: every particle, its slot is its place in the list. The card goes back to its three engine lights.
    LIBERAFX_CHECK(libera_lights_update_all(lights, host, nullptr, nullptr, &list, &count) == LIBERA_OK && count == 5);
    for (auto index = 0u; index < count; ++index)
    {
        const auto& light = list[index];
        LIBERAFX_CHECK(light.slot == index && std::abs(light.color[0] - 2) < 1e-4 && std::abs(light.radius - 3) < 1e-4);
        LIBERAFX_CHECK(std::abs(light.position[0] - (10 + static_cast<double>(light.particle) - 4)) < 1e-4 && std::abs(light.position[1]) < 1e-4);
    }
    auto elsewhere = LiberaResult{LIBERA_OK};
    std::thread([&] { elsewhere = libera_lights_update_all(lights, host, nullptr, nullptr, &list, &count); }).join();
    LIBERAFX_CHECK(elsewhere == LIBERA_BUSY && count == 0);
    LIBERAFX_CHECK(libera_lights_update(lights, host, nullptr, nullptr, &list, &count) == LIBERA_OK && count == 3);
    LIBERAFX_CHECK(libera_lights_clear(lights) == LIBERA_OK);

    LIBERAFX_CHECK(libera_fake_light_step(0.5, 1920, 1080, 0) == 2 && libera_fake_light_step(-1, 1920, 1080, 0) == 0);
    libera_lights_destroy(lights);
    libera_lights_destroy(nullptr);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    return 0;
}
