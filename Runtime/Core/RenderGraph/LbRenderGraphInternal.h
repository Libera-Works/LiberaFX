#pragma once

#include "liberafx/LbRenderGraph.h"
#include <array>
#include <vector>

namespace liberafx {
struct RenderGraphInput final {
    std::array<std::uint8_t, 16> node{};
    RenderGraphInputSource source = RenderGraphInputSource::Particle;
    std::uint8_t width = 0;
    std::uint32_t index = 0;
};

struct RenderGraphOutputBinding final {
    std::array<std::uint8_t, 16> node{};
    RenderGraphOutput output{};
};

struct RenderGraphProgram::Impl final {
    std::vector<std::uint8_t> bytes;
    std::vector<CustomNodeBinding> bindings;
    Program program{};
    std::vector<RenderGraphInput> inputs;
    std::vector<RenderGraphOutputBinding> outputs;
    std::uint32_t stride = 0;
    std::uint32_t customSlots = 0;
    std::uint32_t particleMask = 0;
    bool view = false;
};

namespace render_graph_detail {
constexpr std::uint32_t magic = 0x4752464c; // "LFRG"
constexpr std::uint16_t version = 1;
constexpr std::size_t maximumBytes = 1024 * 1024;
constexpr std::size_t maximumInputs = 256;
constexpr std::size_t maximumOutputs = 16;
constexpr std::size_t attributeCount = 13;
constexpr std::uint8_t attributeWidths[attributeCount]{3, 3, 3, 4, 2, 1, 1, 1, 1, 1, 1, 4, 3};
}
}
