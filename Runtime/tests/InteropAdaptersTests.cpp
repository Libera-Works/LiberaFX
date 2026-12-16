// #139: ribbon and procedural adapters through the C ABI (liberafx/LbInteropAdapters.h).
#include "liberafx/LbInteropAdapters.h"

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

auto load(const char* path) -> std::vector<uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good());
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

void ribbon(const char* path)
{
    const auto bytes = load(path);
    auto host = LiberaSpawnableHostHandle{};
    require(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 64 * 1024 * 1024, 1024, 10000, &host) == LIBERA_OK);
    auto size = uint64_t{};
    require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, nullptr, 0, &size) ==
        LIBERA_OK && size > 0);
    auto json = std::vector<uint8_t>(size);
    require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, json.data(), size,
        &size) == LIBERA_OK);
    auto description = LiberaRenderDescriptionHandle{};
    char message[256];
    require(libera_render_describe(json.data(), size, 0, &description, message, sizeof(message)) == LIBERA_OK);
    auto info = LiberaRenderDescriptionInfo{};
    info.structSize = sizeof(info);
    require(libera_render_description_info(description, &info) == LIBERA_OK);
    auto draw = UINT32_MAX;
    for (auto index = 0u; index < info.drawCount && draw == UINT32_MAX; ++index) {
        auto item = LiberaDrawInfo{};
        item.structSize = sizeof(item);
        require(libera_render_description_draw(description, index, &item) == LIBERA_OK);
        if (item.kind == LIBERA_DRAW_RIBBON) draw = index;
    }
    require(draw != UINT32_MAX);
    auto adapter = LiberaRibbonAdapterHandle{};
    require(libera_ribbon_adapter_create(description, draw == 0 ? 1u << 30 : 0u, &adapter) == LIBERA_INVALID_ARGUMENT ||
        draw == 0);
    libera_ribbon_adapter_destroy(adapter);
    adapter = nullptr;
    require(libera_ribbon_adapter_create(description, draw, &adapter) == LIBERA_OK && adapter);
    // The adapter owns copies: the description can go.
    libera_render_description_destroy(description);

    auto camera = LiberaRibbonCamera{};
    camera.structSize = sizeof(camera);
    camera.position[2] = 10;
    camera.back[2] = 1;
    camera.projection[1] = 1.5707963267948966;
    camera.projection[2] = 1;
    camera.projection[3] = 0.1;
    auto bad = LiberaAdapterScope{};
    bad.kind = 7;
    require(libera_ribbon_adapter_update(adapter, host, &bad, 0, &camera) == LIBERA_INVALID_ARGUMENT);
    auto zero = camera;
    zero.projection[1] = 0;
    zero.projection[2] = 0;
    zero.projection[3] = 0;
    require(libera_ribbon_adapter_update(adapter, host, nullptr, 0, &zero) == LIBERA_INVALID_ARGUMENT);
    auto best = 0u;
    for (auto frame = 1; frame <= 30; ++frame) {
        const auto time = frame / 60.0;
        require(libera_spawnable_host_advance(host, time, 1 / 60.0) == LIBERA_OK);
        require(libera_ribbon_adapter_update(adapter, host, nullptr, time, &camera) == LIBERA_OK);
        const LiberaSpriteVertex* vertices = nullptr;
        const uint32_t* indices = nullptr;
        auto counts = LiberaRibbonCounts{};
        require(libera_ribbon_adapter_geometry(adapter, &vertices, &indices, &counts) == LIBERA_OK);
        require(counts.indices % 3 == 0);
        for (auto i = 0u; i < counts.indices; ++i) require(indices[i] < counts.vertices);
        best = counts.indices > best ? counts.indices : best;
    }
    require(best > 0);
    require(libera_ribbon_adapter_reset(adapter) == LIBERA_OK);
    require(libera_ribbon_adapter_update(adapter, 0, nullptr, 1, &camera) == LIBERA_INVALID_HANDLE);
    libera_ribbon_adapter_destroy(adapter);
    require(libera_spawnable_host_release(host) == LIBERA_OK);
    std::printf("ribbon: %u indices at most\n", best);
}

void procedural(const char* path)
{
    const auto json = load(path);
    auto description = LiberaRenderDescriptionHandle{};
    char message[256];
    require(libera_render_describe(json.data(), json.size(), 0, &description, message, sizeof(message)) == LIBERA_OK);
    auto count = 0u;
    require(libera_render_description_procedural_count(description, &count) == LIBERA_OK && count == 3);
    auto kinds = 0u;
    for (auto index = 0u; index < count; ++index) {
        auto resource = LiberaProceduralResource{};
        resource.structSize = sizeof(resource);
        require(libera_render_description_procedural(description, index, &resource) == LIBERA_OK);
        kinds |= 1u << resource.kind;
        require(resource.retainedBytes > 0);
        auto bytes = uint64_t{};
        require(libera_render_description_procedural_identity(description, index, nullptr, 0, &bytes) ==
            (resource.constant ? LIBERA_INSUFFICIENT_WORK : LIBERA_OK));
        require((bytes != 0) == (resource.constant != 0));
        std::printf("resource %u: kind %u, constant %u, %llu identity bytes\n", index, resource.kind,
            resource.constant, static_cast<unsigned long long>(bytes));
        auto adapter = LiberaProceduralAdapterHandle{};
        require(libera_procedural_adapter_create(description, index, &adapter) == LIBERA_OK);
        auto dirty = 0u;
        require(libera_procedural_adapter_update(adapter, 0, nullptr, 0, &dirty) == LIBERA_OK && dirty == 1);
        if (resource.kind == LIBERA_PROCEDURAL_KIND_MODEL) {
            auto view = LiberaProceduralModelView{};
            require(libera_procedural_adapter_model(adapter, &view) == LIBERA_OK);
            require(view.vertexCount > 0 && view.indexCount > 0 && view.vertices && view.indices);
        } else {
            const LiberaProceduralPixelProgram* program = nullptr;
            const LiberaProceduralPixelOperation* operations = nullptr;
            auto operationCount = 0u;
            require(libera_procedural_adapter_pixel(adapter, &program, &operations, &operationCount) == LIBERA_OK);
            require(program && (operationCount == 0 || operations));
            require(libera_procedural_adapter_update(adapter, 0, nullptr, 0, &dirty) == LIBERA_OK);
            require(dirty == 0); // nothing changed at the same time
        }
        libera_procedural_adapter_destroy(adapter);
    }
    require(kinds == 7);
    auto adapter = LiberaProceduralAdapterHandle{};
    require(libera_procedural_adapter_create(description, count, &adapter) == LIBERA_INVALID_ARGUMENT && !adapter);
    libera_render_description_destroy(description);

    // A bad definition is refused when the description is read.
    auto text = std::string(json.begin(), json.end());
    const auto at = text.find("\"definition\":\"");
    require(at != std::string::npos);
    text[at + 14] = text[at + 14] == 'A' ? 'B' : 'A';
    require(libera_render_describe(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 0, &description,
        message, sizeof(message)) == LIBERA_INVALID_BINARY && !description);
    std::printf("procedural: %u resources\n", count);
}

// #258: a ribbon whose Render Graph reads LOD Fade (colour (1, -direction, 0)): the main strip reads the value set on the
// adapter, a variant reads its own, and a skipped build draws nothing while the topology keeps running.
void ribbonLodFade(const char* path)
{
    const auto bytes = load(path);
    auto host = LiberaSpawnableHostHandle{};
    require(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 64 * 1024 * 1024, 1024, 10000, &host) == LIBERA_OK);
    auto size = uint64_t{};
    require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, nullptr, 0, &size) == LIBERA_OK);
    auto json = std::vector<uint8_t>(size);
    require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, json.data(), size,
        &size) == LIBERA_OK);
    auto description = LiberaRenderDescriptionHandle{};
    char message[256];
    require(libera_render_describe(json.data(), size, 0, &description, message, sizeof(message)) == LIBERA_OK);
    auto info = LiberaRenderDescriptionInfo{};
    info.structSize = sizeof(info);
    require(libera_render_description_info(description, &info) == LIBERA_OK);
    auto draw = UINT32_MAX;
    for (auto index = 0u; index < info.drawCount && draw == UINT32_MAX; ++index) {
        auto item = LiberaDrawInfo{};
        item.structSize = sizeof(item);
        require(libera_render_description_draw(description, index, &item) == LIBERA_OK);
        if (item.kind == LIBERA_DRAW_RIBBON) draw = index;
    }
    require(draw != UINT32_MAX);
    auto adapter = LiberaRibbonAdapterHandle{};
    require(libera_ribbon_adapter_create(description, draw, &adapter) == LIBERA_OK);
    libera_render_description_destroy(description);
    auto reads = uint8_t{};
    require(libera_ribbon_adapter_reads_lod_fade(adapter, &reads) == LIBERA_OK && reads == 1);

    auto camera = LiberaRibbonCamera{};
    camera.structSize = sizeof(camera);
    camera.position[2] = 10;
    camera.back[2] = 1;
    camera.projection[1] = 1.5707963267948966;
    camera.projection[2] = 1;
    camera.projection[3] = 0.1;
    const LiberaSpriteVertex* vertices = nullptr;
    const uint32_t* indices = nullptr;
    auto counts = LiberaRibbonCounts{};
    // Every drawn vertex has the colour green (0 = red: no window or fading in; 1 = yellow: fading out).
    const auto green = [](const LiberaSpriteVertex* v, const LiberaRibbonCounts& c, float g) {
        if (c.vertices == 0) return false;
        for (auto i = 0u; i < c.vertices; ++i)
            if (v[i].r != 1 || v[i].g != g || v[i].b != 0) return false;
        return true;
    };
    auto frame = 0;
    const auto step = [&]() {
        ++frame;
        require(libera_spawnable_host_advance(host, frame / 60.0, 1 / 60.0) == LIBERA_OK);
        require(libera_ribbon_adapter_update(adapter, host, nullptr, frame / 60.0, &camera) == LIBERA_OK);
        require(libera_ribbon_adapter_geometry(adapter, &vertices, &indices, &counts) == LIBERA_OK);
    };
    for (auto warm = 0; warm < 30; ++warm) step();
    require(green(vertices, counts, 0)); // fully shown by default
    const double out[4] = {0.5, 0.5, -1, 0}, shown[4] = {1, 1, 0, 0};
    require(libera_ribbon_adapter_set_lod_fade(adapter, out) == LIBERA_OK);
    step();
    require(green(vertices, counts, 1));
    const auto shared = counts;
    const LiberaSpriteVertex* variantVertices = nullptr;
    const uint32_t* variantIndices = nullptr;
    auto variant = LiberaRibbonCounts{};
    require(libera_ribbon_adapter_build_variant(adapter, 0, shown, &variantVertices, &variantIndices, &variant) == LIBERA_OK);
    require(variant.vertices == shared.vertices && variant.indices == shared.indices && green(variantVertices, variant, 0));
    for (auto i = 0u; i < variant.vertices; ++i)
        require(variantVertices[i].x == vertices[i].x && variantVertices[i].y == vertices[i].y && variantVertices[i].z == vertices[i].z);
    require(green(vertices, counts, 1)); // the shared strip is untouched
    require(libera_ribbon_adapter_build_variant(adapter, LIBERA_LOD_MAX_FADE_VARIANTS - 1, shown, &variantVertices,
        &variantIndices, &variant) == LIBERA_INVALID_ARGUMENT);
    // #254: no view draws it: the topology keeps running, nothing is built, then it builds again at once.
    require(libera_ribbon_adapter_set_build_mesh(adapter, 0) == LIBERA_OK);
    step();
    require(counts.vertices == 0 && counts.indices == 0);
    require(libera_ribbon_adapter_build_variant(adapter, 0, shown, &variantVertices, &variantIndices, &variant) ==
        LIBERA_INVALID_ARGUMENT && variant.vertices == 0);
    require(libera_ribbon_adapter_set_build_mesh(adapter, 1) == LIBERA_OK);
    step();
    require(green(vertices, counts, 1));
    libera_ribbon_adapter_destroy(adapter);
    require(libera_spawnable_host_release(host) == LIBERA_OK);
    std::printf("ribbon LOD Fade: %u vertices, variant and skipped build ok\n", shared.vertices);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::puts("interop adapters: no fixtures given");
        return 77;
    }
    ribbon(argv[1]);
    procedural(argv[2]);
    for (auto index = 3; index < argc; ++index) ribbonLodFade(argv[index]);
    std::puts("interop adapters: ok");
    return 0;
}
