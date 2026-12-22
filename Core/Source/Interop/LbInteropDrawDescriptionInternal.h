#pragma once
// Internal to the C ABI: the object behind LiberaRenderDescriptionHandle (LbInteropDrawDescription.cpp), shared with
// the adapters built from it (LbInteropAdapters.cpp).
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/LiberaFX.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

struct LiberaRenderDescription final {
    liberafx::draw::RenderDescription description;
};
