// The camera of a draw that is made once for every camera, as Core's RendererFrame takes it: lights and a project's renderer.
#pragma once
#include "LiberaFxGodotCameraProjection.h"
#include "LiberaFxGodotDrawOrder.h"
#include "LiberaFxGodotLodViews.h"
#include "LiberaFxGodotRenderViews.h"
#include "liberafx/engine/Renderer/LbRendererFrame.h"
#include <godot_cpp/classes/node3d.hpp>

namespace liberafx::godot_adapter::render_views {

struct HostView final {
    std::array<double, 16> matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::array<double, 4> projection = defaultHostProjection();

    // What it gives points into this object. Without a camera when the draw does not read it, or there is none.
    auto read(godot::Node3D& node, const draw_order::Key& sort, std::uint32_t viewDependent, std::uint64_t key) -> draw::RendererFrameView
    {
        auto seen = draw::RendererFrameView{};
        auto* camera = cameraFor(sort.view, &node, effectCamera(&node));
        if (!camera || viewDependent == 0) return seen;
        lod_views::warnDecalCameras(node, viewDependent, key, sort.viewLayer); // #285: one camera, as a decal
        const auto global = camera->get_global_transform();
        const godot::Vector3 columns[] = {global.basis.get_column(0).normalized(), global.basis.get_column(1).normalized(),
            -global.basis.get_column(2).normalized(), global.origin};
        for (auto column = 0; column < 4; ++column)
            for (auto row = 0; row < 3; ++row) matrix[static_cast<std::size_t>(row * 4 + column)] = columns[column][row];
        hostProjection(camera, projection);
        seen.cameraToWorld = matrix.data();
        seen.projection = projection.data();
        return seen;
    }
};

} // namespace liberafx::godot_adapter::render_views
