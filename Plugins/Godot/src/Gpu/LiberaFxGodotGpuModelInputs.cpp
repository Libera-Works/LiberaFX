// A GPU model's Material pin inputs wired to graph values: per scope material copies, set every frame.
#include "LiberaFxGodotGpuInternal.h"
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/vector4.hpp>
#include <cmath>

namespace liberafx::godot_adapter::gpu_detail
{
auto prepareGpuModelInputMaterials(Emitter& emitter) -> Result
{
    emitter.modelInputMesh.unref();
    emitter.modelInputMaterials.clear();
    if (!emitter.model || emitter.modelInputs.empty())
    {
        return Result::Ok;
    }
    if (emitter.modelMaterial.is_valid()) // #380: a Procedural Model's one material, not on the mesh
    {
        const auto copy = godot::Ref<godot::ShaderMaterial>(emitter.modelMaterial->duplicate());
        if (copy.is_null()) return Result::InvalidArgument;
        emitter.modelMaterial = copy;
        emitter.modelInputMaterials.assign(emitter.modelInputs.size(), copy);
        return Result::Ok;
    }
    if (emitter.modelMesh.is_null()) return Result::Ok;
    auto mesh = godot::Ref<godot::Mesh>(emitter.modelMesh->duplicate());
    if (mesh.is_null())
    {
        return Result::InvalidArgument;
    }
    auto bySlot = std::unordered_map<std::int32_t, godot::Ref<godot::ShaderMaterial>>{};
    for (const auto& input : emitter.modelInputs)
    {
        auto found = bySlot.find(input.slot);
        if (found == bySlot.end())
        {
            if (input.slot < 0 || input.slot >= mesh->get_surface_count())
            {
                return Result::InvalidArgument;
            }
            const auto shared = godot::Ref<godot::ShaderMaterial>(mesh->surface_get_material(input.slot));
            if (shared.is_null())
            {
                return Result::InvalidArgument;
            }
            auto copy = godot::Ref<godot::ShaderMaterial>(shared->duplicate());
            if (copy.is_null())
            {
                return Result::InvalidArgument;
            }
            mesh->surface_set_material(input.slot, copy);
            found = bySlot.emplace(input.slot, copy).first;
        }
        emitter.modelInputMaterials.push_back(found->second);
    }
    emitter.modelInputMesh = mesh;
    return Result::Ok;
}

auto updateGpuModelInputs(Emitter& emitter, SpawnableHost& host) -> Result
{
    if (emitter.modelInputMaterials.size() != emitter.modelInputs.size())
    {
        return Result::Ok; // Not attached yet, or no driven inputs.
    }
    for (auto index = std::size_t{}; index < emitter.modelInputs.size(); ++index)
    {
        const auto& input = emitter.modelInputs[index];
        auto source = std::array<double, 4>{};
        auto width = std::uint8_t{};
        const auto result = emitter.instanceId == 0
            ? host.rootValue(input.source.data(), source.data(), width)
            : host.childValue(emitter.containerId.data(), emitter.instanceId, input.source.data(), source.data(), width);
        if (result != Result::Ok)
        {
            return result;
        }
        if (static_cast<std::size_t>(input.component) + input.width > width)
        {
            return Result::InvalidBinary;
        }
        auto lanes = std::array<double, 4>{};
        for (auto lane = std::size_t{}; lane < input.width; ++lane)
        {
            lanes[lane] = source[input.component + lane];
            if (!std::isfinite(lanes[lane]))
            {
                return Result::NonFinite;
            }
        }
        auto value = godot::Variant{};
        if (input.type == godot::Variant::FLOAT)
        {
            value = lanes[0];
        }
        else if (input.type == godot::Variant::COLOR)
        {
            value = godot::Color(lanes[0], lanes[1], lanes[2], lanes[3]);
        }
        else
        {
            value = godot::Vector4(lanes[0], lanes[1], lanes[2], lanes[3]);
        }
        emitter.modelInputMaterials[index]->set_shader_parameter(input.name, value);
    }
    return Result::Ok;
}
} // namespace liberafx::godot_adapter::gpu_detail
