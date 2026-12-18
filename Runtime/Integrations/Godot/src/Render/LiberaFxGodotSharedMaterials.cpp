#include "LiberaFxGodotSharedMaterials.h"

#include <vector>

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace liberafx::godot_adapter::shared_materials {

struct SharedEntry final {
    godot::Array key;
    std::uint64_t resource = 0;
};

static auto entries() -> std::vector<SharedEntry>&
{
    static auto shared = std::vector<SharedEntry>{};
    return shared;
}

static auto live(std::uint64_t resource) -> godot::Ref<godot::Resource>
{
    return godot::Ref<godot::Resource>(godot::Object::cast_to<godot::Resource>(godot::ObjectDB::get_instance(resource)));
}

auto find(const godot::Array& key) -> godot::Ref<godot::Resource>
{
    auto& shared = entries();
    for (auto index = shared.size(); index-- > 0;)
    {
        const auto resource = live(shared[index].resource);
        if (resource.is_null())
        {
            shared.erase(shared.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }
        if (shared[index].key == key) return resource;
    }
    return {};
}

void store(const godot::Array& key, const godot::Ref<godot::Resource>& resource)
{
    if (resource.is_valid()) entries().push_back({key, resource->get_instance_id()});
}

auto id(const godot::Ref<godot::Resource>& resource) -> std::int64_t
{
    return resource.is_valid() ? static_cast<std::int64_t>(resource->get_instance_id()) : 0;
}

void appendState(godot::Array& key, const godot::Ref<godot::Resource>& source)
{
    key.append(id(source));
    if (source.is_null()) return;
    const auto properties = source->get_property_list();
    for (auto index = std::int64_t{}; index < properties.size(); ++index)
    {
        const auto property = godot::Dictionary(properties[index]);
        if ((static_cast<std::int64_t>(property["usage"]) & godot::PROPERTY_USAGE_STORAGE) == 0) continue;
        const auto value = source->get(godot::StringName(property["name"]));
        // Resources by identity: the key must not keep them alive.
        const auto resource = value.get_type() == godot::Variant::OBJECT ? godot::Ref<godot::Resource>(value) : godot::Ref<godot::Resource>{};
        if (value.get_type() == godot::Variant::OBJECT) key.append(id(resource));
        else key.append(value);
    }
}

void appendMeshState(godot::Array& key, const godot::Ref<godot::Mesh>& source)
{
    key.append(id(source));
    if (source.is_null()) return;
    key.append(source->get_aabb());
    for (auto surface = 0; surface < source->get_surface_count(); ++surface)
        key.append(id(source->surface_get_material(surface)));
}

auto count() -> std::int64_t
{
    auto alive = std::int64_t{};
    for (const auto& entry : entries())
        if (live(entry.resource).is_valid()) ++alive;
    return alive;
}

void release()
{
    entries().clear();
}

} // namespace liberafx::godot_adapter::shared_materials
