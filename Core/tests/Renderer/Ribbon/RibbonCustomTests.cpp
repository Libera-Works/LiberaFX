#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace liberafx;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

auto base64(const std::filesystem::path& path) -> std::string
{
    auto file = std::ifstream(path, std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    require(!bytes.empty(), "Missing fixture " + path.string());
    constexpr auto digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    auto text = std::string{};
    for (auto index = std::size_t{}; index < bytes.size(); index += 3) {
        const auto left = bytes.size() - index;
        const auto bits = bytes[index] << 16 | (left > 1 ? bytes[index + 1] << 8 : 0) | (left > 2 ? bytes[index + 2] : 0);
        text += digits[bits >> 18 & 63];
        text += digits[bits >> 12 & 63];
        text += left > 1 ? digits[bits >> 6 & 63] : '=';
        text += left > 2 ? digits[bits & 63] : '=';
    }
    return text;
}

// #494: the graph of a CPU particle's ribbon reads custom slots 2 (Normal's Y) and 5 (Size) of the particles the strip joins. Three
// particles along X with fixed up (0, 0, 1): slot 2 = 1 puts the sides on Z, slot 5 is the width.
void verifyRibbonCustom(const std::filesystem::path& folder)
{
    using namespace liberafx::ribbon_adapter;
    auto definition = Definition{};
    definition.source[15] = 9;
    definition.particles = true;
    definition.topology = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 300, 1, 1, 0, 2};
    definition.topology.curve = LIBERA_RIBBON_CURVE_LINEAR; // the values are mixed evenly, so the points have to be as well
    definition.options = {0, 0, 0, 0, 1, 0, 0, 0, 1};
    definition.inputs = {{"width", {}, {1, 0, 0, 0}, 1, 0, false}, {"tint", {}, {1, 1, 1, 1}, 4, 0, false}};
    const auto graph = base64(folder / "RibbonCustom.lfrg");
    // #517: a refusal gives its own reason, not the one of another.
    const auto refused = [&definition](const std::string& text, const char* part) {
        const char* reason = "";
        return !loadRenderGraph(text, definition, &reason) && std::string(reason).find(part) != std::string::npos;
    };
    for (const auto field : {0, -1}) {
        definition.field = field;
        definition.pointSet = field < 0;
        require(refused(graph, "reads custom attributes"), "A Field and a Point Set have no custom attributes.");
    }
    definition.pointSet = definition.particles = false;
    require(refused(graph, "reads custom attributes"), "A list of points has no custom attributes.");
    definition.particles = true;
    require(refused(base64(folder / "ModelOrientation.lfrg"), "needs position, size and color"), "A model's graph has other outputs.");
    require(refused("AAA", "base64") && refused("AAAA", "damaged"), "Neither text nor bytes of a Render Graph.");
    require(loadRenderGraph(graph, definition) && definition.graphSlots == std::vector<std::uint32_t>{2, 5},
        "The graph of a particle's ribbon names the slots it reads.");
    auto count = 3u;
    const auto readLive = ReadParticles{[&](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t, std::uint32_t& written) -> LiberaResult {
        for (written = 0; first + written < count; ++written) {
            output[written] = {};
            output[written].id = first + written + 1;
            output[written].position[0] = first + written;
            output[written].size[0] = 1;
        }
        return LIBERA_OK;
    }};
    auto width = 1.0f; // of particle 1; each further one is 2 wider
    const auto readValues = ReadParticleValues{[&](std::uint32_t first, float* output, std::uint32_t capacity, std::uint32_t& written) -> LiberaResult {
        const auto stride = definition.valueFloats(), at = definition.graphOffset();
        for (written = 0; written < capacity; ++written) {
            std::fill_n(output + written * stride, stride, 7.0f);
            output[written * stride + at] = 1;
            output[written * stride + at + 1] = width + 2.0f * static_cast<float>(first + written);
        }
        return LIBERA_OK;
    }};
    const auto check = [&](Geometry& geometry, double time, std::uint32_t vertices, const char* what) {
        auto scope = HistoryScope{};
        require(geometry.update(definition, scope, Read{}, time, cameraAt(0, 5, 5), readLive, readValues) == LIBERA_OK &&
            geometry.counts().vertices == vertices, what);
        for (auto index = 0u; index < vertices; ++index) {
            const auto& vertex = geometry.vertices()[index];
            require(std::abs(vertex.y) < 1e-6 && std::abs(std::abs(vertex.z) - (1 + 2 * vertex.x) / 2) < 1e-5, what);
        }
    };
    auto plain = Geometry(definition);
    auto scope = HistoryScope{};
    require(plain.update(definition, scope, Read{}, 0, cameraAt(0, 5, 5), readLive) == LIBERA_INVALID_ARGUMENT, "The values need a reader.");
    check(plain, 0, 10, "Each strip point has its particles' values, mixed between two; the strip stays the shared one.");
    definition.particleValues = true;
    auto valued = Geometry(definition);
    check(valued, 0, 16, "With a material that reads values, the graph reads its own behind them.");
    require(valued.materialRows().extraCount == 0 && valued.materialRows().values.size() == 5, "The material has its own values alone.");
    valued.setMaterialRows(false);
    check(valued, 0, 10, "Without material rows the graph still reads its values.");
    // A Trail's points keep the values of the moment they were laid.
    definition.particleValues = false;
    definition.topology = {LIBERA_RIBBON_TOPOLOGY_TRAIL, 8, 100, 0, 300, 1, 1, 0, 1};
    auto trail = Geometry(definition);
    auto place = 0.0f;
    const auto readOne = ReadParticles{[&](std::uint32_t, LiberaCpuParticleSnapshot* output, std::uint32_t, std::uint32_t& written) -> LiberaResult {
        output[0] = {};
        output[0].id = written = 1;
        output[0].position[0] = place;
        output[0].size[0] = 1;
        return LIBERA_OK;
    }};
    for (; place < 3; place += 1, width += 2)
        require(trail.update(definition, scope, Read{}, place, cameraAt(0, 5, 5), readOne, readValues) == LIBERA_OK, "The Trail runs.");
    require(trail.counts().vertices >= 6, "The Trail has its points.");
    for (auto index = 0u; index < trail.counts().vertices; ++index)
        require(std::abs(std::abs(trail.vertices()[index].z) - (1 + 2 * trail.vertices()[index].x) / 2) < 1e-5, "A Trail point keeps its values.");
}

// #494: the Width Direction (3, 0, 4) of a graph reaches both kinds of strips over its Normal (0, 1, 0): the edges lie half the
// width along (0.6, 0, 0.8) from each point.
void verifyWidthDirection(const std::filesystem::path& folder)
{
    using namespace liberafx::ribbon_adapter;
    auto definition = Definition{};
    definition.source[15] = 9;
    definition.particles = true;
    definition.topology = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 300, 1, 1, 0, 1};
    definition.options = {0, 0, 0, 0, 1, 0, 0, 0, 1};
    definition.inputs = {{"width", {}, {1, 0, 0, 0}, 1, 0, false}, {"tint", {}, {1, 1, 1, 1}, 4, 0, false}};
    require(loadRenderGraph(base64(folder / "RibbonWidthDirection.lfrg"), definition), "The slanted graph loads.");
    auto geometry = Geometry(definition);
    auto scope = HistoryScope{};
    const auto readLive = ReadParticles{[](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t, std::uint32_t& written) -> LiberaResult {
        for (written = 0; first + written < 3; ++written) {
            output[written] = {};
            output[written].id = first + written + 1;
            output[written].position[0] = first + written;
            output[written].size[0] = 2;
        }
        return LIBERA_OK;
    }};
    const auto slanted = [](const LiberaSpriteVertex* vertices, std::uint32_t count) {
        for (auto index = 0u; index < count; ++index) {
            const auto side = index % 2 ? 1.0 : -1.0;
            require(std::abs(vertices[index].x - (index / 2 + 0.6 * side)) < 1e-5 && std::abs(vertices[index].y) < 1e-6 &&
                std::abs(vertices[index].z - 0.8 * side) < 1e-5, "Both edges lie along the Width Direction.");
        }
    };
    require(geometry.update(definition, scope, Read{}, 0, cameraAt(0, 5, 5), readLive) == LIBERA_OK && geometry.counts().vertices == 6,
        "The slanted ribbon is drawn.");
    slanted(geometry.vertices().data(), 6);
    auto view = Geometry::Mesh{};
    require(geometry.buildView(cameraAt(3, 1, -5), view) == LIBERA_OK && view.counts.vertices == 6, "Another view draws it.");
    slanted(view.vertices.data(), 6);
}
}

auto main(int argc, char** argv) -> int
{
    if (argc < 2 || !*argv[1]) {
        std::cout << "Render Graph fixtures not provided; skipped.\n";
        return 77;
    }
    try {
        verifyRibbonCustom(argv[1]);
        verifyWidthDirection(argv[1]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Custom attributes in a ribbon's Render Graph passed.\n";
    return 0;
}
