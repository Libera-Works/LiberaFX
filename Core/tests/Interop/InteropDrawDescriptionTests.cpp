// #139: draw descriptions through the C ABI (liberafx/Renderer.h). Crafted cases, then (with a
// fixture directory) every call on every draw of every compiled package there.
#include "../Package/PackageBlockEncoder.h"
#include "liberafx/LiberaFX.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {
auto text(LiberaResult (*copy)(LiberaRenderDescriptionHandle, uint32_t, uint32_t, uint8_t*, uint64_t, uint64_t*),
    LiberaRenderDescriptionHandle handle, uint32_t draw, uint32_t which) -> std::string
{
    auto size = std::uint64_t{};
    // Read the result first: the order the two sides of == are evaluated in is unspecified.
    const auto first = copy(handle, draw, which, nullptr, 0, &size);
    require(first == (size ? LIBERA_INSUFFICIENT_WORK : LIBERA_OK));
    auto bytes = std::string(size, '\0');
    if (size) require(copy(handle, draw, which, reinterpret_cast<uint8_t*>(bytes.data()), size, &size) == LIBERA_OK);
    return bytes;
}

auto listText(LiberaRenderDescriptionHandle handle, uint32_t draw, uint32_t list, uint32_t item, uint32_t part) -> std::string
{
    auto size = std::uint64_t{};
    const auto first = libera_render_description_draw_list_string(handle, draw, list, item, part, nullptr, 0, &size);
    require(first == (size ? LIBERA_INSUFFICIENT_WORK : LIBERA_OK));
    auto bytes = std::string(size, '\0');
    if (size)
        require(libera_render_description_draw_list_string(handle, draw, list, item, part,
            reinterpret_cast<uint8_t*>(bytes.data()), size, &size) == LIBERA_OK);
    return bytes;
}

// Reads everything a host would read from one draw.
int cpuSpriteGpuPrograms = 0;
int cpuModelGpuPrograms = 0; // #285 stage 2

// #151 2b, #285 stage 2: a CPU sprite's or model's GPU program, its packet and inputs, and the stateless pack and
// bounds calls on it.
void readCpuSpriteGpu(LiberaRenderDescriptionHandle handle, uint32_t index, const LiberaDrawInfo& info)
{
    auto gpu = LiberaDrawCpuSpriteGpu{};
    gpu.structSize = sizeof(gpu);
    require(libera_render_description_draw_cpu_sprite_gpu(handle, index, &gpu) == LIBERA_OK && gpu.structSize == sizeof(gpu));
    auto packet = 0u, inputCount = 0u;
    require(libera_render_description_draw_list_count(handle, index, LIBERA_DRAW_LIST_CPU_SPRITE_GPU_PACKET, &packet) == LIBERA_OK &&
        libera_render_description_draw_list_count(handle, index, LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS, &inputCount) == LIBERA_OK);
    if (!gpu.hasProgram)
    {
        require(packet == 0 && inputCount == 0);
        return;
    }
    ++(info.kind == LIBERA_DRAW_MODEL ? cpuModelGpuPrograms : cpuSpriteGpuPrograms);
    require((info.kind == LIBERA_DRAW_SPRITE || info.kind == LIBERA_DRAW_MODEL) && packet > 0 && inputCount == gpu.inputCount && gpu.stride > 0 &&
        gpu.positionSource <= LIBERA_CPU_SPRITE_GPU_POSITION_DRAWN_PARTICLE && gpu.sizeSource <= LIBERA_CPU_SPRITE_GPU_SIZE_CONSTANT);
    const auto boundsFallback = text(libera_render_description_draw_string, handle, index, LIBERA_DRAW_STRING_BOUNDS_FALLBACK);
    require(boundsFallback.empty() == (gpu.positionSource != LIBERA_CPU_SPRITE_GPU_POSITION_NONE));
    auto inputs = std::vector<LiberaCpuSpriteGpuInput>(inputCount);
    auto written = std::uint64_t{};
    require(libera_render_description_draw_values(handle, index, LIBERA_DRAW_LIST_CPU_SPRITE_GPU_INPUTS, inputs.data(),
        inputCount, &written) == LIBERA_OK && written == inputCount);
    auto customSlots = 0u;
    for (const auto& input : inputs)
        if (input.source == LIBERA_CPU_SPRITE_GPU_INPUT_CUSTOM) customSlots = std::max(customSlots, input.index + 1);
    auto particles = std::vector<LiberaRenderParticle>(2);
    particles[0].size[0] = particles[0].size[1] = particles[1].size[0] = particles[1].size[1] = 1;
    particles[0].orientation[3] = particles[1].orientation[3] = 1;
    particles[1].position[0] = 2;
    particles[1].life = 1;
    const auto custom = std::vector<double>(2 * std::max(customSlots, 1u), 0.5);
    auto words = std::vector<std::uint32_t>(8 * (gpu.particleLayout & LIBERA_CPU_SPRITE_GPU_LAYOUT_ROWS));
    auto customWords = std::vector<float>(2 * std::max(gpu.customStride, 1u));
    require(libera_cpu_sprite_gpu_pack(inputs.data(), inputCount, gpu.customStride, gpu.particleLayout, particles.data(), 2, custom.data(),
        customSlots, words.data(), gpu.customStride ? customWords.data() : nullptr, nullptr) == LIBERA_OK && words[0] == 0 &&
        words[4 * (gpu.particleLayout & LIBERA_CPU_SPRITE_GPU_LAYOUT_ROWS)] == 0x40000000u);
    require(libera_cpu_sprite_gpu_pack(inputs.data(), inputCount, gpu.customStride, gpu.particleLayout + 1, particles.data(), 2, custom.data(),
        customSlots, words.data(), gpu.customStride ? customWords.data() : nullptr, nullptr) == LIBERA_INVALID_ARGUMENT);
    const double rows[12]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    auto box = LiberaCpuSpriteGpuBox{};
    require(libera_cpu_sprite_gpu_position_box(particles.data(), 2, rows, &box) == LIBERA_OK && box.valid && box.max[0] == 2);
    auto reach = 0.0;
    require(libera_cpu_sprite_gpu_size_reach(gpu.sizeSource, gpu.sizeConstant, particles.data(), 2, 1, 1, &reach) == LIBERA_OK &&
        (reach >= 0) == (gpu.sizeSource != LIBERA_CPU_SPRITE_GPU_SIZE_NONE));
    const float instance[16]{1, 0, 0, 3, 0, 1, 0, 0, 0, 0, 1, 0, 1, 1, 1, 1};
    const double centre[3]{0, 0, 0}, extent[3]{0.5, 0.5, 0};
    require(libera_cpu_sprite_gpu_reach(instance, 1, centre, extent, &box, &reach) == LIBERA_OK && reach == 1.5);
}

void readDraw(LiberaRenderDescriptionHandle handle, uint32_t index)
{
    auto info = LiberaDrawInfo{};
    info.structSize = sizeof(info);
    require(libera_render_description_draw(handle, index, &info) == LIBERA_OK && info.kind <= LIBERA_DRAW_LIGHT);
    require((info.kind == LIBERA_DRAW_LIGHT) == (info.maxLights != 0));
    for (auto which = 0u; which <= LIBERA_DRAW_STRING_RENDERER; ++which) text(libera_render_description_draw_string, handle, index, which);
    auto graph = std::uint64_t{};
    const auto graphResult = libera_render_description_draw_render_graph(handle, index, nullptr, 0, &graph);
    require((graph != 0) == ((info.flags & LIBERA_DRAW_HAS_RENDER_GRAPH) != 0) &&
        graphResult == (graph ? LIBERA_INSUFFICIENT_WORK : LIBERA_OK));
    for (auto list = 0u; list <= LIBERA_DRAW_LIST_RENDERER_VALUES; ++list)
    {
        auto count = 0u;
        require(libera_render_description_draw_list_count(handle, index, list, &count) == LIBERA_OK);
        for (auto item = 0u; item < count; ++item)
        {
            if (list == LIBERA_DRAW_LIST_INPUTS || list == LIBERA_DRAW_LIST_MODEL_INPUTS)
            {
                auto input = LiberaDrawInput{};
                input.structSize = sizeof(input);
                require(libera_render_description_draw_input(handle, index, list, item, &input) == LIBERA_OK);
                require(input.width >= 1 && input.width <= 4 && !listText(handle, index, list, item, 0).empty());
                require(listText(handle, index, list, item, 1).empty() == !input.hasParameter);
            }
            else if (list <= LIBERA_DRAW_LIST_MODEL_TEXTURES)
            {
                auto resource = LiberaDrawResource{};
                resource.structSize = sizeof(resource);
                require(libera_render_description_draw_resource(handle, index, list, item, &resource) == LIBERA_OK);
                listText(handle, index, list, item, 0);
            }
        }
        if (list >= LIBERA_DRAW_LIST_SPRITE_ANIMATION)
        {
            auto values = std::vector<std::uint8_t>(static_cast<std::size_t>(count) * 64 + 1);
            auto written = std::uint64_t{};
            require(libera_render_description_draw_values(handle, index, list, values.data(), count, &written) == LIBERA_OK &&
                written == count);
        }
    }
    auto ribbon = LiberaDrawRibbon{};
    ribbon.structSize = sizeof(ribbon);
    require((libera_render_description_draw_ribbon(handle, index, &ribbon) == LIBERA_OK) == (info.kind == LIBERA_DRAW_RIBBON));
    readCpuSpriteGpu(handle, index, info);
}

void crafted()
{
    const auto json = std::string(R"({"type":"render_config","renderView":"Minimap",
        "sortGroups":[{"name":"Default","globalOrder":0},{"name":"Front","globalOrder":5}],
        "cpuParticles":[{"kind":"ribbon","nodeId":"11111111-1111-1111-1111-111111111111","assetPath":"/Game/Ribbon",
        "materials":[{"slot":0,"path":"/Game/M"}],"textures":[],
        "viewDependent":9,"target":{"kind":"framebuffer","group":1,"order":3},"bounds":{"mode":"fixed","padding":0,"extent":[1,2,3]},
        "inputs":[{"id":"width","width":1,"sourceNodeId":null,"sourceComponent":0,"defaults":[1],"materialParameter":null},
        {"id":"tint","width":4,"sourceNodeId":"22222222-2222-2222-2222-222222222222","sourceComponent":0,"defaults":[1,1,1,1],
         "materialParameter":{"name":"Tint","kind":"vector","slot":0,"association":0,"index":-1}},
        {"id":"position0","width":3,"sourceNodeId":null,"sourceComponent":0,"defaults":[0,0,0],"materialParameter":null},
        {"id":"position1","width":3,"sourceNodeId":null,"sourceComponent":0,"defaults":[1,0,0],"materialParameter":null}],
        "ribbon":{"version":1,"sourceKind":"list","sourceNodeId":"11111111-1111-1111-1111-111111111111","capacity":0,
        "maxAge":0,"facing":"fixedUp","uvMode":"stretch","up":[0,1,0],"repeatLength":1,"headLength":0,"tailLength":0,
        "headRatio":0,"tailRatio":0,"headU":0,"tailU":0,"points":[{"position":[0,0,0],"width":1,"color":[1,1,1,1]},
        {"position":[1,0,0],"width":2,"color":[1,0,0,1]}]}}]})");
    auto handle = LiberaRenderDescriptionHandle{};
    char message[256];
    // The ribbon's tint input carries a material parameter, so the ribbon misses its own tint input: rejected.
    const auto broken = liberafx::blocks::test::drawBlock(json);
    require(libera_render_describe(broken.data(), broken.size(), 0, 0, &handle, message,
        sizeof(message)) == LIBERA_INVALID_BINARY && !handle && std::strlen(message) > 0);
    auto fixed = json;
    const auto at = fixed.find("\"materialParameter\":{\"name\":\"Tint\"");
    fixed.replace(at, std::string(R"("materialParameter":{"name":"Tint","kind":"vector","slot":0,"association":0,"index":-1})").size(),
        "\"materialParameter\":null");
    const auto block = liberafx::blocks::test::drawBlock(fixed);
    require(libera_render_describe(block.data(), block.size(), 0, 0, &handle, message,
        sizeof(message)) == LIBERA_OK && handle);

    auto info = LiberaRenderDescriptionInfo{};
    info.structSize = sizeof(info);
    require(libera_render_description_info(handle, &info) == LIBERA_OK && info.drawCount == 1 && info.sortGroupCount == 2 &&
        info.sortGroupGlobalOrder[1] == 5);
    auto viewSize = std::uint64_t{};
    char view[16]{};
    require(libera_render_description_render_view(handle, reinterpret_cast<uint8_t*>(view), sizeof(view), &viewSize) ==
        LIBERA_OK && viewSize == 7 && std::memcmp(view, "Minimap", 7) == 0);
    auto draw = LiberaDrawInfo{};
    draw.structSize = sizeof(draw);
    require(libera_render_description_draw(handle, 0, &draw) == LIBERA_OK);
    require(draw.kind == LIBERA_DRAW_RIBBON && draw.nodeId[0] == 0x11 && draw.globalOrder == 5 && draw.order == 3 &&
        draw.sortGroup == 1 && draw.boundsMode == LIBERA_DRAW_BOUNDS_FIXED && draw.boundsExtent[2] == 3);
    // #285 the view dependence bits pass through (view rows + camera-facing ribbon).
    require(draw.viewDependent == (LIBERA_VIEW_DEPENDENT_VIEW_ROWS | LIBERA_VIEW_DEPENDENT_RIBBON_FACING));
    require(text(libera_render_description_draw_string, handle, 0, LIBERA_DRAW_STRING_MATERIAL) == "/Game/Ribbon");
    require(listText(handle, 0, LIBERA_DRAW_LIST_MATERIALS, 0, 0) == "/Game/M");
    auto input = LiberaDrawInput{};
    input.structSize = sizeof(input);
    require(libera_render_description_draw_input(handle, 0, LIBERA_DRAW_LIST_INPUTS, 1, &input) == LIBERA_OK &&
        input.width == 4 && input.hasSource && input.source[0] == 0x22 && !input.hasParameter);
    auto ribbon = LiberaDrawRibbon{};
    ribbon.structSize = sizeof(ribbon);
    require(libera_render_description_draw_ribbon(handle, 0, &ribbon) == LIBERA_OK && !ribbon.particles &&
        ribbon.options.facing == 0 && ribbon.options.upY == 1);
    LiberaRibbonPoint points[2]{};
    auto count = std::uint64_t{};
    require(libera_render_description_draw_values(handle, 0, LIBERA_DRAW_LIST_RIBBON_POINTS, points, 1, &count) ==
        LIBERA_INSUFFICIENT_WORK && count == 2);
    require(libera_render_description_draw_values(handle, 0, LIBERA_DRAW_LIST_RIBBON_POINTS, points, 2, &count) ==
        LIBERA_OK && points[1].width == 2 && points[1].r == 1);
    // An older host's shorter struct: only what fits is written.
    auto shortInfo = LiberaDrawInfo{};
    std::memset(&shortInfo, 0xCD, sizeof(shortInfo));
    shortInfo.structSize = 8;
    require(libera_render_description_draw(handle, 0, &shortInfo) == LIBERA_OK && shortInfo.kind == LIBERA_DRAW_RIBBON &&
        shortInfo.nodeId[0] == 0xCD);
    require(libera_render_description_draw(handle, 1, &draw) == LIBERA_INVALID_ARGUMENT);
    require(libera_render_description_draw(nullptr, 0, &draw) == LIBERA_INVALID_HANDLE);
    readDraw(handle, 0);
    libera_render_description_destroy(handle);
}

void corpus(const std::filesystem::path& directory)
{
    auto descriptions = 0, draws = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".lfxp") continue;
        auto file = std::ifstream(entry.path(), std::ios::binary);
        const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
        auto package = LiberaPackageInfo{};
        package.structSize = sizeof(package);
        if (libera_package_read_info(bytes.data(), bytes.size(), &package) != LIBERA_OK) continue;
        auto host = LiberaSpawnableHostHandle{};
        if (libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4 * 1024 * 1024, 128, 10000, &host) != LIBERA_OK)
            continue;
        auto templates = std::uint64_t{};
        require(libera_spawnable_host_template_count(host, &templates) == LIBERA_OK);
        for (auto index = std::uint64_t{}; index <= templates; ++index)
        {
            std::uint8_t container[16]{};
            if (index < templates) require(libera_spawnable_host_template_id(host, index, container) == LIBERA_OK);
            // index == templates: the root's render configuration.
            auto size = std::uint64_t{};
            auto block = std::vector<std::uint8_t>{};
            const auto copy = [&](uint8_t* destination, uint64_t capacity) {
                return index == templates
                    ? libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, destination, capacity, &size)
                    : libera_spawnable_host_copy_template_payload(host, container, LIBERA_SPAWNABLE_RENDER_CONFIGURATION,
                        destination, capacity, &size);
            };
            if (copy(nullptr, 0) == LIBERA_INVALID_ARGUMENT || size == 0) continue;
            block.resize(static_cast<std::size_t>(size));
            require(copy(block.data(), size) == LIBERA_OK);
            auto handle = LiberaRenderDescriptionHandle{};
            char message[512];
            if (libera_render_describe(block.data(), block.size(), 1, 0, &handle, message, sizeof(message)) != LIBERA_OK)
            {
                std::fprintf(stderr, "%s: %s\n", entry.path().string().c_str(), message);
                std::abort();
            }
            auto info = LiberaRenderDescriptionInfo{};
            info.structSize = sizeof(info);
            require(libera_render_description_info(handle, &info) == LIBERA_OK);
            for (auto draw = 0u; draw < info.drawCount; ++draw) readDraw(handle, draw);
            ++descriptions;
            draws += static_cast<int>(info.drawCount);
            libera_render_description_destroy(handle);
        }
        require(libera_spawnable_host_release(host) == LIBERA_OK);
    }
    std::printf("C ABI: %d render configurations, %d draws read, %d CPU sprite and %d CPU model GPU programs\n",
        descriptions, draws, cpuSpriteGpuPrograms, cpuModelGpuPrograms);
    require(descriptions > 0);
}

// #574: the constants of gpu-instance-parameters from a draw's own list. Their numbers are tested in MaterialParameterConstantsTests.
void materialParameterConstants()
{
    LiberaMaterialParameterBlock blocks[3]{{20, 7, {9, 9, 9, 9}, LIBERA_MATERIAL_PARAMETER_ANIMATION},
        {24, 4, {}, LIBERA_MATERIAL_PARAMETER_WORLD_OFFSET}, {28, -1, {1, 2, 3, 4}, LIBERA_MATERIAL_PARAMETER_VALUE}};
    auto pass = LiberaMaterialParameterPass{};
    pass.structSize = sizeof(pass);
    pass.particles = 5;
    pass.outputStride = 12;
    pass.parts = 1;
    pass.colorOffset = -1;
    const float axes[9]{0, 0, 100, 100, 0, 0, 0, 100, 0};
    std::copy_n(axes, 9, pass.effectToHost);
    auto made = LiberaMaterialParameterConstants{};
    require(libera_material_parameter_constants(&pass, blocks, 3, &made) == LIBERA_OK);
    require(made.capacity == 5 && made.outputStride == 12 && made.blocks == 3 && made.offsets[0] == (7 | 0x80000000u) &&
        made.offsets[1] == (4 | 0x40000000u) && made.offsets[2] == 0xffffffffu);
    require(made.values[1][0] == 3 && made.values[1][1] == 1 && made.values[1][2] == 2 && made.values[1][3] == 100 && made.values[2][3] == 4);
    pass.colorOffset = 2;
    require(libera_material_parameter_constants(&pass, blocks, 3, &made) == LIBERA_OK && made.blocks == 4 && made.offsets[0] == 2);
    require(libera_material_parameter_constants(&pass, nullptr, 0, &made) == LIBERA_OK && made.blocks == 1);
    require(libera_material_parameter_constants(&pass, nullptr, 1, &made) == LIBERA_INVALID_ARGUMENT);
    require(libera_material_parameter_constants(&pass, blocks, 37, &made) == LIBERA_INVALID_ARGUMENT);
    blocks[2].channel = 32; // a gap
    require(libera_material_parameter_constants(&pass, blocks, 3, &made) == LIBERA_INVALID_ARGUMENT);
    pass.structSize = 4;
    require(libera_material_parameter_constants(&pass, blocks, 2, &made) == LIBERA_INVALID_ARGUMENT);
}
} // namespace

int main(int argc, char** argv)
{
    materialParameterConstants();
    crafted();
    if (argc >= 2) corpus(argv[1]);
    return 0;
}
