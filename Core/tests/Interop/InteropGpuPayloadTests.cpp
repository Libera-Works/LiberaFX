// #139: GPU payloads through the C ABI (liberafx/Gpu.h). Crafted cases, then (with a fixture
// directory) every getter on every GPU scope of every compiled package there, read through the spawnable host.
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Gpu/LbGpuInstructions.generated.h"
#include "../Package/PackageBlockEncoder.h"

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
auto text(LiberaGpuPayloadHandle handle, uint32_t which, uint32_t owner, uint32_t index, uint32_t part) -> std::string
{
    auto size = std::uint64_t{};
    const auto first = libera_gpu_payload_string(handle, which, owner, index, part, nullptr, 0, &size);
    require(first == (size ? LIBERA_INSUFFICIENT_WORK : LIBERA_OK));
    auto bytes = std::string(size, '\0');
    if (size)
        require(libera_gpu_payload_string(handle, which, owner, index, part, reinterpret_cast<uint8_t*>(bytes.data()), size, &size) ==
            LIBERA_OK);
    const std::uint8_t* lies = nullptr; // the same, where it lies
    require(libera_gpu_payload_text(handle, which, owner, index, part, &lies, &size) == LIBERA_OK && size == bytes.size());
    require(bytes == reinterpret_cast<const char*>(lies));
    return bytes;
}

template <typename T>
auto values(LiberaGpuPayloadHandle handle, uint32_t which, uint32_t owner, uint32_t index, std::size_t width = 1) -> std::vector<T>
{
    auto count = std::uint64_t{};
    const auto first = libera_gpu_payload_values(handle, which, owner, index, nullptr, 0, &count);
    require(first == (count ? LIBERA_INSUFFICIENT_WORK : LIBERA_OK));
    auto out = std::vector<T>(static_cast<std::size_t>(count) * width);
    if (count) require(libera_gpu_payload_values(handle, which, owner, index, out.data(), count, &count) == LIBERA_OK);
    const void *lies = nullptr, *again = nullptr;
    const auto result = libera_gpu_payload_list(handle, which, owner, index, &lies, &count);
    if (which == LIBERA_GPU_VALUES_RENDERER_MATERIAL_PARAMETERS) require(result == LIBERA_INVALID_ARGUMENT && !lies);
    else
    {
        require(result == LIBERA_OK && static_cast<std::size_t>(count) * width == out.size() && (lies != nullptr) == !out.empty());
        require(out.empty() || std::memcmp(lies, out.data(), out.size() * sizeof(T)) == 0);
        require(libera_gpu_payload_list(handle, which, owner, index, &again, &count) == LIBERA_OK && again == lies);
    }
    return out;
}

auto read(const std::string& containers, const std::string& programs, const std::string& render, LiberaGpuPayloadHandle& handle,
    char* message, uint64_t capacity) -> LiberaResult
{
    // "[]" has no block; the message about it is one of a scope that has.
    const auto list = containers == "[]" ? std::string(R"([{"id":"99999999-9999-9999-9999-999999999999"}])") : containers;
    const auto block = liberafx::blocks::test::gpuBlock(list, programs);
    const auto draws = render.empty() ? std::vector<uint8_t>{} : liberafx::blocks::test::drawBlock(render);
    return libera_gpu_payload_read(block.data(), block.size(), draws.data(), draws.size(), 0, &handle,
        message, capacity);
}

// Every getter on one payload; returns the number of programs.
auto walk(LiberaGpuPayloadHandle handle) -> std::uint32_t
{
    auto info = LiberaGpuPayloadInfo{};
    info.structSize = sizeof(info);
    require(libera_gpu_payload_info(handle, &info) == LIBERA_OK && info.structSize == sizeof(info));
    require(values<std::uint8_t>(handle, LIBERA_GPU_VALUES_CONTAINERS, 0, 0, 16).size() == info.containerCount * 16u);
    require(values<std::uint8_t>(handle, LIBERA_GPU_VALUES_PARENT_SCOPES, 0, 0, 16).size() == info.parentScopeCount * 16u);
    require(!text(handle, LIBERA_GPU_STRING_RENDER_VIEW, 0, 0, 0).empty());
    for (auto p = 0u; p < info.programCount; ++p)
    {
        auto program = LiberaGpuProgramInfo{};
        program.structSize = sizeof(program);
        require(libera_gpu_payload_program(handle, p, &program) == LIBERA_OK && program.capacity > 0);
        require(std::strcmp(libera_gpu_batch_fallback_name(program.batchFallback), "unknown") != 0); // #274
        // Programs that draw topologies keep a pass per instance (docs/design/gpu-children.md §5).
        require(program.topologyDrawCount == 0 || program.batchFallback == LIBERA_GPU_BATCH_FALLBACK_TOPOLOGY);
        require(text(handle, LIBERA_GPU_STRING_CONTENT_HASH, p, 0, 0).size() == 64);
        auto constraints = LiberaGpuConstraints{};
        constraints.structSize = sizeof(constraints);
        for (auto c = 0u; c <= program.constraintCount; ++c)
            require(libera_gpu_payload_constraints(handle, p, c, &constraints) == (c < program.constraintCount ? LIBERA_OK : LIBERA_INVALID_ARGUMENT));
        for (auto stage = 0u; stage < 2u; ++stage)
        {
            auto kernel = LiberaGpuKernelInfo{};
            kernel.structSize = sizeof(kernel);
            require(libera_gpu_payload_kernel(handle, p, stage, &kernel) == LIBERA_OK && kernel.threadsX == 64);
            const auto packet = values<std::uint8_t>(handle, LIBERA_GPU_VALUES_KERNEL_PACKET, p, stage);
            // #225: a 64-byte header, 32-byte instructions, then the constant pool (its word count at offset 28).
            require(packet.size() >= liberafx::gpu::kLbGpuPacketHeaderBytes && packet.size() == kernel.packetBytes);
            auto constantWords = std::uint32_t{};
            std::memcpy(&constantWords, packet.data() + 28, sizeof(constantWords));
            require(packet.size() == liberafx::gpu::gpuPacketBytes(kernel.instructions, constantWords));
            require(std::memcmp(packet.data(), "LGPK", 4) == 0 && !text(handle, LIBERA_GPU_STRING_KERNEL_ID, p, stage, 0).empty());
        }
        for (auto r = 0u; r < program.resourceCount; ++r)
        {
            auto resource = LiberaGpuResourceInfo{};
            resource.structSize = sizeof(resource);
            require(libera_gpu_payload_resource(handle, p, r, &resource) == LIBERA_OK && resource.slot == r);
            require(!text(handle, LIBERA_GPU_STRING_RESOURCE_ID, p, r, 0).empty());
            require(text(handle, LIBERA_GPU_STRING_RESOURCE_PATH, p, r, 0).empty() == ((resource.flags & LIBERA_GPU_RESOURCE_GENERATED) != 0));
        }
        for (auto r = 0u; r < program.rendererCount; ++r)
        {
            auto renderer = LiberaGpuRendererInfo{};
            renderer.structSize = sizeof(renderer);
            require(libera_gpu_payload_renderer(handle, p, r, &renderer) == LIBERA_OK && renderer.renderStride > 0);
            const auto graph = values<std::uint8_t>(handle, LIBERA_GPU_VALUES_RENDERER_RENDER_GRAPH, p, r);
            auto graphConstants = std::uint32_t{};
            require(graph.size() >= liberafx::gpu::kLbGpuPacketHeaderBytes);
            std::memcpy(&graphConstants, graph.data() + 28, sizeof(graphConstants));
            require(graph.size() == liberafx::gpu::gpuPacketBytes(renderer.renderInstructions, graphConstants));
            require(values<double>(handle, LIBERA_GPU_VALUES_RENDERER_SPRITE_ANIMATION, p, r).empty() ==
                ((renderer.flags & LIBERA_GPU_RENDERER_HAS_SPRITE_ANIMATION) == 0));
            (void)text(handle, LIBERA_GPU_STRING_RENDERER_MATERIAL, p, r, 0);
            (void)text(handle, LIBERA_GPU_STRING_RENDERER_MODEL_ASSET, p, r, 0);
            const uint32_t counts[] = {renderer.materialCount, renderer.textureCount, renderer.inputCount, renderer.modelMaterialCount,
                renderer.modelTextureCount, renderer.modelInputCount};
            for (auto list = 0u; list < 6u; ++list)
            {
                for (auto entry = 0u; entry < counts[list]; ++entry)
                {
                    auto size = std::uint64_t{};
                    if (list == LIBERA_DRAW_LIST_INPUTS || list == LIBERA_DRAW_LIST_MODEL_INPUTS)
                    {
                        auto input = LiberaDrawInput{};
                        input.structSize = sizeof(input);
                        require(libera_gpu_payload_renderer_input(handle, p, r, list, entry, &input) == LIBERA_OK && input.width >= 1);
                    }
                    else
                    {
                        auto resource = LiberaDrawResource{};
                        resource.structSize = sizeof(resource);
                        require(libera_gpu_payload_renderer_resource(handle, p, r, list, entry, &resource) == LIBERA_OK);
                    }
                    const auto result = libera_gpu_payload_renderer_list_string(handle, p, r, list, entry, 0, nullptr, 0, &size);
                    require(result == LIBERA_OK || result == LIBERA_INSUFFICIENT_WORK);
                }
            }
        }
        for (auto t = 0u; t < program.topologyDrawCount; ++t)
        {
            auto draw = LiberaGpuTopologyInfo{};
            draw.structSize = sizeof(draw);
            require(libera_gpu_payload_topology(handle, p, t, &draw) == LIBERA_OK && draw.subdivisions >= 1);
            require(!text(handle, LIBERA_GPU_STRING_TOPOLOGY_MATERIAL, p, t, 0).empty());
            require(values<std::uint8_t>(handle, LIBERA_GPU_VALUES_TOPOLOGY_CUSTOM_PACKET, p, t).empty() ==
                ((draw.flags & LIBERA_GPU_TOPOLOGY_HAS_CUSTOM) == 0));
            require(values<float>(handle, LIBERA_GPU_VALUES_TOPOLOGY_CUSTOM_INPUTS, p, t).size() == draw.customInputCount * 4u);
            require(values<std::uint8_t>(handle, LIBERA_GPU_VALUES_TOPOLOGY_RENDER_GRAPH, p, t).empty() ==
                ((draw.flags & LIBERA_GPU_TOPOLOGY_HAS_RENDER_GRAPH) == 0));
            // #524: only the rules that look for neighbours ask which ones may join.
            require((draw.flags & LIBERA_GPU_TOPOLOGY_JOINS) == 0 ||
                (draw.rule >= LIBERA_GPU_TOPOLOGY_SPATIAL && draw.rule <= LIBERA_GPU_TOPOLOGY_PROPAGATION));
        }
        for (auto f = 0u; f < program.particleFieldCount; ++f)
        {
            auto field = LiberaGpuParticleField{};
            field.structSize = sizeof(field);
            require(libera_gpu_payload_particle_field(handle, p, f, &field) == LIBERA_OK && field.cell > 0);
        }
        for (auto tag = 0u; tag < program.fieldSourceTagCount; ++tag)
            require(!text(handle, LIBERA_GPU_STRING_FIELD_SOURCE_TAG, p, 0, tag).empty());
    }
    for (auto volume = 0u; volume < 2u; ++volume)
    {
        for (auto index = 0u; index < (volume ? info.fluid3DCount : info.fluid2DCount); ++index)
        {
            auto fluid = LiberaGpuFluidInfo{};
            fluid.structSize = sizeof(fluid);
            require(libera_gpu_payload_fluid(handle, volume, index, &fluid) == LIBERA_OK);
            if (volume)
            {
                auto settings = LiberaGpuFluid3DSettings{};
                settings.structSize = sizeof(settings);
                require(libera_gpu_payload_fluid3d_settings(handle, index, &settings) == LIBERA_OK && settings.width >= 8);
                auto publish = LiberaGpuPointSetPublish{};
                publish.structSize = sizeof(publish);
                auto amount = 0.0f, fromSpeed = 0.0f;
                for (auto event = 0u; event < fluid.surfaceEventCount; ++event) // #399
                    require(libera_gpu_payload_fluid3d_events(handle, index, event, &publish, &amount, &fromSpeed) == LIBERA_OK &&
                        publish.slots > 0 && publish.regionWords > 0 && publish.topology == 0xffffffffu && publish.events == 0 && fromSpeed > 0);
                require(libera_gpu_payload_fluid3d_events(handle, index, fluid.surfaceEventCount, &publish, &amount, &fromSpeed) != LIBERA_OK);
                for (auto tag = 0u; tag < fluid.fieldSourceTagCount; ++tag)
                    require(!text(handle, LIBERA_GPU_STRING_FLUID3D_SOURCE_TAG, 0, index, tag).empty());
            }
            else
            {
                auto settings = LiberaGpuFluid2DSettings{};
                settings.structSize = sizeof(settings);
                require(libera_gpu_payload_fluid2d_settings(handle, index, &settings) == LIBERA_OK && settings.width > 0);
                require(text(handle, LIBERA_GPU_STRING_FLUID2D_MATERIAL, 0, index, 0).rfind("builtin:fluid-", 0) == 0);
            }
            for (auto tag = 0u; tag < fluid.fieldTagCount; ++tag)
                require(!text(handle, volume ? LIBERA_GPU_STRING_FLUID3D_FIELD_TAG : LIBERA_GPU_STRING_FLUID2D_FIELD_TAG, 0, index, tag).empty());
        }
    }
    for (auto index = 0u; index < info.generatedDrawBindingCount; ++index)
    {
        auto binding = LiberaGpuGeneratedDrawBinding{};
        binding.structSize = sizeof(binding);
        require(libera_gpu_payload_generated_draw_binding(handle, index, &binding) == LIBERA_OK && binding.association == 2);
        (void)text(handle, LIBERA_GPU_STRING_GENERATED_DRAW_NAME, 0, index, 0);
    }
    for (auto index = 0u; index < info.ancestorProducerCount; ++index)
    {
        auto producer = LiberaGpuAncestorProducer{};
        producer.structSize = sizeof(producer);
        require(libera_gpu_payload_ancestor_producer(handle, index, &producer) == LIBERA_OK);
    }
    return info.programCount;
}

auto wrongMaterial(std::string text) -> std::string
{
    const auto at = text.find("builtin:fluid-water");
    require(at != std::string::npos);
    return text.replace(at, 19, "builtin:fluid-alpha");
}

void crafted()
{
    const auto fluid = std::string("22222222-2222-2222-2222-222222222222");
    const auto containers = R"([{"id":")" + fluid + R"("}])";
    const auto programs = R"({"version":1,"programs":[],"fluidPrograms":[{"nodeId":")" + fluid + R"(","settings":{"version":1,)"
        R"("width":64,"height":32,"domainWidth":2,"domainHeight":1,"pressureIterations":20,"maximumStep":0.0166,"maximumSubsteps":4,)"
        R"("velocityDissipation":0.1,"densityDissipation":0.2,"sourceEnabled":true,"sourceSetsSpeed":true,"sourceX":0.5,"sourceY":0.2,"sourceRadius":0.1,)"
        R"("sourceDensity":10,"sourceVelocityX":0,"sourceVelocityY":2,"buoyancy":1,"colorR":1,"colorG":0.5,"colorB":1,"colorA":1,"exposureCompensation":0.75,)"
        R"("model":"FreeSurface"},"renderer":{"material":"builtin:fluid-water","sizeScale":25},)"
        R"("fieldGrid":{"tags":["Water"],"factor":1,"dims":[64,32,1]}}]})";
    auto handle = LiberaGpuPayloadHandle{};
    char message[256];
    require(read(containers, programs, "", handle, message, sizeof(message)) == LIBERA_OK && handle);
    require(walk(handle) == 0);
    auto info = LiberaGpuPayloadInfo{};
    info.structSize = 8; // an older, smaller struct: only the fields that fit
    require(libera_gpu_payload_info(handle, &info) == LIBERA_OK && info.structSize == 8 && info.containerCount == 1);
    auto fluidInfo = LiberaGpuFluidInfo{};
    fluidInfo.structSize = sizeof(fluidInfo);
    require(libera_gpu_payload_fluid(handle, 0, 0, &fluidInfo) == LIBERA_OK && fluidInfo.sizeScale == 25 && fluidInfo.fieldTagCount == 1);
    require(fluidInfo.fieldDims[0] == 64 && fluidInfo.fieldDims[1] == 32 && (fluidInfo.flags & LIBERA_GPU_FLUID_AUTOMATIC_PLANE));
    require(libera_gpu_payload_fluid(handle, 1, 0, &fluidInfo) == LIBERA_INVALID_ARGUMENT);
    auto settings = LiberaGpuFluid2DSettings{};
    settings.structSize = sizeof(settings);
    require(libera_gpu_payload_fluid2d_settings(handle, 0, &settings) == LIBERA_OK && settings.model == 1 && settings.colorG == 0.5f &&
        settings.exposureCompensation == 0.75f);
    require(text(handle, LIBERA_GPU_STRING_FLUID2D_MATERIAL, 0, 0, 0) == "builtin:fluid-water");
    require(text(handle, LIBERA_GPU_STRING_FLUID2D_FIELD_TAG, 0, 0, 0) == "Water");
    require(text(handle, LIBERA_GPU_STRING_RENDER_VIEW, 0, 0, 0) == "Game");
    auto byteCount = std::uint64_t{};
    std::uint8_t small[4];
    require(libera_gpu_payload_string(handle, LIBERA_GPU_STRING_FLUID2D_MATERIAL, 0, 0, 0, small, sizeof(small), &byteCount) ==
        LIBERA_INSUFFICIENT_WORK && byteCount == 19);
    const auto ids = values<std::uint8_t>(handle, LIBERA_GPU_VALUES_CONTAINERS, 0, 0, 16);
    require(ids.size() == 16 && ids[0] == 0x22);
    auto program = LiberaGpuProgramInfo{};
    program.structSize = sizeof(program);
    require(libera_gpu_payload_program(handle, 0, &program) == LIBERA_INVALID_ARGUMENT);
    require(libera_gpu_payload_string(handle, 99, 0, 0, 0, nullptr, 0, &byteCount) == LIBERA_INVALID_ARGUMENT);
    const std::uint8_t* lies = small;
    const void* list = small;
    require(libera_gpu_payload_text(handle, 99, 0, 0, 0, &lies, &byteCount) == LIBERA_INVALID_ARGUMENT && !lies && byteCount == 0);
    require(libera_gpu_payload_text(handle, LIBERA_GPU_STRING_RENDER_VIEW, 0, 0, 0, nullptr, &byteCount) == LIBERA_INVALID_ARGUMENT);
    require(libera_gpu_payload_text(nullptr, LIBERA_GPU_STRING_RENDER_VIEW, 0, 0, 0, &lies, &byteCount) == LIBERA_INVALID_HANDLE);
    require(libera_gpu_payload_list(handle, LIBERA_GPU_VALUES_KERNEL_PACKET, 0, 0, &list, &byteCount) == LIBERA_INVALID_ARGUMENT && !list);
    require(libera_gpu_payload_list(nullptr, LIBERA_GPU_VALUES_CONTAINERS, 0, 0, &list, &byteCount) == LIBERA_INVALID_HANDLE);
    libera_gpu_payload_destroy(handle);
    require(libera_gpu_payload_info(nullptr, &info) == LIBERA_INVALID_HANDLE);

    // Failures leave no handle and say why.
    handle = reinterpret_cast<LiberaGpuPayloadHandle>(1);
    require(read(containers, wrongMaterial(programs), "", handle, message, sizeof(message)) == LIBERA_UNSUPPORTED_BINARY);
    require(handle == nullptr && std::strstr(message, "expected builtin:fluid-water"));
    require(read("[]", programs, "", handle, message, sizeof(message)) == LIBERA_INVALID_BINARY && !handle);
    require(std::strstr(message, "container"));
    require(libera_gpu_payload_read(nullptr, 1, nullptr, 0, 0, &handle, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
    // #455: a Flow Map brings a texture and is not drawn; nothing else has one.
    const auto flowMap = [&](const char* model, const char* rest)
    {
        auto text = programs;
        const auto marker = std::string(R"("model":"FreeSurface"})");
        const auto at = text.find(marker);
        require(at != std::string::npos);
        text.replace(at, marker.size(), std::string(R"("model":")") + model + "\"}" + rest);
        const auto material = text.find("builtin:fluid-water");
        require(material != std::string::npos);
        return text.replace(material, 19, "builtin:fluid-alpha");
    };
    require(read(containers, flowMap("FlowMap", R"(,"texture":"/Game/T_Flow.T_Flow","automaticPlane":false)"), "", handle, message, sizeof(message)) == LIBERA_OK && handle);
    require(libera_gpu_payload_fluid2d_settings(handle, 0, &settings) == LIBERA_OK && settings.model == 4);
    require(text(handle, LIBERA_GPU_STRING_FLUID2D_TEXTURE, 0, 0, 0) == "/Game/T_Flow.T_Flow");
    libera_gpu_payload_destroy(handle);
    for (const auto& refused : {flowMap("FlowMap", R"(,"automaticPlane":false)"), flowMap("FlowMap", R"(,"texture":"/Game/T_Flow.T_Flow")"),
             flowMap("Smoke", R"(,"texture":"/Game/T_Flow.T_Flow")")})
    {
        require(read(containers, refused, "", handle, message, sizeof(message)) != LIBERA_OK && !handle);
        require(std::strstr(message, "a Flow Map, and nothing else, needs a texture"));
    }
    // Empty scopes read empty.
    require(libera_gpu_payload_read(nullptr, 0, nullptr, 0, 0, &handle, nullptr, 0) == LIBERA_OK && handle);
    require(walk(handle) == 0);
    libera_gpu_payload_destroy(handle);
}

// A program delivery with empty Spawn and Update kernels. Their ids are GUIDs, so the LGPK header carries the GUID
// bytes as the kernel key; the canonical program is "{}".
auto delivery(const std::string& nodeId) -> std::string
{
    const auto kernel = [](const char* id, std::uint32_t stage) {
        auto bytes = std::vector<std::uint8_t>(64);
        const auto put = [&](std::size_t at, std::uint32_t value) {
            for (auto lane = 0u; lane < 4u; ++lane) bytes[at + lane] = static_cast<std::uint8_t>(value >> (lane * 8));
        };
        std::memcpy(bytes.data(), "LGPK", 4);
        put(4, 1);
        put(8, 32); // #225: 32-byte instructions, no constants
        put(16, 1);
        put(20, stage);
        put(24, liberafx::gpu::kLbGpuBuiltInPacketHash);
        put(48, stage);
        put(52, liberafx::gpu::gpuParticleLayout(0));
        auto hex = std::string{};
        for (auto* digit = id; *digit; ++digit)
            if (*digit != '-') hex += *digit;
        const auto nibble = [](char digit) { return static_cast<std::uint32_t>(digit <= '9' ? digit - '0' : digit - 'a' + 10); };
        for (auto at = 0u; at < 16u; ++at) bytes[32 + at] = static_cast<std::uint8_t>(nibble(hex[2 * at]) << 4 | nibble(hex[2 * at + 1]));
        static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        auto out = std::string{};
        for (auto index = std::size_t{}; index < bytes.size(); index += 3)
        {
            const auto remaining = bytes.size() - index;
            const auto bits = std::uint32_t{bytes[index]} << 16 | (remaining > 1 ? std::uint32_t{bytes[index + 1]} << 8 : 0u) |
                (remaining > 2 ? std::uint32_t{bytes[index + 2]} : 0u);
            out += alphabet[bits >> 18 & 63];
            out += alphabet[bits >> 12 & 63];
            out += remaining > 1 ? alphabet[bits >> 6 & 63] : '=';
            out += remaining > 2 ? alphabet[bits & 63] : '=';
        }
        return out;
    };
    const auto spawn = "44444444-4444-4444-4444-444444444444", update = "55555555-5555-5555-5555-555555555555";
    char table[9];
    std::snprintf(table, sizeof(table), "%08x", liberafx::gpu::kLbGpuBuiltInTableHash);
    const auto packs = R"("operators":[],"operatorPacks":[{"id":"libera.nodes.gpu","table":")" +
        std::string(table) + R"("}],)";
    return R"({"nodeId":")" + nodeId + R"(","metadata":{"version":1,"purpose":"SourceExport",)"
        R"("runtimeExecuted":false,"particleStride":32,"programId":"p","contentHash":)"
        R"("0000000000000000000000000000000000000000000000000000000000000000","capacity":10,)"
        R"("hasSpawnRate":true,"spawnRate":5,"dynamicSpawnRate":false,"resources":[],"kernels":[{"id":")" + std::string(spawn) +
        R"(","stage":"Spawn","threadsX":64,"dispatchGroupsX":1},{"id":")" + update + R"(","stage":"Update","threadsX":64,)"
        R"("dispatchGroupsX":1}],"flow":[{"id":"s","kind":"Spawn","kernelId":")" + spawn + R"("},{"id":"u","kind":"Update",)"
        R"("kernelId":")" + update + R"("}]},"registerKernels":[{"id":")" + spawn + R"(","stage":"Spawn",)" + packs + R"("base64":")" +
        kernel(spawn, 0) + R"("},{"id":")" + update + R"(","stage":"Update",)" + packs + R"("base64":")" + kernel(update, 1) +
        R"("}],"resourceAssetPaths":{},"rendererBindingsVersion":1,"rendererBindings":[]})";
}

void program()
{
    auto handle = LiberaGpuPayloadHandle{};
    char message[256];
    const auto id = std::string("11111111-1111-1111-1111-111111111111");
    const auto text = R"({"version":1,"programs":[{"nodeId":")" + id + R"(","delivery":)" + delivery(id) + "}]}";
    if (read(R"([{"id":")" + id + R"("}])", text, "", handle, message, sizeof(message)) != LIBERA_OK) std::fprintf(stderr, "%s\n", message);
    require(handle && walk(handle) == 1);
    auto info = LiberaGpuProgramInfo{};
    info.structSize = sizeof(info);
    require(libera_gpu_payload_program(handle, 0, &info) == LIBERA_OK && info.capacity == 10 && info.nodeId[0] == 0x11);
    require((info.flags & LIBERA_GPU_PROGRAM_HAS_SPAWN_RATE) && info.spawnRate == 5);
    // #274: a plain program's instances run together; every reason has its stable name.
    require(info.batchFallback == LIBERA_GPU_BATCH_FALLBACK_NONE);
    require(std::strcmp(libera_gpu_batch_fallback_name(LIBERA_GPU_BATCH_FALLBACK_NONE), "batch") == 0);
    require(std::strcmp(libera_gpu_batch_fallback_name(LIBERA_GPU_BATCH_FALLBACK_TOPOLOGY), "topology") == 0);
    require(std::strcmp(libera_gpu_batch_fallback_name(LIBERA_GPU_BATCH_FALLBACK_WORLD_FIELDS), "worldFields") == 0);
    require(std::strcmp(libera_gpu_batch_fallback_name(99), "unknown") == 0);
    libera_gpu_payload_destroy(handle);
    // An older block, and bytes that are no block, leave no handle.
    const auto bytes = [&](const std::string& data) {
        handle = reinterpret_cast<LiberaGpuPayloadHandle>(1);
        return libera_gpu_payload_read(reinterpret_cast<const uint8_t*>(data.data()), data.size(), nullptr, 0, 0, &handle, message, sizeof(message));
    };
    require(bytes(text) == LIBERA_UNSUPPORTED_BINARY && !handle && std::strstr(message, "export the effect again"));
    require(bytes("LFGE") == LIBERA_INVALID_BINARY && !handle && std::strstr(message, "damaged"));
}

// #327: gives Core the list of a project's interpreter, as an engine does; an empty path takes it away.
void setProjectOperators(const std::filesystem::path& list)
{
    auto file = std::ifstream(list, std::ios::binary);
    const auto block = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
    char message[512];
    require(list.empty() != !block.empty());
    const auto result = libera_gpu_set_project_operators(block.data(), block.size(), message, sizeof(message));
    if (result != LIBERA_OK) std::fprintf(stderr, "%s\n", message);
    require(result == LIBERA_OK && message[0] == '\0');
    if (block.empty()) return;
    char shipped[65], table[9];
    require(libera_gpu_project_shaders_identity(block.data(), block.size(), shipped, sizeof(shipped), table, sizeof(table), message, sizeof(message)) == LIBERA_OK &&
        std::strlen(shipped) == 64 && std::strlen(table) == 0); // a list for Godot: the table is Unity's
    require(libera_gpu_project_shaders_identity(block.data(), block.size(), shipped, 64, table, sizeof(table), nullptr, 0) == LIBERA_INSUFFICIENT_WORK);
}

void projectOperators()
{
    char message[128];
    const auto* broken = "{}";
    require(libera_gpu_set_project_operators(reinterpret_cast<const std::uint8_t*>(broken), 2, message, sizeof(message)) == LIBERA_UNSUPPORTED_BINARY);
    require(std::strstr(message, "The project's shader list was made by an older tool"));
    require(libera_gpu_set_project_operators(nullptr, 1, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
    require(libera_gpu_set_project_operators(nullptr, 0, nullptr, 0) == LIBERA_OK);
}

// The node packs of a program that runs the function of studio.nodes.fx 1.0.0, against the version in the shaders.
void nodePack(LiberaGpuPayloadHandle handle, const char* running, const char* notice)
{
    auto info = LiberaGpuProgramInfo{};
    info.structSize = sizeof(info);
    require(libera_gpu_payload_program(handle, 0, &info) == LIBERA_OK && info.nodePackCount == 1);
    const auto of = [&](std::uint32_t which) { return text(handle, which, 0, 0, 0); };
    require(of(LIBERA_GPU_STRING_NODE_PACK) == "studio.nodes.fx" && of(LIBERA_GPU_STRING_NODE_PACK_EXPORTED) == "1.0.0");
    require(of(LIBERA_GPU_STRING_NODE_PACK_RUNNING) == running);
    std::uint8_t line[256];
    auto size = std::uint64_t{};
    require(libera_gpu_payload_node_pack_notice(handle, 0, 0, "Sparks", line, sizeof(line), &size) == LIBERA_OK);
    require(std::string(reinterpret_cast<const char*>(line), static_cast<std::size_t>(size)) == notice);
    require(libera_gpu_payload_node_pack_notice(handle, 0, 1, "Sparks", line, sizeof(line), &size) == LIBERA_INVALID_ARGUMENT);
    require(libera_gpu_payload_node_pack_notice(handle, 0, 0, nullptr, line, sizeof(line), &size) == LIBERA_INVALID_ARGUMENT);
}

// #394: a scope's render configuration from the host is what the text itself gives, with and without the preview's draws.
void planned(LiberaSpawnableHostHandle host, std::uint32_t scope, const std::vector<std::uint8_t>& render)
{
    char message[512];
    for (auto preview = 0u; preview < 2 && !render.empty(); ++preview)
    {
        auto text = LiberaRenderDescriptionHandle{}, shared = text;
        const auto result = libera_render_describe(render.data(), render.size(), preview, 0, &text, message, sizeof(message));
        require(libera_spawnable_host_render_description(host, scope, preview, 0, &shared, message, sizeof(message)) == result);
        if (result != LIBERA_OK) continue;
        auto one = LiberaRenderDescriptionInfo{}, other = one;
        one.structSize = other.structSize = sizeof(one);
        require(libera_render_description_info(text, &one) == LIBERA_OK && libera_render_description_info(shared, &other) == LIBERA_OK);
        require(one.drawCount == other.drawCount);
        libera_render_description_destroy(text);
        libera_render_description_destroy(shared);
    }
}

void planArguments()
{
    char message[64];
    const std::uint8_t noPackage[4]{1, 2, 3, 4};
    auto plan = LiberaEffectPlanHandle{};
    require(libera_effect_plan_hold(nullptr, 0, &plan) != LIBERA_OK && !plan);
    require(libera_effect_plan_hold(noPackage, sizeof(noPackage), &plan) != LIBERA_OK && !plan);
    require(libera_effect_plan_hold(noPackage, sizeof(noPackage), nullptr) == LIBERA_INVALID_ARGUMENT);
    libera_effect_plan_release(nullptr);
    auto payload = LiberaGpuPayloadHandle{};
    require(libera_spawnable_host_gpu_payload(LiberaSpawnableHostHandle{}, 0, 0, &payload, message, sizeof(message)) != LIBERA_OK && !payload);
    auto description = LiberaRenderDescriptionHandle{};
    require(libera_spawnable_host_render_description(LiberaSpawnableHostHandle{}, 0, 0, 0, &description, message, sizeof(message)) != LIBERA_OK &&
        !description);
}

auto corpus(const std::filesystem::path& directory) -> int
{
    if (!std::filesystem::is_directory(directory))
    {
        std::printf("fixture directory %s not found: skipped\n", directory.string().c_str());
        return 77;
    }
    auto scopes = 0, programs = 0, projects = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".lfxp") continue;
        auto file = std::ifstream(entry.path(), std::ios::binary);
        const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
        auto package = LiberaPackageInfo{};
        package.structSize = sizeof(package);
        if (libera_package_read_info(bytes.data(), bytes.size(), &package) != LIBERA_OK) continue;
        auto host = LiberaSpawnableHostHandle{};
        if (libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4 * 1024 * 1024, 128, 10000, &host) != LIBERA_OK) continue;
        // #394: the plan of the bytes, as an engine's asset holds it.
        auto plan = LiberaEffectPlanHandle{};
        require(libera_effect_plan_hold(bytes.data(), bytes.size(), &plan) == LIBERA_OK && plan);
        auto templates = std::uint64_t{};
        require(libera_spawnable_host_template_count(host, &templates) == LIBERA_OK);
        for (auto index = std::uint64_t{}; index <= templates; ++index)
        {
            std::uint8_t container[16]{};
            if (index < templates) require(libera_spawnable_host_template_id(host, index, container) == LIBERA_OK);
            // index == templates: the root scope.
            const auto copy = [&](uint32_t kind) {
                auto size = std::uint64_t{};
                const auto get = [&](uint8_t* destination, uint64_t capacity) {
                    return index == templates ? libera_spawnable_host_copy_root_payload(host, kind, destination, capacity, &size)
                        : libera_spawnable_host_copy_template_payload(host, container, kind, destination, capacity, &size);
                };
                auto block = std::vector<std::uint8_t>{};
                if (get(nullptr, 0) == LIBERA_INVALID_ARGUMENT || size == 0) return block;
                block.resize(static_cast<std::size_t>(size));
                require(get(block.data(), size) == LIBERA_OK);
                return block;
            };
            const auto gpu = copy(LIBERA_SPAWNABLE_GPU);
            const auto render = copy(LIBERA_SPAWNABLE_RENDER_CONFIGURATION);
            const auto scope = index == templates ? 0u : 1u + static_cast<std::uint32_t>(index);
            planned(host, scope, render);
            if (gpu.empty()) continue; // no GPU work
            auto handle = LiberaGpuPayloadHandle{};
            char message[512];
            // #329: the sample project's packages, beside the interpreter that was written with its pack.
            const auto sample = entry.path().parent_path().filename() == "node-pack-sample";
            if (sample) setProjectOperators(entry.path().parent_path() / "godot" / "libera-interpreter.lfxshaders");
            const auto result = libera_gpu_payload_read(gpu.data(), gpu.size(),
                render.data(), render.size(), 0, &handle, message, sizeof(message));
            if (sample) setProjectOperators({});
            // #326: a package with a project's shader function is refused without the project's interpreter, and read with it (#327).
            const auto name = entry.path().filename().string();
            if (entry.path().parent_path().filename() == "project-shader" && (name == "own.lfxp" || name == "broken.lfxp"))
            {
                require(result == LIBERA_UNSUPPORTED_BINARY && !handle);
                require(std::strstr(message, "GPU node pack 'studio.nodes.fx' 1.0.0 is not in this game's shaders. Run LiberaFxConverter "
                    "shaders --project with the pack switched on."));
                const auto list = [&](const char* version) { return directory / "project-shader" / version / "libera-interpreter.lfxshaders"; };
                const auto again = [&](const char* version, const char* running, const char* notice) {
                    setProjectOperators(list(version));
                    require(libera_gpu_payload_read(gpu.data(), gpu.size(),
                        render.data(), render.size(), 0, &handle, message, sizeof(message)) == LIBERA_OK);
                    walk(handle);
                    nodePack(handle, running, notice);
                    libera_gpu_payload_destroy(handle);
                    setProjectOperators({});
                };
                if (name == "own.lfxp")
                {
                    again("good", "1.0.0", "");
                    again("changed", "1.3.0", "GPU node pack 'studio.nodes.fx': this game's shaders have 1.3.0, 'Sparks' was exported "
                        "with 1.0.0. It plays with the functions of 1.3.0.");
                }
                ++projects;
                continue;
            }
            if (result != LIBERA_OK)
            {
                std::fprintf(stderr, "%s: %s\n", entry.path().string().c_str(), message);
                std::abort();
            }
            const auto read = walk(handle);
            libera_gpu_payload_destroy(handle);
            for (auto time = 0; time < (sample ? 0 : 2); ++time) // #394: the same from the host, read once for all plays
            {
                require(libera_spawnable_host_gpu_payload(host, scope, 0, &handle, message, sizeof(message)) == LIBERA_OK && handle);
                require(walk(handle) == read);
                libera_gpu_payload_destroy(handle);
            }
            programs += static_cast<int>(read);
            ++scopes;
        }
        // A description outlives its host and its plan.
        auto description = LiberaRenderDescriptionHandle{};
        char message[512];
        const auto kept = libera_spawnable_host_render_description(host, 0, 1, 0, &description, message, sizeof(message)) == LIBERA_OK;
        require(libera_spawnable_host_release(host) == LIBERA_OK);
        libera_effect_plan_release(plan);
        if (!kept) continue;
        auto info = LiberaRenderDescriptionInfo{};
        info.structSize = sizeof(info);
        require(libera_render_description_info(description, &info) == LIBERA_OK);
        libera_render_description_destroy(description);
    }
    std::printf("C ABI: %d GPU scopes, %d programs read\n", scopes, programs);
    require(scopes > 0 && programs > 0);
    require(projects == (std::filesystem::exists(directory / "project-shader") ? 2 : 0));
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    crafted();
    program();
    projectOperators();
    planArguments();
    return argc >= 2 ? corpus(argv[1]) : 0;
}
