// many-renderers[-owner][-gpu].lfxp (Tests/ManyRenderersFixture.cs) through the C ABI: what Tests/Engines/units.py asks the engines to draw.
//   liberafx_owner_draw_matrix_tests <folder of --effect-node-fixtures>
// In the -owner packages the Draw Matrix of every draw is the Owner Matrix, scale included; in the others no draw has one.
#include "liberafx/LiberaFX.h"
#include "../TestCheck.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
using Bytes = std::vector<std::uint8_t>;
using Rows = std::array<std::array<std::uint8_t, 16>, 4>;

Bytes payload(LiberaSpawnableHostHandle host, std::uint32_t kind)
{
    auto size = std::uint64_t{};
    const auto asked = libera_spawnable_host_copy_root_payload(host, kind, nullptr, 0, &size);
    LIBERAFX_CHECK(asked == LIBERA_OK || asked == LIBERA_INSUFFICIENT_WORK);
    auto bytes = Bytes(size);
    if (size > 0) LIBERAFX_CHECK(libera_spawnable_host_copy_root_payload(host, kind, bytes.data(), size, &size) == LIBERA_OK);
    return bytes;
}

struct Draws
{
    std::vector<Rows> placed;
    int without = 0;

    void add(bool has, const std::uint8_t (&rows)[4][16])
    {
        if (!has) { ++without; return; }
        auto& copy = placed.emplace_back();
        for (auto row = 0; row < 4; ++row) std::copy(std::begin(rows[row]), std::end(rows[row]), copy[row].begin());
    }
};

Draws describe(LiberaSpawnableHostHandle host, bool gpu)
{
    auto result = Draws{};
    char message[256]{};
    const auto render = payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION), block = payload(host, LIBERA_SPAWNABLE_GPU);
    LIBERAFX_CHECK(block.empty() != gpu);
    if (!gpu)
    {
        auto description = LiberaRenderDescriptionHandle{};
        LIBERAFX_CHECK(libera_render_describe(render.data(), render.size(), 0, 0, &description, message, sizeof(message)) == LIBERA_OK);
        auto info = LiberaRenderDescriptionInfo{};
        info.structSize = sizeof(info);
        LIBERAFX_CHECK(libera_render_description_info(description, &info) == LIBERA_OK);
        for (auto index = 0u; index < info.drawCount; ++index)
        {
            auto draw = LiberaDrawInfo{};
            draw.structSize = sizeof(draw);
            LIBERAFX_CHECK(libera_render_description_draw(description, index, &draw) == LIBERA_OK);
            result.add((draw.flags & LIBERA_DRAW_HAS_DRAW_MATRIX) != 0, draw.drawMatrixRows);
        }
        libera_render_description_destroy(description);
        return result;
    }
    auto read = LiberaGpuPayloadHandle{};
    LIBERAFX_CHECK(libera_gpu_payload_read(block.data(), block.size(), render.data(), render.size(), 0, &read, message, sizeof(message)) == LIBERA_OK);
    auto info = LiberaGpuPayloadInfo{};
    info.structSize = sizeof(info);
    LIBERAFX_CHECK(libera_gpu_payload_info(read, &info) == LIBERA_OK);
    for (auto index = 0u; index < info.programCount; ++index)
    {
        auto program = LiberaGpuProgramInfo{};
        program.structSize = sizeof(program);
        LIBERAFX_CHECK(libera_gpu_payload_program(read, index, &program) == LIBERA_OK);
        result.add((program.flags & LIBERA_GPU_PROGRAM_HAS_DRAW_MATRIX) != 0, program.drawMatrixRows);
    }
    libera_gpu_payload_destroy(read);
    return result;
}

void check(const std::string& file, bool gpu, bool connected)
{
    auto stream = std::ifstream(file, std::ios::binary);
    const auto bytes = Bytes(std::istreambuf_iterator<char>(stream), {});
    LIBERAFX_CHECK(!bytes.empty());
    auto host = LiberaSpawnableHostHandle{};
    LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 32, 64 * 1024 * 1024, 4096, 10000, &host) == LIBERA_OK);
    const double owner[12] = {2, 0, 0, 0, 0, 1.5, 0, 0, 0, 0, 3, 0};
    for (auto frame = 0; frame < 3; ++frame)
    {
        // An unconnected package has no input at all, so nothing in it can read the owner.
        LIBERAFX_CHECK(libera_spawnable_host_set_owner_matrix(host, owner) == (connected ? LIBERA_OK : LIBERA_NOT_READY));
        LIBERAFX_CHECK(libera_spawnable_host_advance(host, frame / 60.0, frame ? 1 / 60.0 : 0) == LIBERA_OK);
    }
    const auto draws = describe(host, gpu);
    // By the owner there are four systems with a card each, else two with two cards.
    LIBERAFX_CHECK(connected ? draws.without == 0 && draws.placed.size() == 4 : draws.placed.empty() && draws.without > 0);
    for (const auto& rows : draws.placed)
        for (auto row = 0; row < 3; ++row)
        {
            auto value = LiberaValue{};
            LIBERAFX_CHECK(libera_spawnable_host_root_value(host, rows[row].data(), &value) == LIBERA_OK);
            const double lanes[] = {value.x, value.y, value.z, value.w};
            for (auto lane = 0; lane < 4; ++lane) LIBERAFX_CHECK(std::abs(lanes[lane] - owner[row * 4 + lane]) < 1e-6);
        }
    std::printf("%s: %zu draws by the owner, %d without a Draw Matrix\n", file.c_str(), draws.placed.size(), draws.without);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
}
}

int main(int count, char** arguments)
{
    LIBERAFX_CHECK(count == 2);
    const auto file = std::string(arguments[1]) + "/many-renderers";
    check(file + "-owner.lfxp", false, true);
    check(file + "-owner-gpu.lfxp", true, true);
    check(file + ".lfxp", false, false);
    check(file + "-gpu.lfxp", true, false);
}
