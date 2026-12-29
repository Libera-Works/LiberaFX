// #302 a project's own renderer through the C ABI (liberafx/renderer/Project.h), as an own engine uses it.
//   liberafx_interop_renderers_tests <visual-check folder>
#include "liberafx/LiberaFX.h"
#include "../TestCheck.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace {
const char* const kLbName = "tests.renderers.fx/Rings";
constexpr std::uint8_t kLbType[16]{0x30, 0x20, 0, 0, 0, 0, 0x40, 0, 0x80, 0, 0, 0, 0, 0, 0, 1};

struct Rings
{
    int begun = 0, drawn = 0, ended = 0;
    std::uint32_t particles = 0;
};

int32_t LIBERA_INTEROP_CALL rings(LiberaRendererCall* call)
{
    auto& state = *static_cast<Rings*>(call->context);
    if (call->call == LIBERA_RENDERER_CALL_BEGIN)
    {
        ++state.begun;
        call->instance = new int(7);
    }
    else if (call->call == LIBERA_RENDERER_CALL_END)
    {
        ++state.ended;
        delete static_cast<int*>(call->instance);
        call->instance = nullptr;
    }
    else
    {
        LIBERAFX_CHECK(*static_cast<int*>(call->instance) == 7 && call->info->count > 0);
        ++state.drawn;
        state.particles = call->info->count;
        auto column = LiberaRendererColumn{};
        column.structSize = sizeof(column);
        LIBERAFX_CHECK(libera_renderer_frame_column(call->frame, 0, &column) == LIBERA_OK);
        LIBERAFX_CHECK(std::string(column.id) == "position" && column.width == 3 && column.space == LIBERA_RENDERER_SPACE_POSITION && column.values);
    }
    return LIBERA_OK;
}

auto descriptor(const char* name, Rings& state) -> LiberaRendererDescriptor
{
    auto result = LiberaRendererDescriptor{};
    result.structSize = sizeof(result);
    std::memcpy(result.typeId, kLbType, 16);
    result.name = name;
    result.function = rings;
    result.context = &state;
    return result;
}

auto find(const std::string& name, const std::uint8_t type[16], LiberaRendererDescriptor& found) -> LiberaResult
{
    found.structSize = sizeof(found);
    return libera_renderers_find(name.data(), name.size(), type, &found);
}

void registry(Rings& state)
{
    auto found = LiberaRendererDescriptor{};
    LIBERAFX_CHECK(find(kLbName, kLbType, found) == LIBERA_NOT_READY && !found.function && !found.name);
    auto bad = descriptor(kLbName, state);
    bad.function = nullptr;
    LIBERAFX_CHECK(libera_renderers_register(&bad, 1) == LIBERA_INVALID_ARGUMENT);
    bad = descriptor("no renderer", state);
    LIBERAFX_CHECK(libera_renderers_register(&bad, 1) == LIBERA_INVALID_ARGUMENT);
    bad = descriptor(kLbName, state);
    std::memset(bad.typeId, 0, 16);
    LIBERAFX_CHECK(libera_renderers_register(&bad, 1) == LIBERA_INVALID_ARGUMENT);
    bad = descriptor(kLbName, state);
    bad.structSize -= 8;
    LIBERAFX_CHECK(libera_renderers_register(&bad, 1) == LIBERA_INVALID_ARGUMENT && libera_renderers_register(nullptr, 1) == LIBERA_INVALID_ARGUMENT);

    // All or none: the second name twice, nothing is registered.
    const LiberaRendererDescriptor twice[]{descriptor(kLbName, state), descriptor("tests.renderers.fx/B", state), descriptor("tests.renderers.fx/B", state)};
    LIBERAFX_CHECK(libera_renderers_register(twice, 3) == LIBERA_BUSY && find(kLbName, kLbType, found) == LIBERA_NOT_READY);
    auto name = std::string(kLbName);
    const auto good = descriptor(name.c_str(), state);
    LIBERAFX_CHECK(libera_renderers_register(&good, 1) == LIBERA_OK && libera_renderers_register(&good, 1) == LIBERA_BUSY);
    name.assign(name.size(), 'x'); // the name was copied
    LIBERAFX_CHECK(find(kLbName, kLbType, found) == LIBERA_OK && found.function == rings && found.context == &state && std::string(found.name) == kLbName);
    // The same name with another typeId is missing; both ids are there for the warning.
    std::uint8_t other[16]{1};
    LIBERAFX_CHECK(find(kLbName, other, found) == LIBERA_NOT_READY && !found.function && std::memcmp(found.typeId, kLbType, 16) == 0);
    LIBERAFX_CHECK(find(std::string(300, 'a'), kLbType, found) == LIBERA_INVALID_ARGUMENT);
}

auto text(LiberaRenderDescriptionHandle description, std::uint32_t draw, std::uint32_t item, std::uint32_t part) -> std::string
{
    char buffer[64]{};
    auto size = std::uint64_t{};
    LIBERAFX_CHECK(libera_render_description_draw_list_string(description, draw, LIBERA_DRAW_LIST_RENDERER_VALUES, item, part,
        reinterpret_cast<std::uint8_t*>(buffer), sizeof(buffer), &size) == LIBERA_OK);
    return {buffer, static_cast<std::size_t>(size)};
}

void frames(const std::string& folder, const Rings& state)
{
    auto file = std::ifstream(folder + "/project-renderer.lfxp", std::ios::binary);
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
    auto draw = LiberaDrawInfo{};
    auto index = 0u, other = 0u;
    for (auto at = 0u; at < 2; ++at)
    {
        auto item = LiberaDrawInfo{};
        item.structSize = sizeof(item);
        LIBERAFX_CHECK(libera_render_description_draw(description, at, &item) == LIBERA_OK);
        if (item.kind != LIBERA_DRAW_PROJECT) { other = at; continue; }
        draw = item;
        index = at;
    }
    LIBERAFX_CHECK(draw.kind == LIBERA_DRAW_PROJECT && std::memcmp(draw.rendererType, kLbType, 16) == 0 && draw.sortMode == 2);

    // What the card says: the name and its parameters.
    char name[64]{};
    LIBERAFX_CHECK(libera_render_description_draw_string(description, index, LIBERA_DRAW_STRING_RENDERER,
        reinterpret_cast<std::uint8_t*>(name), sizeof(name), &size) == LIBERA_OK && std::string(name, static_cast<std::size_t>(size)) == kLbName);
    auto count = 0u;
    LIBERAFX_CHECK(libera_render_description_draw_list_count(description, index, LIBERA_DRAW_LIST_RENDERER_VALUES, &count) == LIBERA_OK && count == 4);
    LiberaRendererValue values[4]{};
    LIBERAFX_CHECK(libera_render_description_draw_values(description, index, LIBERA_DRAW_LIST_RENDERER_VALUES, values, 4, &size) == LIBERA_OK && size == 4);
    LIBERAFX_CHECK(values[0].type == LIBERA_RENDERER_VALUE_INT && values[0].value[0] == 3 && values[1].width == 4 && values[1].value[1] == 0.5 &&
        values[2].type == LIBERA_RENDERER_VALUE_BOOL && values[3].type == LIBERA_RENDERER_VALUE_STRING);
    LIBERAFX_CHECK(text(description, index, 0, 0) == "rings" && text(description, index, 3, 0) == "label" && text(description, index, 3, 1) == "A");

    // One draw's life, as the header says.
    auto found = LiberaRendererDescriptor{};
    LIBERAFX_CHECK(find(std::string(name), draw.rendererType, found) == LIBERA_OK);
    auto call = LiberaRendererCall{};
    call.structSize = sizeof(call);
    call.description = description;
    call.draw = index;
    call.context = found.context;
    LIBERAFX_CHECK(found.function(&call) == LIBERA_OK && state.begun == 1);
    auto frame = LiberaRendererFrameHandle{};
    LIBERAFX_CHECK(libera_renderer_frame_create(description, other, &frame) == LIBERA_INVALID_ARGUMENT && !frame);
    LIBERAFX_CHECK(libera_renderer_frame_create(description, 9, &frame) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_renderer_frame_create(description, index, &frame) == LIBERA_OK && frame);
    auto info = LiberaRendererFrameInfo{};
    LIBERAFX_CHECK(libera_renderer_frame_update(frame, host, nullptr, nullptr, &info) == LIBERA_INVALID_ARGUMENT); // structSize
    info.structSize = sizeof(info);
    LIBERAFX_CHECK(libera_renderer_frame_update(frame, 0, nullptr, nullptr, &info) == LIBERA_INVALID_HANDLE && info.count == 0);
    LIBERAFX_CHECK(libera_renderer_frame_update(frame, host, nullptr, nullptr, &info) == LIBERA_OK);
    LIBERAFX_CHECK(info.count == 5 && info.columnCount == 6 && info.origin[0] == 10 && info.drawMatrix[3] == 10 && info.ids && info.ages && info.lives &&
        info.flags == LIBERA_RENDERER_FRAME_HAS_BOUNDS && info.boundsMin[0] < info.boundsMax[0]);
    LiberaResult elsewhere = LIBERA_OK;
    std::thread([&] { elsewhere = libera_renderer_frame_update(frame, host, nullptr, nullptr, &info); }).join();
    LIBERAFX_CHECK(elsewhere == LIBERA_BUSY);
    call.call = LIBERA_RENDERER_CALL_DRAW;
    call.frame = frame;
    call.info = &info;
    LIBERAFX_CHECK(found.function(&call) == LIBERA_OK && state.drawn == 1 && state.particles == 5);
    auto column = LiberaRendererColumn{};
    column.structSize = sizeof(column);
    LIBERAFX_CHECK(libera_renderer_frame_column(frame, 6, &column) == LIBERA_INVALID_ARGUMENT);
    // A caller that knows a shorter record gets that much of it.
    auto shorter = LiberaRendererFrameInfo{};
    shorter.structSize = 16;
    LIBERAFX_CHECK(libera_renderer_frame_update(frame, host, nullptr, nullptr, &shorter) == LIBERA_OK && shorter.structSize == 16 && shorter.count == 5 && !shorter.ids);
    // The frame does not need the description any more.
    libera_render_description_destroy(description);
    LIBERAFX_CHECK(libera_renderer_frame_update(frame, host, nullptr, nullptr, &info) == LIBERA_OK && info.count == 5);
    call.call = LIBERA_RENDERER_CALL_END;
    call.frame = nullptr;
    call.info = nullptr;
    LIBERAFX_CHECK(found.function(&call) == LIBERA_OK && state.ended == 1);
    libera_renderer_frame_destroy(frame);
    libera_renderer_frame_destroy(nullptr);
    LIBERAFX_CHECK(libera_spawnable_host_add_engine_count(host, LIBERA_STATISTICS_RENDERER_MISSING, 1) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
}
} // namespace

int main(int argc, char** argv)
{
    LIBERAFX_CHECK(argc == 2);
    static Rings state; // registrations stay for the life of the library
    registry(state);
    frames(argv[1], state);
    return 0;
}
