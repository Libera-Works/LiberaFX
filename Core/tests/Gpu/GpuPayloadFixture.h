#pragma once

// A scope of GPU work that is as small as one can be and still has a program, a renderer, a trail and a fluid: the JSON that the compiler
// makes, for the tests of the reader (GpuPayloadTests.cpp) and of the block it is read from (../Package/PackageBlockTests.cpp).
#include "liberafx/engine/Gpu/LbGpuInstructions.generated.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace liberafx_gpu_payload_fixture {
using namespace liberafx;
using namespace liberafx::gpu_payload;

inline const std::string program1 = "11111111-1111-1111-1111-111111111111";
inline const std::string fluid1 = "22222222-2222-2222-2222-222222222222";
inline const std::string row1 = "33333333-3333-3333-3333-333333333333";
inline const std::string spawnKernel = "44444444-4444-4444-4444-444444444444";
inline const std::string updateKernel = "update-kernel";

inline auto base64(const std::vector<std::uint8_t>& bytes) -> std::string
{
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
}

inline void put(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value)
{
    for (auto lane = 0u; lane < 4u; ++lane) bytes[at + lane] = static_cast<std::uint8_t>(value >> (lane * 8));
}

// An empty simulation kernel: the header only (no instructions). Update kernels without an age store set the
// default age flag.
inline auto kernel(const std::string& id, std::uint32_t stage) -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(64);
    std::memcpy(bytes.data(), "LGPK", 4);
    put(bytes, 4, 1);
    put(bytes, 8, 32);
    put(bytes, 16, 1);
    put(bytes, 20, stage);
    put(bytes, 24, gpu::kLbGpuBuiltInPacketHash);
    const auto key = kernelKey(id);
    std::memcpy(bytes.data() + 32, key.data(), key.size());
    put(bytes, 48, stage == 1 ? 1u : 0u);
    put(bytes, 52, gpu::gpuParticleLayout(0));
    return bytes;
}

// A simulation kernel with one instruction: Scene Depth at a constant place, from a texture slot (0 is the only one).
inline auto sceneDepthKernel(const std::string& id, std::uint32_t stage, std::uint32_t slot = 0) -> std::vector<std::uint8_t>
{
    auto bytes = kernel(id, stage);
    bytes.resize(64 + 32 + 16);
    put(bytes, 12, 1);
    put(bytes, 28, 4);
    put(bytes, 64, static_cast<std::uint32_t>(gpu::LbGpuInstruction::SceneDepth)); // a Float: how far the surface is
    put(bytes, 64 + 8, 0x80000000u | 5u << 24);
    for (const auto at : {12u, 16u}) put(bytes, 64 + at, 0xffffffffu);
    put(bytes, 64 + 20, 0x80000000u | 6u << 24);
    put(bytes, 64 + 24, slot);
    put(bytes, 64 + 28, 2);
    put(bytes, 96, 0x3f800000u); // the thickness, and x of the place
    return bytes;
}

// A Render-stage packet (#225 format) that stores one value into the first floats of the output row: a uniform read, or the
// sum of two pool constants (one Float word, 0). layout: of the particles; 0 for a ribbon.
inline auto renderPacket(std::uint32_t uniform = 0, std::uint32_t floats = 16, std::uint32_t layout = gpu::gpuParticleLayout(0)) -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(64 + (1 + floats) * 32 + 16);
    std::memcpy(bytes.data(), "LGPK", 4);
    put(bytes, 4, 1);
    put(bytes, 8, 32);
    put(bytes, 12, 1 + floats);
    put(bytes, 16, 1);
    put(bytes, 20, 2);
    put(bytes, 24, gpu::kLbGpuBuiltInPacketHash);
    put(bytes, 28, 1);
    put(bytes, 52, layout);
    constexpr auto constantZero = 0x80000000u; // pool word 0, Float
    put(bytes, 64 + 0, uniform != 0 ? 2u : 3u);
    put(bytes, 64 + 4, 0);
    put(bytes, 64 + 8, uniform != 0 ? 0xffffffffu : constantZero);
    put(bytes, 64 + 12, uniform != 0 ? 0xffffffffu : constantZero);
    for (const auto at : {16u, 20u}) put(bytes, 64 + at, 0xffffffffu);
    put(bytes, 64 + 24, uniform);
    for (auto lane = 0u; lane < floats; ++lane)
    {
        const auto store = 96 + lane * 32;
        put(bytes, store + 0, 18);
        put(bytes, store + 4, 0xffffffffu);
        put(bytes, store + 8, 0); // register word 0, Float
        for (const auto at : {12u, 16u, 20u}) put(bytes, store + at, 0xffffffffu);
        put(bytes, store + 24, lane);
    }
    return bytes;
}

inline auto replace(std::string text, const std::string& from, const std::string& to) -> std::string
{
    const auto at = text.find(from);
    if (at == std::string::npos)
    {
        std::fprintf(stderr, "missing in fixture: %s\n", from.c_str());
        std::abort();
    }
    return text.replace(at, from.size(), to);
}

inline const std::string spriteOutputs = R"([{"id":"position","offset":0,"width":3},{"id":"right","offset":3,"width":3},)"
    R"({"id":"up","offset":6,"width":3},{"id":"size","offset":9,"width":2},{"id":"color","offset":11,"width":4},)"
    R"({"id":"custom","offset":15,"width":1}])";

// #294: the node packs and operator names beside every packet; the render packets use operators 2 or 3, and 18.
inline const std::string packs = R"("operatorPacks":[{"id":"libera.nodes.gpu","table":")" +
    operatorTableText(builtInOperatorTable()[0].table) + R"("}])";
inline const std::string noOperators = packs + R"(,"operators":[])";
inline const std::string sceneDepthOperators = packs + R"(,"operators":[{"op":)" +
    std::to_string(static_cast<std::uint32_t>(gpu::LbGpuInstruction::SceneDepth)) + R"(,"name":"libera.nodes.gpu/SceneDepth"}])";
inline const std::string renderOperators = packs +
    R"(,"operators":[{"op":2,"name":"libera.nodes.gpu/ReadUniform"},{"op":3,"name":"libera.nodes.gpu/Add"},{"op":18,"name":"libera.nodes.gpu/WriteAttribute"}])";

inline auto delivery() -> std::string
{
    const auto hash = std::string(64, '0'); // PackageBlockEncoder.h puts the program's own there
    auto kernels = R"([{"id":")" + spawnKernel + R"(","stage":"Spawn","threadsX":64,"dispatchGroupsX":2},)"
        R"({"id":")" + updateKernel + R"(","stage":"Update","threadsX":64,"dispatchGroupsX":2}])";
    auto flow = R"([{"id":"spawn","kind":"Spawn","kernelId":")" + spawnKernel + R"("},{"id":"update","kind":"Update","kernelId":")" +
        updateKernel + R"("},{"id":"render","kind":"RenderSprite","kernelId":null}])";
    auto metadata = R"({"version":1,"purpose":"SourceExport","runtimeExecuted":false,"particleStride":32,"programId":"p",)"
        R"("contentHash":")" + hash + R"(","capacity":100,"hasSpawnRate":true,"spawnRate":10,)"
        R"("dynamicSpawnRate":false,"unknownKey":[1,2],"kernels":)" + kernels + R"(,"flow":)" + flow + "}";
    auto renderer = R"({"flowId":"render","renderer":"builtin:sprite","material":"builtin:engine-material","materials":[{"slot":0,"path":"res://sprite.tres"}],"sizeScale":2,)"
        R"("frameBlend":true,"renderGraph":{"base64":")" + base64(renderPacket()) + R"(",)" + renderOperators + R"(,"stride":16,"outputs":)" + spriteOutputs +
        R"(},"target":{"kind":"framebuffer","group":1,"order":3},"bounds":{"mode":"fixed","center":[0,0,0],"extent":[1,2,3]}})";
    auto topology = R"([{"nodeId":")" + row1 + R"(","rule":"trail","trailPoints":8,"maxAge":1,"maxSegment":0,"tailWidth":0,)"
        R"("tailAlpha":1,"minDistance":0,"subdivisions":1,"center":[0,0,0],"width":0.1,"tint":[1,1,1,1],"cameraFacing":true,)"
        R"("crossRibbon":false,"up":[0,1,0],"uvMode":0,"uvParams":[0,0,0,0],"material":"builtin:engine-material","materials":[{"slot":0,"path":"res://ribbon.tres"}],)"
        R"("sizeScale":1,"radius":0,"maxNeighbors":0,"maxDistance":0,"metric":0,"falloff":0,"aggregate":0,"passes":0,)"
        R"("blendWeight":0,"includeSelf":false,"filterLength":0}])";
    return R"({"programSequence":1,"nodeId":")" + program1 + R"(","metadata":)" + metadata +
        R"(,"registerKernels":[{"id":")" + spawnKernel + R"(","stage":"Spawn",)" + noOperators + R"(,"base64":")" + base64(kernel(spawnKernel, 0)) +
        R"("},{"id":")" + updateKernel + R"(","stage":"Update",)" + noOperators + R"(,"base64":")" + base64(kernel(updateKernel, 1)) +
        R"("}],"rendererBindingsVersion":1,"rendererBindings":[)" + renderer +
        R"(],"topologyDraws":)" + topology + R"(,"fieldSource":{"tags":["Wind"],"cell":0.5,"slots":1024}})";
}

inline auto fluidSettings() -> std::string
{
    return R"({"version":1,"width":64,"height":64,"domainWidth":2,"domainHeight":2,"pressureIterations":20,)"
        R"("maximumStep":0.0166,"maximumSubsteps":4,"velocityDissipation":0.1,"densityDissipation":0.2,"sourceEnabled":true,"sourceSetsSpeed":true,)"
        R"("sourceX":0.5,"sourceY":0.2,"sourceRadius":0.1,"sourceDensity":10,"sourceVelocityX":0,"sourceVelocityY":2,)"
        R"("buoyancy":1,"colorR":1,"colorG":1,"colorB":1,"colorA":1,"model":"Combustion"})";
}

struct Scope final {
    std::string containers, programs, render;
};

inline auto scope() -> Scope
{
    auto out = Scope{};
    out.containers = R"([{"id":")" + program1 + R"("},{"id":")" + fluid1 + R"("}])";
    out.programs = R"({"version":1,"programs":[{"nodeId":")" + program1 + R"(","delivery":)" + delivery() +
        R"(}],"fluidPrograms":[{"nodeId":")" + fluid1 + R"(","settings":)" + fluidSettings() +
        R"(,"renderer":{"material":"builtin:fluid-fire","sizeScale":50},"automaticPlane":false}]})";
    out.render = R"({"type":"render_config","renderView":"Minimap","sortGroups":[{"globalOrder":0},{"globalOrder":-5}],)"
        R"("gpuDrawTransforms":[{"nodeId":")" + fluid1 + R"(","rowNodeIds":[")" + row1 + R"(",")" + row1 + R"(",")" + row1 +
        R"(",")" + row1 + R"("]}],"gpuBurstTriggers":[{"nodeId":")" + program1 + R"(","countNodeId":")" + row1 +
        R"(","valueNodeId":")" + row1 + R"("}]})";
    return out;
}

// A scope with this program alone.
inline auto programScope(const std::string& delivery) -> Scope
{
    return {R"([{"id":")" + program1 + R"("}])", R"({"version":1,"programs":[{"nodeId":")" + program1 + R"(","delivery":)" + delivery + "}]}",
        R"({"type":"render_config","sortGroups":[{"globalOrder":0},{"globalOrder":-5}]})"};
}

// A Metaball Renderer in the place of the sprite (#489). outputs: metaballOutputs, for shapes with metaballShapeOutputs behind them.
inline const std::string metaballOutputs = R"([{"id":"position","offset":0,"width":3},{"id":"radius","offset":3,"width":1},)"
    R"({"id":"weight","offset":4,"width":1},{"id":"color","offset":5,"width":4})";
inline const std::string metaballShapeOutputs = R"(,{"id":"shape","offset":9,"width":1},{"id":"size","offset":10,"width":3},{"id":"melt","offset":13,"width":1},)"
    R"({"id":"xAxis","offset":14,"width":3},{"id":"yAxis","offset":17,"width":3},{"id":"zAxis","offset":20,"width":3})";
inline auto metaballScope(const std::string& outputs, std::uint32_t stride) -> Scope
{
    auto out = scope();
    out.programs = replace(out.programs, R"("renderer":"builtin:sprite")", R"("renderer":"builtin:metaball","metaball":{"isoLevel":0.5,"voxelSize":0.1,"maxGridResolution":48})");
    out.programs = replace(out.programs, R"("frameBlend":true)", R"("frameBlend":false)");
    out.programs = replace(out.programs, R"("stride":16,"outputs":)" + spriteOutputs, R"("stride":)" + std::to_string(stride) + R"(,"outputs":)" + outputs + "]");
    out.programs = replace(out.programs, base64(renderPacket()), base64(renderPacket(0, stride)));
    return out;
}
// A Fluid 3D beside the other programs. settings and entry: more JSON in its settings and behind them.
inline auto fluid3DScope(const std::string& model, const std::string& settings, const std::string& entry) -> Scope
{
    auto out = scope();
    out.programs = replace(out.programs, R"("automaticPlane":false}])", std::string(R"("automaticPlane":false}],"fluid3DPrograms":[{"nodeId":")") + row1 + R"(","settings":{"version":1,"model":")" + model +
        R"(","width":16,"height":16,"depth":16,"domainWidth":1,"domainHeight":1,"domainDepth":1,"pressureIterations":10,"maximumStep":0.02,"maximumSubsteps":4,"velocityDissipation":0,)" +
        R"("densityDissipation":0,"buoyancy":0,"vorticity":0,"sourceEnabled":true,"sourceSetsSpeed":true,"sourceX":0.5,"sourceY":0.5,"sourceZ":0.5,"sourceRadius":0.1,"sourceAmount":1,)" +
        R"("sourceVelocityX":0,"sourceVelocityY":1,"sourceVelocityZ":0,"fuelBurnRate":1,"ignitionTemperature":0.5,"heatYield":1,"coolingRate":1,"sourceTemperature":1,"gravity":9.8,)" +
        R"("initialWaterLevel":0.3,"maximumWaterSpeed":4,"colorR":1,"colorG":1,"colorB":1,"colorA":1,"absorption":1,"marchSteps":32,"emission":1,"foam":1,"publishThreshold":0.1)" +
        settings + "}" + entry + "}]");
    out.containers = replace(out.containers, "}]", R"(},{"id":")" + row1 + R"("}])");
    return out;
}
} // namespace liberafx_gpu_payload_fixture
