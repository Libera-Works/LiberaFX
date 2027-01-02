#pragma once

#include "liberafx/engine/Renderer/LbRenderGraph.h"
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
    std::vector<std::uint32_t> customReads; // ascending, each once
    std::uint32_t particleMask = 0;
    bool view = false;
    bool time = false; // a Time node
};

namespace render_graph_detail {
constexpr std::uint32_t kLbMagic = 0x4752464c; // "LFRG"
constexpr std::uint16_t kLbVersion = 1;
constexpr std::size_t kLbMaximumBytes = 1024 * 1024;
constexpr std::size_t kLbMaximumInputs = 256;
constexpr std::size_t kLbOutputBytes = 26; // the least an output has in the program
constexpr std::size_t kLbAttributeCount = 13;
constexpr std::uint8_t kLbAttributeWidths[kLbAttributeCount]{3, 3, 3, 4, 2, 1, 1, 1, 1, 1, 1, 4, 3};

// #487: the attributes that all particles of a group have in common (RenderParticleGroups).
constexpr auto sharedByGroup(RenderParticleAttribute attribute) noexcept -> bool
{
    switch (attribute) {
    case RenderParticleAttribute::Age:
    case RenderParticleAttribute::Life:
    case RenderParticleAttribute::NormalizedAge:
    case RenderParticleAttribute::Id:
    case RenderParticleAttribute::Seed:
    case RenderParticleAttribute::Tangent:
        return false;
    default:
        return true;
    }
}
}
}
