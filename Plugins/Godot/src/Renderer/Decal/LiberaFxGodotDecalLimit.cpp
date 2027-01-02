// The count of the decals on one mesh (LiberaFxGodotDecalLimit.h).
#include "LiberaFxGodotDecalLimit.h"
#include "LiberaFxGodotGraphics.h"
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotWorld.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <godot_cpp/classes/decal.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/object.hpp>

#include <unordered_map>

namespace liberafx::godot_adapter::decal_limit {
namespace {

constexpr auto kLbMost = 8u; // of Godot
constexpr auto kLbFrames = std::uint64_t{60};

// A mesh of the game, not one that an effect draws.
auto meshOf(std::int64_t id) -> godot::GeometryInstance3D*
{
    auto* mesh = godot::Object::cast_to<godot::GeometryInstance3D>(godot::ObjectDB::get_instance(static_cast<std::uint64_t>(id)));
    if (!mesh || !mesh->is_visible_in_tree()) return nullptr;
    for (auto* parent = mesh->get_parent(); parent; parent = parent->get_parent())
        if (godot::Object::cast_to<LiberaFxEffect>(parent)) return nullptr;
    return mesh;
}

// The Decal nodes of the scene on it.
auto ofScene(godot::RenderingServer& server, const godot::GeometryInstance3D& mesh, const godot::RID& scenario) -> std::uint32_t
{
    auto count = 0u;
    const auto touching = server.instances_cull_aabb(mesh.get_global_transform().xform(mesh.get_aabb()), scenario);
    for (auto index = std::int64_t{}; index < touching.size(); ++index)
    {
        const auto* decal = godot::Object::cast_to<godot::Decal>(godot::ObjectDB::get_instance(static_cast<std::uint64_t>(touching[index])));
        if (decal && decal->is_visible_in_tree()) ++count;
    }
    return count;
}

} // namespace

auto isTurn(std::uint64_t& counted) -> bool
{
    static const auto limited = rendererId() != "forwardPlus";
    if (!limited) return false;
    const auto frame = static_cast<std::uint64_t>(godot::Engine::get_singleton()->get_process_frames());
    if (frame == 0 || frame % kLbFrames != 0 || counted == frame) return false;
    counted = frame;
    return true;
}

void count(SpawnableHost& host, const godot::Node3D& node, const godot::Transform3D* boxes, std::size_t boxCount)
{
    static auto frame = std::uint64_t{};
    static auto onMesh = std::unordered_map<std::int64_t, std::uint32_t>{}; // by the id of its node, in this frame
    const auto now = static_cast<std::uint64_t>(godot::Engine::get_singleton()->get_process_frames());
    if (frame != now) onMesh.clear();
    frame = now;
    auto* server = godot::RenderingServer::get_singleton();
    const auto world = worldOf(node);
    if (!server || world.is_null()) return;
    const auto scenario = world->get_scenario();
    for (auto at = std::size_t{}; at < boxCount; ++at)
    {
        const auto touched = server->instances_cull_aabb(boxes[at].xform(godot::AABB(godot::Vector3(-.5, -.5, -.5), godot::Vector3(1, 1, 1))), scenario);
        for (auto index = std::int64_t{}; index < touched.size(); ++index)
        {
            auto known = onMesh.find(touched[index]);
            if (known == onMesh.end())
            {
                const auto* mesh = meshOf(touched[index]);
                if (!mesh) continue;
                known = onMesh.emplace(touched[index], ofScene(*server, *mesh, scenario)).first;
            }
            if (++known->second <= kLbMost) continue;
            if (const auto* mesh = meshOf(touched[index])) host.decalsLeftOut(godot::String(mesh->get_name()).utf8().get_data(), kLbMost);
        }
    }
}

} // namespace liberafx::godot_adapter::decal_limit
