// #103 Engine Mesh Point Sets (docs/design/point-sets-attributes.md): each mesh identity the host's Point
// Sets need resolves through the player's mesh bindings. Godot keeps mesh arrays readable, so the surfaces
// are read directly (triangles only) in mesh space; Core converts them with the Godot coordinate basis.
#include "LiberaFxGodotPlayer.h"

#include <algorithm>

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/classes/skin.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace liberafx::godot_adapter {
namespace {
// The MeshInstance3D showing `mesh` with a skeleton: under the player's parent first, then anywhere in the tree.
godot::MeshInstance3D* findSkinnedInstance(godot::Node* root, const godot::Ref<godot::Mesh>& mesh)
{
    if (!root) return nullptr;
    if (auto* instance = godot::Object::cast_to<godot::MeshInstance3D>(root);
        instance && instance->get_mesh() == mesh && !instance->get_skeleton_path().is_empty())
        return instance;
    for (auto i = 0; i < root->get_child_count(); ++i)
        if (auto* found = findSkinnedInstance(root->get_child(i), mesh)) return found;
    return nullptr;
}

// Bind i's matrix: mesh space to the posed skeleton, back in mesh space (row-major 3x4).
bool skinMatrices(godot::MeshInstance3D& instance, std::uint32_t boneCount, std::vector<float>& out)
{
    auto* skeleton = godot::Object::cast_to<godot::Skeleton3D>(instance.get_node_or_null(instance.get_skeleton_path()));
    if (!skeleton) return false;
    const auto skin = instance.get_skin();
    const auto toMesh = instance.get_global_transform().affine_inverse() * skeleton->get_global_transform();
    out.assign(std::size_t{boneCount} * 12, 0.0f);
    for (auto bind = 0u; bind < boneCount; ++bind) {
        auto bone = static_cast<std::int32_t>(bind);
        auto bindPose = godot::Transform3D{};
        if (skin.is_valid()) {
            if (static_cast<std::int32_t>(bind) >= skin->get_bind_count()) return false;
            bone = skin->get_bind_bone(bind);
            if (bone < 0) bone = skeleton->find_bone(skin->get_bind_name(bind));
            bindPose = skin->get_bind_pose(bind);
        } else if (bone < skeleton->get_bone_count()) {
            bindPose = skeleton->get_bone_global_rest(bone).affine_inverse();
        }
        if (bone < 0 || bone >= skeleton->get_bone_count()) return false;
        const auto m = toMesh * skeleton->get_bone_global_pose(bone) * bindPose;
        for (auto row = 0; row < 3; ++row) {
            for (auto column = 0; column < 3; ++column) out[bind * 12 + row * 4 + column] = static_cast<float>(m.basis.rows[row][column]);
            out[bind * 12 + row * 4 + 3] = static_cast<float>(m.origin[row]);
        }
    }
    return true;
}
}

Result LiberaFxEffect::publishPointSetPoses(SpawnableHost& host) const
{
    auto matrices = std::vector<float>{};
    auto morphWeights = std::vector<float>{};
    for (const auto& skin : pointSetSkins_) {
        auto* instance = godot::Object::cast_to<godot::MeshInstance3D>(godot::ObjectDB::get_instance(skin.instance));
        if (instance && instance->is_inside_tree() && skin.morphCount > 0) {
            // Blend shape values, in the mesh's blend shape order.
            morphWeights.assign(skin.morphCount, 0.0f);
            for (auto shape = 0u; shape < skin.morphCount; ++shape)
                morphWeights[shape] = instance->get_blend_shape_value(static_cast<int32_t>(shape));
            if (const auto result = host.setPointSetMeshMorphWeights(skin.identity.c_str(), morphWeights.data(), skin.morphCount); result != Result::Ok)
                return result;
        }
        if (!instance || !instance->is_inside_tree() || !skinMatrices(*instance, skin.boneCount, matrices)) continue; // keep the last pose
        if (const auto result = host.setPointSetMeshPose(skin.identity.c_str(), matrices.data(), skin.boneCount); result != Result::Ok)
            return result;
    }
    if (const auto result = publishPointSetCurves(host); result != Result::Ok) return result;
    return publishBoneSlots(host);
}

Result LiberaFxEffect::supplyPointSetMeshes(SpawnableHost& host) const
{
    pointSetSkins_.clear();
    // A new host has no splines or points: send them all at the first advance.
    sentSplineKnots_.clear();
    for (auto& [slot, points] : pointSetPoints_) points.dirty = true;
    boneSlotStates_.clear(); // #165
    packageBoneSlots_.clear();
    packageBoneSlotsRead_ = false;
    boneSlotEntriesRead_ = false;
    const auto skinnedIdentities = host.pointSetSkinnedMeshIdentities();
    for (const auto& identity : host.pointSetMeshIdentities()) {
        const auto skinned = std::find(skinnedIdentities.begin(), skinnedIdentities.end(), identity) != skinnedIdentities.end();
        const auto found = meshBindings_.find(identity);
        if (found == meshBindings_.end() || !found->second.is_valid()) {
            godot::UtilityFunctions::push_error(godot::String("Libera: Engine Mesh '") + godot::String::utf8(identity.c_str()) +
                                                "' needs set_mesh_binding before play.");
            return Result::NodeNotFound;
        }
        const auto& mesh = found->second;
        auto vertices = std::vector<LiberaProceduralModelVertex>{};
        auto indices = std::vector<std::uint32_t>{};
        auto bones = std::vector<std::uint16_t>{};
        auto weights = std::vector<float>{};
        // Blend shapes (morphs, skinned meshes): per shape, 6 floats a vertex (position delta, normal delta).
        const godot::Ref<godot::ArrayMesh> blendMesh = mesh;
        const auto morphCount = skinned && blendMesh.is_valid() ? std::min<std::uint32_t>(static_cast<std::uint32_t>(blendMesh->get_blend_shape_count()), 256u) /* Core's morph limit */ : 0u;
        auto morphs = std::vector<std::vector<float>>(morphCount);
        // Sections (#101): each triangle surface, named by the surface name (the imported material's) or its material.
        auto sectionFirst = std::vector<std::uint32_t>{};
        auto sectionNames = std::string{};
        for (auto surface = 0; surface < mesh->get_surface_count(); ++surface) {
            const godot::Ref<godot::ArrayMesh> arrayMesh = mesh;
            if (arrayMesh.is_valid() && arrayMesh->surface_get_primitive_type(surface) != godot::Mesh::PRIMITIVE_TRIANGLES) continue;
            const auto arrays = mesh->surface_get_arrays(surface);
            const godot::PackedVector3Array positions = arrays[godot::Mesh::ARRAY_VERTEX];
            const godot::PackedVector3Array normals = arrays[godot::Mesh::ARRAY_NORMAL];
            const godot::PackedFloat32Array tangents = arrays[godot::Mesh::ARRAY_TANGENT];
            const godot::PackedVector2Array uv0 = arrays[godot::Mesh::ARRAY_TEX_UV];
            const godot::PackedVector2Array uv1 = arrays[godot::Mesh::ARRAY_TEX_UV2];
            const godot::PackedColorArray colors = arrays[godot::Mesh::ARRAY_COLOR];
            const godot::PackedInt32Array surfaceIndices = arrays[godot::Mesh::ARRAY_INDEX];
            const godot::PackedInt32Array surfaceBones = arrays[godot::Mesh::ARRAY_BONES];
            const godot::PackedFloat32Array surfaceWeights = arrays[godot::Mesh::ARRAY_WEIGHTS];
            const auto first = static_cast<std::uint32_t>(vertices.size());
            const auto count = positions.size();
            sectionFirst.push_back(static_cast<std::uint32_t>(indices.size() / 3));
            auto sectionName = arrayMesh.is_valid() ? arrayMesh->surface_get_name(surface) : godot::String{};
            if (const auto material = mesh->surface_get_material(surface); sectionName.is_empty() && material.is_valid())
                sectionName = material->get_name();
            sectionNames += sectionName.utf8().get_data();
            sectionNames.push_back('\0');
            if (morphCount > 0) {
                // Blend shape arrays hold absolute positions and normals in either mode: delta = shape - base.
                const auto shapes = arrayMesh->surface_get_blend_shape_arrays(surface);
                for (auto shape = 0u; shape < morphCount; ++shape) {
                    auto shapePositions = godot::PackedVector3Array{};
                    auto shapeNormals = godot::PackedVector3Array{};
                    if (static_cast<int64_t>(shape) < shapes.size()) {
                        const godot::Array shapeArrays = shapes[shape];
                        if (shapeArrays.size() > godot::Mesh::ARRAY_VERTEX) shapePositions = shapeArrays[godot::Mesh::ARRAY_VERTEX];
                        if (shapeArrays.size() > godot::Mesh::ARRAY_NORMAL) shapeNormals = shapeArrays[godot::Mesh::ARRAY_NORMAL];
                    }
                    for (auto i = int64_t{0}; i < count; ++i) {
                        const auto p = shapePositions.size() == count ? shapePositions[i] - positions[i] : godot::Vector3{};
                        const auto n = shapeNormals.size() == count && normals.size() == count ? shapeNormals[i] - normals[i] : godot::Vector3{};
                        morphs[shape].insert(morphs[shape].end(), {p.x, p.y, p.z, n.x, n.y, n.z});
                    }
                }
            }
            for (auto i = int64_t{0}; i < count; ++i) {
                auto vertex = LiberaProceduralModelVertex{};
                const auto p = positions[i];
                vertex.position[0] = p.x; vertex.position[1] = p.y; vertex.position[2] = p.z;
                const auto n = normals.size() == count ? normals[i] : godot::Vector3(0, 1, 0);
                vertex.normal[0] = n.x; vertex.normal[1] = n.y; vertex.normal[2] = n.z;
                if (tangents.size() == count * 4) {
                    for (auto lane = 0; lane < 4; ++lane) vertex.tangent[lane] = tangents[i * 4 + lane];
                } else {
                    vertex.tangent[0] = 1; vertex.tangent[3] = 1;
                }
                if (uv0.size() == count) { vertex.uv[0] = uv0[i].x; vertex.uv[1] = uv0[i].y; }
                if (uv1.size() == count) { vertex.uv2[0] = uv1[i].x; vertex.uv2[1] = uv1[i].y; }
                const auto c = colors.size() == count ? colors[i] : godot::Color(1, 1, 1, 1);
                vertex.color[0] = c.r; vertex.color[1] = c.g; vertex.color[2] = c.b; vertex.color[3] = c.a;
                vertices.push_back(vertex);
                if (skinned) {
                    // 4 or 8 influences a vertex; the first four are the strongest.
                    const auto per = count > 0 ? surfaceBones.size() / count : 0;
                    for (auto lane = 0; lane < 4; ++lane) {
                        const auto ok = per >= 4 && surfaceWeights.size() == surfaceBones.size();
                        bones.push_back(ok ? static_cast<std::uint16_t>(surfaceBones[i * per + lane]) : 0);
                        weights.push_back(ok ? surfaceWeights[i * per + lane] : 0.0f);
                    }
                }
            }
            if (surfaceIndices.size() > 0) {
                for (auto i = int64_t{0}; i < surfaceIndices.size(); ++i) {
                    if (surfaceIndices[i] < 0 || surfaceIndices[i] >= count) return Result::InvalidArgument;
                    indices.push_back(first + static_cast<std::uint32_t>(surfaceIndices[i]));
                }
            } else {
                for (auto i = int64_t{0}; i + 2 < count; i += 3)
                    for (auto k = 0; k < 3; ++k) indices.push_back(first + static_cast<std::uint32_t>(i + k));
            }
        }
        if (indices.empty()) {
            godot::UtilityFunctions::push_error(godot::String("Libera: Engine Mesh '") + godot::String::utf8(identity.c_str()) +
                                                "' has no triangles.");
            return Result::InvalidArgument;
        }
        auto result = host.setPointSetMesh(identity.c_str(), vertices.data(), static_cast<std::uint32_t>(vertices.size()),
                                           indices.data(), static_cast<std::uint32_t>(indices.size()));
        if (result != Result::Ok) return result;
        result = host.setPointSetMeshSections(identity.c_str(), sectionFirst.data(), static_cast<std::uint32_t>(sectionFirst.size()),
                                              sectionNames.data(), static_cast<std::uint32_t>(sectionNames.size()));
        if (result != Result::Ok) return result;
        if (!skinned) continue;
        if (morphCount > 0) {
            auto flat = std::vector<float>{};
            for (const auto& shape : morphs) flat.insert(flat.end(), shape.begin(), shape.end());
            result = host.setPointSetMeshMorphs(identity.c_str(), flat.data(), static_cast<std::uint32_t>(vertices.size()), morphCount);
            if (result != Result::Ok) return result;
        }
        auto* tree = get_tree();
        auto* instance = findSkinnedInstance(get_parent(), mesh);
        if (!instance && tree) instance = findSkinnedInstance(tree->get_root(), mesh);
        auto* skeleton = instance ? godot::Object::cast_to<godot::Skeleton3D>(instance->get_node_or_null(instance->get_skeleton_path())) : nullptr;
        if (!skeleton) {
            godot::UtilityFunctions::push_error(godot::String("Libera: Skeletal Mesh '") + godot::String::utf8(identity.c_str()) +
                                                "' needs a MeshInstance3D with that mesh and a Skeleton3D.");
            return Result::NodeNotFound;
        }
        const auto skin = instance->get_skin();
        const auto boneCount = static_cast<std::uint32_t>(skin.is_valid() ? skin->get_bind_count() : skeleton->get_bone_count());
        // Bone names in bind order (bone groups in Point Set Weight): the bind's name, else its skeleton bone's.
        auto names = std::string{};
        for (auto bind = 0u; bind < boneCount; ++bind) {
            auto boneName = godot::String{};
            if (skin.is_valid()) {
                boneName = godot::String(skin->get_bind_name(static_cast<int32_t>(bind)));
                const auto bone = skin->get_bind_bone(static_cast<int32_t>(bind));
                if (boneName.is_empty() && bone >= 0 && bone < skeleton->get_bone_count()) boneName = skeleton->get_bone_name(bone);
            } else boneName = skeleton->get_bone_name(static_cast<int32_t>(bind));
            names += boneName.utf8().get_data();
            names.push_back('\0');
        }
        result = host.setPointSetMeshSkin(identity.c_str(), bones.data(), weights.data(), static_cast<std::uint32_t>(vertices.size()), boneCount,
                                          names.data(), static_cast<std::uint32_t>(names.size()));
        if (result != Result::Ok) return result;
        pointSetSkins_.push_back(PointSetSkin{identity, godot::ObjectID(instance->get_instance_id()), boneCount, morphCount});
    }
    return supplyPointSetTextures(host);
}

// #102 Point Texture (docs/design/morph-colors.md): each Engine Texture the Point Attributes read resolves through the
// player's texture bindings and is sent once as RGBA8 (decompressed, at most 2048 a side), rows top first as Godot's
// UVs, and always sRGB (Godot colour textures are sRGB).
Result LiberaFxEffect::supplyPointSetTextures(SpawnableHost& host) const
{
    for (const auto& identity : host.pointSetTextureIdentities()) {
        const auto found = textureBindings_.find(identity);
        auto image = found != textureBindings_.end() && found->second.is_valid() ? found->second->get_image() : godot::Ref<godot::Image>{};
        if (image.is_null() || image->is_empty()) {
            godot::UtilityFunctions::push_error(godot::String("Libera: Engine Texture '") + godot::String::utf8(identity.c_str()) +
                                                "' (Point Texture) needs set_texture_binding to a readable Texture2D before play.");
            return Result::NodeNotFound;
        }
        image = image->duplicate();
        if (image->is_compressed() && image->decompress() != godot::OK) return Result::InvalidArgument;
        if (image->has_mipmaps()) image->clear_mipmaps();
        const auto largest = std::max(image->get_width(), image->get_height());
        if (largest > 2048)
            image->resize(std::max(1, image->get_width() * 2048 / largest), std::max(1, image->get_height() * 2048 / largest), godot::Image::INTERPOLATE_BILINEAR);
        image->convert(godot::Image::FORMAT_RGBA8);
        const auto pixels = image->get_data();
        if (const auto result = host.setPointSetTexture(identity.c_str(), static_cast<std::uint32_t>(image->get_width()),
                static_cast<std::uint32_t>(image->get_height()), pixels.ptr(), true);
            result != Result::Ok)
            return result;
    }
    return Result::Ok;
}

} // namespace liberafx::godot_adapter
