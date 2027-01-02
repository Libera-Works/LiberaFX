// #139: ribbon and procedural adapters through the C ABI (liberafx/Renderer.h).
#include "../Package/PackageBlockText.h"
#include "liberafx/LiberaFX.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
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
    auto block = std::vector<uint8_t>(size);
    require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, block.data(), size,
        &size) == LIBERA_OK);
    auto description = LiberaRenderDescriptionHandle{};
    char message[256];
    require(libera_render_describe(block.data(), size, 0, 0, &description, message, sizeof(message)) == LIBERA_OK);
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
    const auto block = load(path);
    auto description = LiberaRenderDescriptionHandle{};
    char message[256];
    require(libera_render_describe(block.data(), block.size(), 0, 0, &description, message, sizeof(message)) == LIBERA_OK);
    auto count = 0u;
    require(libera_render_description_procedural_count(description, &count) == LIBERA_OK && count == 3);
    auto kinds = 0u;
    for (auto index = 0u; index < count; ++index) {
        auto resource = LiberaProceduralResource{};
        resource.structSize = sizeof(resource);
        require(libera_render_description_procedural(description, index, &resource) == LIBERA_OK);
        kinds |= 1u << resource.kind;
        // A host from before #488 has a shorter structure: it gets that much and no more.
        auto older = LiberaProceduralResource{};
        const auto marker = reinterpret_cast<const uint32_t*>(&older);
        older.structSize = offsetof(LiberaProceduralResource, textureOutputs);
        older.textureOutputs = marker;
        require(libera_render_description_procedural(description, index, &older) == LIBERA_OK && older.textureOutputs == marker &&
            older.structSize == offsetof(LiberaProceduralResource, textureOutputs) && older.retainedBytes == resource.retainedBytes);
        older.structSize = 8;
        require(libera_render_description_procedural(description, index, &older) == LIBERA_INVALID_ARGUMENT);
        for (auto slot = 0u; slot < resource.textureCount; ++slot) require(resource.textureOutputs[slot] == LIBERA_GPU_OUTPUT_NONE);
        require(resource.retainedBytes > 0);
        auto bytes = uint64_t{};
        require(libera_render_description_procedural_identity(description, index, nullptr, 0, &bytes) ==
            (resource.constant ? LIBERA_INSUFFICIENT_WORK : LIBERA_OK));
        require((bytes != 0) == (resource.constant != 0));
        std::printf("resource %u: kind %u, constant %u, %llu identity bytes\n", index, resource.kind,
            resource.constant, static_cast<unsigned long long>(bytes));
        auto nameBytes = uint64_t{};
        require(libera_render_description_procedural_asset_name(description, index, nullptr, 0, &nameBytes) == LIBERA_INSUFFICIENT_WORK);
        auto name = std::string(static_cast<std::size_t>(nameBytes), ' ');
        require(libera_render_description_procedural_asset_name(description, index, reinterpret_cast<uint8_t*>(name.data()), nameBytes,
            &nameBytes) == LIBERA_OK && !name.empty() && name.find(' ') == std::string::npos);
        std::printf("asset name: %s\n", name.c_str());
        auto adapter = LiberaProceduralAdapterHandle{};
        require(libera_procedural_adapter_create(description, index, &adapter) == LIBERA_OK);
        auto dirty = 0u;
        require(libera_procedural_adapter_update(adapter, 0, nullptr, 0, &dirty) == LIBERA_OK && dirty == 1);
        if (resource.kind == LIBERA_PROCEDURAL_KIND_MODEL) {
            auto view = LiberaProceduralModelView{};
            require(libera_procedural_adapter_model(adapter, &view) == LIBERA_OK);
            require(view.vertexCount > 0 && view.indexCount > 0 && view.vertices && view.indices);
            // #394: into the vertices of an engine: its axes and units, only what changed.
            struct EngineVertex { float color[4], position[3], tangent[4]; };
            auto vertices = std::vector<EngineVertex>(view.vertexCount);
            auto indices = std::vector<uint32_t>(view.indexCount);
            auto target = LiberaProceduralModelTarget{};
            target.structSize = sizeof(target);
            target.vertexStride = sizeof(EngineVertex);
            target.vertices = vertices.data();
            target.indices = indices.data();
            target.position = offsetof(EngineVertex, position);
            target.tangent = offsetof(EngineVertex, tangent);
            target.color = offsetof(EngineVertex, color);
            target.normal = target.uv = target.uv2 = LIBERA_PROCEDURAL_NO_PART;
            auto written = LiberaProceduralModelWritten{};
            auto wrote = 0u;
            float box[6]{};
            const auto basis = LiberaCoordinateBasis{1, 2, -3, 1};
            require(libera_procedural_model_write(&view, &basis, &target, &written, &wrote, box) == LIBERA_OK);
            require(wrote == (LIBERA_PROCEDURAL_WROTE_VERTICES | LIBERA_PROCEDURAL_WROTE_TRIANGLES) && written.vertexCount == view.vertexCount);
            require(vertices[0].position[2] == -view.vertices[0].position[2] + view.pivot[2] && vertices[0].color[1] == view.vertices[0].color[1]);
            require(vertices[0].tangent[3] == -view.vertices[0].tangent[3] && indices[1] == view.indices[1] && box[0] <= box[3]);
            require(libera_procedural_model_write(&view, &basis, &target, &written, &wrote, box) == LIBERA_OK && wrote == 0);
            target.uv = sizeof(EngineVertex);
            require(libera_procedural_model_write(&view, &basis, &target, &written, &wrote, box) == LIBERA_INVALID_ARGUMENT);
        } else {
            const LiberaProceduralPixelProgram* program = nullptr;
            const float* rows = nullptr;
            auto rowCount = 0u;
            require(libera_procedural_adapter_pixel(adapter, &program, &rows, &rowCount) == LIBERA_OK);
            require(program && rows && rowCount == program->stepCount * 2 + program->constantRows);
            require(libera_procedural_adapter_update(adapter, 0, nullptr, 0, &dirty) == LIBERA_OK);
            require(dirty == 0); // nothing changed at the same time
        }
        libera_procedural_adapter_destroy(adapter);
    }
    require(kinds == 7);
    char problem[512];
    auto bytes = 0u;
    require(libera_procedural_texture_problem(8192, 8192, 0, problem, sizeof(problem), &bytes) == LIBERA_OK && bytes == 0 && !problem[0]);
    require(libera_procedural_texture_problem(8192, 4096, 1, problem, sizeof(problem), &bytes) == LIBERA_OK && bytes == std::strlen(problem) &&
        std::strstr(problem, "4096 x 4096"));
    require(libera_procedural_texture_problem(8192, 8192, 1024 * 1024, problem, 12, &bytes) == LIBERA_OK && bytes > 12 &&
        std::strcmp(problem, "A Procedura") == 0);
    // #645 the line about a picture that is left out: for a texture alone, once.
    for (auto index = 0u; index < count; ++index)
    {
        auto resource = LiberaProceduralResource{};
        resource.structSize = sizeof(resource);
        require(libera_render_description_procedural(description, index, &resource) == LIBERA_OK);
        const auto texture = resource.kind == LIBERA_PROCEDURAL_KIND_TEXTURE;
        require(libera_render_description_procedural_left_out(description, index, "Fire", problem, sizeof(problem), &bytes) ==
            (texture ? LIBERA_OK : LIBERA_INVALID_ARGUMENT));
        if (!texture) continue;
        require(bytes == std::strlen(problem) && std::strstr(problem, "Fire: the Procedural Texture '"));
        require(libera_render_description_procedural_left_out(description, index, "Fire", problem, sizeof(problem), &bytes) == LIBERA_OK && bytes == 0 && !problem[0]);
    }
    auto adapter = LiberaProceduralAdapterHandle{};
    require(libera_procedural_adapter_create(description, count, &adapter) == LIBERA_INVALID_ARGUMENT && !adapter);
    libera_render_description_destroy(description);

    // A bad definition is refused when the description is read.
    auto text = liberafx::blocks::test::drawText(block);
    const auto at = text.find("\"definition\":\"");
    require(at != std::string::npos);
    text[at + 14] = text[at + 14] == 'A' ? 'B' : 'A';
    const auto bad = liberafx::blocks::test::drawBlock(text);
    require(libera_render_describe(bad.data(), bad.size(), 0, 0, &description,
        message, sizeof(message)) == LIBERA_INVALID_BINARY && !description);
    std::printf("procedural: %u resources\n", count);
}

// #192: a model that copies to the points of a spline that the game gives: empty and one message until the spline is there.
void modelOfASpline(const char* path)
{
    const auto bytes = load(path);
    auto host = LiberaSpawnableHostHandle{};
    require(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 64 * 1024 * 1024, 1024, 10000, &host) == LIBERA_OK);
    auto size = uint64_t{};
    require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, nullptr, 0, &size) == LIBERA_OK);
    auto block = std::vector<uint8_t>(size);
    require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, block.data(), size, &size) == LIBERA_OK);
    auto description = LiberaRenderDescriptionHandle{};
    char text[512];
    require(libera_render_describe(block.data(), size, 0, 0, &description, text, sizeof(text)) == LIBERA_OK);
    auto count = 0u;
    require(libera_render_description_procedural_count(description, &count) == LIBERA_OK);
    auto adapter = LiberaProceduralAdapterHandle{};
    for (auto index = 0u; index < count && !adapter; ++index) {
        auto resource = LiberaProceduralResource{};
        resource.structSize = sizeof(resource);
        require(libera_render_description_procedural(description, index, &resource) == LIBERA_OK);
        if (resource.kind == LIBERA_PROCEDURAL_KIND_MODEL)
            require(!resource.constant && libera_procedural_adapter_create(description, index, &adapter) == LIBERA_OK);
    }
    require(adapter);
    auto frame = 0;
    auto dirty = 0u;
    auto view = LiberaProceduralModelView{};
    const auto step = [&]() {
        ++frame;
        require(libera_spawnable_host_advance(host, frame / 60.0, 1 / 60.0) == LIBERA_OK);
        require(libera_procedural_adapter_update(adapter, host, nullptr, frame / 60.0, &dirty) == LIBERA_OK);
        require(libera_procedural_adapter_model(adapter, &view) == LIBERA_OK);
    };
    auto messages = std::vector<std::string>{};
    const auto listen = [&]() {
        auto length = uint64_t{};
        const auto status = libera_procedural_adapter_message(adapter, nullptr, 0, &length);
        require(status == (length != 0 ? LIBERA_INSUFFICIENT_WORK : LIBERA_OK));
        if (length == 0) return;
        require(libera_procedural_adapter_message(adapter, text, sizeof(text), &length) == LIBERA_OK);
        messages.emplace_back(text, length);
    };
    for (auto warm = 0; warm < 5; ++warm) {
        step();
        require(dirty == 0 && view.vertexCount == 0 && view.indexCount == 0);
        listen();
    }
    require(messages.size() == 1 && messages[0] == "The Procedural Model 'Flowers' draws nothing until the Point Set 'Places' has points.");
    float knots[3][16]{};
    for (auto& knot : knots) knot[13] = knot[14] = knot[15] = 1; // scale
    knots[1][0] = knots[2][0] = knots[2][2] = 2;
    require(libera_spawnable_host_set_point_set_curve(host, "Path", 0, 1, 0, knots[0], 3) == LIBERA_OK);
    step();
    if (view.vertexCount == 0) step(); // a spline is read by the next advance
    require(dirty == 1 && view.vertexCount > 0 && view.vertexCount % 3 == 0 && view.boundsMax[0] > 1.5f && view.boundsMax[2] > 1.5f);
    const auto vertices = view.vertexCount;
    step();
    listen();
    require(view.vertexCount == vertices && messages.size() == 1);
    libera_procedural_adapter_destroy(adapter);
    libera_render_description_destroy(description);
    require(libera_spawnable_host_release(host) == LIBERA_OK);
    std::printf("model of a spline: %u vertices\n", vertices);
}

// #285: a camera-facing ribbon whose Render Graph colours it by the camera (red at X >= 0, green below): the strip of the
// last update is for its own camera, build_view gives another camera's, and a skipped build draws nothing while the
// topology keeps running.
void ribbonViews(const char* path)
{
    const auto bytes = load(path);
    auto host = LiberaSpawnableHostHandle{};
    require(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 64 * 1024 * 1024, 1024, 10000, &host) == LIBERA_OK);
    auto size = uint64_t{};
    require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, nullptr, 0, &size) == LIBERA_OK);
    auto block = std::vector<uint8_t>(size);
    require(libera_spawnable_host_copy_root_payload(host, LIBERA_SPAWNABLE_RENDER_CONFIGURATION, block.data(), size,
        &size) == LIBERA_OK);
    auto description = LiberaRenderDescriptionHandle{};
    char message[256];
    require(libera_render_describe(block.data(), size, 0, 0, &description, message, sizeof(message)) == LIBERA_OK);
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
    auto item = LiberaDrawInfo{};
    item.structSize = sizeof(item);
    require(libera_render_description_draw(description, draw, &item) == LIBERA_OK &&
        (item.viewDependent & LIBERA_VIEW_DEPENDENT_VIEW_ROWS) && (item.viewDependent & LIBERA_VIEW_DEPENDENT_RIBBON_FACING) &&
        !(item.viewDependent & LIBERA_VIEW_DEPENDENT_SORT)); // a graph may read the projection too
    libera_render_description_destroy(description);

    auto camera = LiberaRibbonCamera{};
    camera.structSize = sizeof(camera);
    camera.position[0] = 3;
    camera.position[2] = 10;
    camera.back[2] = 1;
    camera.projection[1] = 1.5707963267948966;
    camera.projection[2] = 1;
    camera.projection[3] = 0.1;
    const LiberaSpriteVertex* vertices = nullptr;
    const uint32_t* indices = nullptr;
    auto counts = LiberaRibbonCounts{};
    const auto red = [](const LiberaSpriteVertex* v, const LiberaRibbonCounts& c, bool isRed) {
        if (c.vertices == 0) return false;
        for (auto i = 0u; i < c.vertices; ++i)
            if (v[i].r != (isRed ? 1 : 0) || v[i].g != (isRed ? 0 : 1) || v[i].b != 0) return false;
        return true;
    };
    const auto same = [](const LiberaSpriteVertex* a, const LiberaSpriteVertex* b, std::uint32_t count) {
        for (auto i = 0u; i < count; ++i)
            if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].z != b[i].z) return false;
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
    require(red(vertices, counts, true));
    const auto own = counts;
    auto other = camera;
    other.position[0] = -3; // the other colour
    other.position[1] = 6;  // the ribbon runs along X, so only a move across it turns the strip
    const LiberaSpriteVertex* viewVertices = nullptr;
    const uint32_t* viewIndices = nullptr;
    auto view = LiberaRibbonCounts{};
    require(libera_ribbon_adapter_build_view(adapter, 0, &other, &viewVertices, &viewIndices, &view) == LIBERA_OK);
    require(view.vertices == own.vertices && view.indices == own.indices && red(viewVertices, view, false));
    require(!same(viewVertices, vertices, own.vertices)); // it faces the other camera
    require(red(vertices, counts, true)); // the first camera's strip is untouched
    // The same camera again gives the same strip, also after another one was built.
    const LiberaSpriteVertex* again = nullptr;
    require(libera_ribbon_adapter_build_view(adapter, 1, &camera, &again, &viewIndices, &view) == LIBERA_OK);
    require(view.vertices == own.vertices && red(again, view, true) && same(again, vertices, own.vertices));
    require(red(viewVertices, own, false)); // the other slot stays valid
    // An orthographic camera faces along its direction, so its position does not turn the strip (colour aside).
    auto flat = camera;
    flat.projection[0] = 1;
    flat.projection[1] = 10;
    require(libera_ribbon_adapter_build_view(adapter, 2, &flat, &viewVertices, &viewIndices, &view) == LIBERA_OK);
    flat.position[0] = 6;
    flat.position[1] = 6;
    require(libera_ribbon_adapter_build_view(adapter, 3, &flat, &again, &viewIndices, &view) == LIBERA_OK);
    require(same(again, viewVertices, view.vertices));
    require(libera_ribbon_adapter_build_view(adapter, LIBERA_RIBBON_MAX_FURTHER_VIEWS, &other, &viewVertices, &viewIndices,
        &view) == LIBERA_INVALID_ARGUMENT);
    // #341: this ribbon's material reads no particle values, so asking for them changes nothing.
    auto values = LiberaRibbonParticleValues{};
    require(libera_ribbon_adapter_particle_values(adapter, LIBERA_RIBBON_OWN_STRIP, &values) == LIBERA_INVALID_ARGUMENT);
    values.structSize = sizeof(values);
    require(libera_ribbon_adapter_particle_values(adapter, LIBERA_RIBBON_MAX_FURTHER_VIEWS, &values) == LIBERA_INVALID_ARGUMENT);
    require(libera_ribbon_adapter_set_particle_values(0, 1) == LIBERA_INVALID_HANDLE);
    require(libera_ribbon_adapter_set_particle_values(adapter, 1) == LIBERA_OK);
    step();
    require(counts.vertices == own.vertices);
    for (const auto slot : {LIBERA_RIBBON_OWN_STRIP, 0u})
        require(libera_ribbon_adapter_particle_values(adapter, slot, &values) == LIBERA_OK && values.rowCount == 0 &&
            values.vertexCount == 0 && values.structSize == sizeof(values));
    // #501: how the strip looks at each vertex, only when asked for: of length 1, and this strip turns to its camera.
    const float* normals = nullptr;
    auto normalCount = 1u;
    require(libera_ribbon_adapter_set_surface_normals(0, 1) == LIBERA_INVALID_HANDLE);
    require(libera_ribbon_adapter_surface_normals(adapter, LIBERA_RIBBON_OWN_STRIP, nullptr, &normalCount) == LIBERA_INVALID_ARGUMENT);
    require(libera_ribbon_adapter_surface_normals(adapter, LIBERA_RIBBON_MAX_FURTHER_VIEWS, &normals, &normalCount) == LIBERA_INVALID_ARGUMENT);
    require(libera_ribbon_adapter_surface_normals(adapter, LIBERA_RIBBON_OWN_STRIP, &normals, &normalCount) == LIBERA_OK && !normals && normalCount == 0);
    require(libera_ribbon_adapter_set_surface_normals(adapter, 1) == LIBERA_OK);
    step();
    require(libera_ribbon_adapter_build_view(adapter, 0, &other, &viewVertices, &viewIndices, &view) == LIBERA_OK);
    for (const auto slot : {LIBERA_RIBBON_OWN_STRIP, 0u})
    {
        require(libera_ribbon_adapter_surface_normals(adapter, slot, &normals, &normalCount) == LIBERA_OK && normalCount == counts.vertices);
        const auto* strip = slot == 0u ? viewVertices : vertices;
        const auto& eye = slot == 0u ? other : camera;
        for (auto i = 0u; i < normalCount; ++i)
        {
            const auto x = normals[i * 3], y = normals[i * 3 + 1], z = normals[i * 3 + 2];
            require(std::abs(x * x + y * y + z * z - 1) < 1e-4);
            // It stands on the edge across the strip, which faces the camera: so it looks at the camera as far as the strip lets it.
            const auto& a = strip[i & ~1u];
            const auto& b = strip[i | 1u];
            const auto across = std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
            require(std::abs(x * (b.x - a.x) + y * (b.y - a.y) + z * (b.z - a.z)) < 1e-3 * across + 1e-6);
            const auto toEye = std::abs(x * (eye.position[0] - strip[i].x) + y * (eye.position[1] - strip[i].y) + z * (eye.position[2] - strip[i].z));
            require(toEye > 0.5);
        }
    }
    // #574: the same strip straight into an engine's vertices, its camera and what an update does with the strip.
    auto stripInfo = LiberaRibbonStripInfo{};
    require(libera_ribbon_adapter_strip_info(adapter, LIBERA_RIBBON_OWN_STRIP, &stripInfo) == LIBERA_INVALID_ARGUMENT);
    stripInfo.structSize = sizeof(stripInfo);
    require(libera_ribbon_adapter_strip_info(adapter, LIBERA_RIBBON_OWN_STRIP, &stripInfo) == LIBERA_OK);
    require(stripInfo.vertices == counts.vertices && stripInfo.indices == counts.indices && stripInfo.valueRows == 0 && stripInfo.valueRowTexels == 6);
    struct EngineVertex { float uv[2], normal[3], position[3], color[4]; };
    auto written = std::vector<EngineVertex>(stripInfo.vertices);
    auto writtenIndices = std::vector<uint32_t>(stripInfo.indices);
    auto segments = std::vector<float>(stripInfo.vertices * 2, -1.0f);
    auto target = LiberaRibbonStripTarget{};
    target.structSize = sizeof(target);
    target.vertexStride = sizeof(EngineVertex);
    target.vertices = written.data();
    target.position = offsetof(EngineVertex, position);
    target.normal = offsetof(EngineVertex, normal);
    target.tangent = LIBERA_RIBBON_NO_PART;
    target.color = offsetof(EngineVertex, color);
    target.uv = offsetof(EngineVertex, uv);
    target.segments = segments.data();
    target.indices = writtenIndices.data();
    float box[6]{};
    require(libera_ribbon_adapter_write_strip(adapter, LIBERA_RIBBON_OWN_STRIP, &target, box) == LIBERA_OK);
    require(libera_ribbon_adapter_geometry(adapter, &vertices, &indices, &counts) == LIBERA_OK);
    for (auto index = 0u; index < stripInfo.vertices; ++index)
    {
        require(written[index].position[0] == vertices[index].x && written[index].position[2] == vertices[index].z);
        require(written[index].uv[1] == vertices[index].v && written[index].color[0] == vertices[index].r && segments[index * 2] == 0);
        require(box[1] <= vertices[index].y && box[4] >= vertices[index].y);
    }
    require(std::equal(writtenIndices.begin(), writtenIndices.end(), indices));
    target.color = sizeof(EngineVertex);
    require(libera_ribbon_adapter_write_strip(adapter, LIBERA_RIBBON_OWN_STRIP, &target, box) == LIBERA_INVALID_ARGUMENT);
    auto hostCamera = LiberaRibbonHostCamera{};
    hostCamera.structSize = sizeof(hostCamera);
    hostCamera.present = 1;
    hostCamera.axes[0] = hostCamera.axes[4] = hostCamera.axes[8] = 2;
    hostCamera.origin[0] = 100;
    hostCamera.position[0] = 104;
    hostCamera.forward[1] = 1;
    hostCamera.projection[1] = hostCamera.projection[2] = 1;
    hostCamera.projection[3] = 0.1;
    auto placed = LiberaRibbonCamera{};
    placed.structSize = sizeof(placed);
    require(libera_ribbon_adapter_camera(adapter, &hostCamera, &placed) == LIBERA_OK);
    require(placed.position[0] == 2 && placed.position[1] == 0 && placed.back[1] == -1 && placed.projection[1] == 1);
    hostCamera.axes[8] = 0;
    require(libera_ribbon_adapter_camera(adapter, &hostCamera, &placed) == LIBERA_INVALID_ARGUMENT); // it faces the camera
    auto build = 9u;
    require(libera_ribbon_adapter_decide_strip(adapter, 0, 0, 0, &build) == LIBERA_OK && build == LIBERA_RIBBON_STRIP_NOTHING);
    require(libera_ribbon_adapter_decide_strip(adapter, 0, 1, 1, &build) == LIBERA_OK && build == LIBERA_RIBBON_STRIP_KEEP_LAST);
    require(libera_ribbon_adapter_decide_strip(adapter, 0, 1, 0, &build) == LIBERA_OK && build == LIBERA_RIBBON_STRIP_BUILD);
    auto wants = 9u;
    require(libera_ribbon_adapter_wants_topology_compute(adapter, host, &wants) == LIBERA_OK && wants == 0);
    require(libera_ribbon_adapter_take_fallback(adapter, &wants) == LIBERA_OK && wants == LIBERA_TOPOLOGY_FALLBACK_NONE);
    double lanes[4] = {1, 2, 3, 4};
    require(libera_render_input_read(host, nullptr, nullptr, 0, 4, lanes) == LIBERA_OK && lanes[3] == 4);
    lanes[1] = 1e300;
    require(libera_render_input_read(host, nullptr, nullptr, 0, 4, lanes) == LIBERA_NON_FINITE);
    require(libera_render_input_read(host, nullptr, nullptr, 0, 1, lanes) == LIBERA_OK);
    require(libera_ribbon_adapter_set_surface_normals(adapter, 0) == LIBERA_OK);
    step();
    require(libera_ribbon_adapter_surface_normals(adapter, LIBERA_RIBBON_OWN_STRIP, &normals, &normalCount) == LIBERA_OK && normalCount == 0);
    // #254: no view draws it: the topology keeps running, nothing is built, then it builds again at once.
    require(libera_ribbon_adapter_set_build_mesh(adapter, 0) == LIBERA_OK);
    step();
    require(counts.vertices == 0 && counts.indices == 0);
    require(libera_ribbon_adapter_build_view(adapter, 0, &other, &viewVertices, &viewIndices, &view) ==
        LIBERA_INVALID_ARGUMENT && view.vertices == 0);
    // #487: a view sees it after all: the strip of that very update, once.
    require(libera_ribbon_adapter_build_pending(adapter, host, nullptr, &camera) == LIBERA_OK);
    require(libera_ribbon_adapter_geometry(adapter, &vertices, &indices, &counts) == LIBERA_OK && red(vertices, counts, true));
    const auto late = std::vector<LiberaSpriteVertex>(vertices, vertices + counts.vertices);
    require(libera_ribbon_adapter_build_view(adapter, 0, &other, &viewVertices, &viewIndices, &view) == LIBERA_OK && red(viewVertices, view, false));
    require(libera_ribbon_adapter_build_pending(adapter, host, nullptr, &camera) == LIBERA_INVALID_ARGUMENT);
    require(libera_ribbon_adapter_set_build_mesh(adapter, 1) == LIBERA_OK);
    require(libera_ribbon_adapter_update(adapter, host, nullptr, frame / 60.0, &camera) == LIBERA_OK);
    require(libera_ribbon_adapter_geometry(adapter, &vertices, &indices, &counts) == LIBERA_OK);
    require(counts.vertices == late.size() && std::memcmp(vertices, late.data(), late.size() * sizeof(late[0])) == 0);
    require(libera_ribbon_adapter_build_pending(adapter, host, nullptr, &camera) == LIBERA_INVALID_ARGUMENT); // built already
    step();
    require(red(vertices, counts, true));
    libera_ribbon_adapter_destroy(adapter);
    require(libera_spawnable_host_release(host) == LIBERA_OK);
    std::printf("ribbon views: %u vertices, another camera and a skipped build ok\n", own.vertices);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 5) {
        std::puts("interop adapters: no fixtures given");
        return 77;
    }
    ribbon(argv[1]);
    procedural(argv[2]);
    modelOfASpline(argv[3]);
    modelOfASpline(argv[4]); // drawn by the GPU
    for (auto index = 5; index < argc; ++index) ribbonViews(argv[index]);
    std::puts("interop adapters: ok");
    return 0;
}
