#pragma once
// Internal to the C ABI: the object behind LiberaRenderDescriptionHandle (LbInteropDrawDescription.cpp), shared with
// the adapters built from it (LbInteropAdapters.cpp).
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/LiberaFX.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct LiberaRenderDescription final {
    std::shared_ptr<const liberafx::draw::RenderDescription> shared; // #394: perhaps the one of the effect's plan
    const liberafx::draw::RenderDescription& description;
    explicit LiberaRenderDescription(std::shared_ptr<const liberafx::draw::RenderDescription> value) : shared(std::move(value)), description(*shared) {}
};
