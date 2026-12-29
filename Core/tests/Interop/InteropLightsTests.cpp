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
    auto block = std::vector<std::uint8_t>(static_cast<std::size_t>(size));
    LIBERAFX_CHECK(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, block.data(), size, &size) == LIBERA_OK);
    auto description = LiberaRenderDescriptionHandle{};
    LIBERAFX_CHECK(libera_render_describe(block.data(), block.size(), 0, 0, &description, nullptr, 0) == LIBERA_OK);
    auto card = LiberaLightCardHandle{};
    LIBERAFX_CHECK(libera_light_card_create(description, 9, &card) == LIBERA_INVALID_ARGUMENT && !card);
    LIBERAFX_CHECK(libera_light_card_create(description, 0, &card) == LIBERA_OK && card);
    libera_render_description_destroy(description); // not needed any more

    auto input = LiberaLightCardInput{sizeof(LiberaLightCardInput), 1, nullptr, 1};
    auto output = LiberaLightCardOutput{sizeof(LiberaLightCardOutput)};
    LIBERAFX_CHECK(libera_light_card_update(card, host, nullptr, &input, nullptr) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_light_card_update(nullptr, host, nullptr, &input, &output) == LIBERA_INVALID_HANDLE && output.count == 0);
    LIBERAFX_CHECK(libera_light_card_update(card, host, nullptr, nullptr, &output) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_light_card_update(card, 0, nullptr, &input, &output) != LIBERA_OK && output.count == 0);
    LIBERAFX_CHECK(libera_light_card_update(card, host, nullptr, &input, &output) == LIBERA_OK);
    LIBERAFX_CHECK(output.mode == LIBERA_LIGHTS_ENGINE && output.count == 3 && output.ticket == 0 && !output.notice);
    for (auto index = 0u; index < output.count; ++index)
    {
        const auto& light = output.lights[index];
        LIBERAFX_CHECK(std::abs(light.color[0] - 2) < 1e-4 && std::abs(light.radius - 3) < 1e-4 && light.tint[0] == 1 && std::abs(light.strength - 2) < 1e-4);
        LIBERAFX_CHECK(std::abs(light.position[0] - (10 + static_cast<double>(light.particle) - 4)) < 1e-4 && std::abs(light.position[1]) < 1e-4);
    }
    auto elsewhere = LiberaResult{LIBERA_OK};
    std::thread([&] { elsewhere = libera_light_card_update(card, host, nullptr, &input, &output); }).join();
    LIBERAFX_CHECK(elsewhere == LIBERA_BUSY && output.count == 0);
    input.visible = 0;
    LIBERAFX_CHECK(libera_light_card_update(card, host, nullptr, &input, &output) == LIBERA_OK && output.mode == LIBERA_LIGHTS_NONE && output.count == 0);
    libera_light_card_destroy(card);
    libera_light_card_destroy(nullptr);

    // A GPU Light Renderer: the rows that were read back.
    LIBERAFX_CHECK(libera_light_card_create_gpu(1, 0, &card) == LIBERA_INVALID_ARGUMENT && !card);
    LIBERAFX_CHECK(libera_light_card_create_gpu(2, 1, &card) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_light_card_create_gpu(1, 1, &card) == LIBERA_OK && card);
    input.visible = 1;
    LIBERAFX_CHECK(libera_light_card_update(card, host, nullptr, &input, &output) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_light_card_update(card, 0, nullptr, &input, &output) == LIBERA_OK && output.count == 0 && output.ticket != 0);
    const float values[2 * 9]{0, 0, 0, 1, 1, 1, 1, 2, 3, 4, 5, 6, 1, 1, 1, 1, 5, 3};
    auto rows = LiberaLightRows{sizeof(LiberaLightRows), 2, 9, {0, 3, 7, 8}, 0, values, {1, 0, 0, 10, 0, 1, 0, 0, 0, 0, 1, 0}, 1, 0};
    input.rows = &rows;
    input.ticket = output.ticket;
    LIBERAFX_CHECK(libera_light_card_update(card, 0, nullptr, &input, &output) == LIBERA_OK && output.count == 1 && output.lights[0].particle == 2);
    const auto& lit = output.lights[0];
    LIBERAFX_CHECK(lit.position[0] == 14 && lit.position[2] == 6 && lit.color[1] == 5 && lit.radius == 3 && lit.strength == 5);
    rows.slots[1] = 6;
    LIBERAFX_CHECK(libera_light_card_update(card, 0, nullptr, &input, &output) == LIBERA_INVALID_ARGUMENT && output.count == 0);
    libera_light_card_destroy(card);

    const double toCamera[12]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    auto fake = LiberaLight{{1, 2, 4}, {1, 0, 0}, 3};
    float laid[8]{};
    LIBERAFX_CHECK(libera_fake_light_rows(&fake, 1, toCamera, 10, laid, 0, 1) == 1 && laid[2] == 4 && laid[4] == 100 && laid[7] == 2);
    LIBERAFX_CHECK(libera_fake_light_rows(&fake, 1, toCamera, 10, laid, 1, 1) == 1); // full
    fake.position[2] = -3;
    LIBERAFX_CHECK(libera_fake_light_rows(&fake, 1, toCamera, 10, laid, 0, 1) == 0);
    const char* line = nullptr;
    LIBERAFX_CHECK(libera_fake_light_room(5, 7, &line) == 12 && !line);
    LIBERAFX_CHECK(libera_fake_light_room(5, 70000, &line) == LIBERA_MAX_CAMERA_LIGHTS && line);
    auto seen = LiberaFakeLightView{sizeof(LiberaFakeLightView), 100, 50, 2, {1, 2}, {0, 0}, {0, 1}};
    float constants[20]{};
    LIBERAFX_CHECK(libera_fake_light_constants(&seen, constants) == LIBERA_OK && constants[0] == 100 && constants[5] == 50 && constants[9] == 1);
    LIBERAFX_CHECK(libera_fake_light_constants(nullptr, constants) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_fake_light_step(0.5, 1920, 1080, 0) == 2 && libera_fake_light_step(-1, 1920, 1080, 0) == 0);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    return 0;
}
