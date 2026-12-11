#pragma once
// Internal to the C ABI: the object behind LiberaRenderDescriptionHandle (LbInteropDrawDescription.cpp), shared with
// the adapters built from it (LbInteropAdapters.cpp).
#include "liberafx/LbDrawDescription.h"
#include "liberafx/LbInteropDrawDescription.h"
#include "liberafx/host/LbProceduralCache.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace liberafx::interop_detail {

// A proceduralResources entry (proceduralVersion 1) of a render configuration.
struct ProceduralResourceDescription final {
    draw::Id nodeId{};
    procedural_adapter::Definition definition;
    std::array<std::optional<draw::Id>, 4> textures; // material slots: the Procedural Texture resource feeding each
    procedural_adapter::Identity identity;           // constant resources only (textures included); else empty
};

// Reads proceduralResources (none: out empty). InvalidBinary / UnsupportedBinary with message on bad data.
auto describeProcedural(const std::uint8_t* json, std::size_t byteCount,
    std::vector<ProceduralResourceDescription>& out, std::string& message) -> Result;

} // namespace liberafx::interop_detail

struct LiberaRenderDescription final {
    liberafx::draw::RenderDescription description;
    std::vector<liberafx::interop_detail::ProceduralResourceDescription> procedural;
};
