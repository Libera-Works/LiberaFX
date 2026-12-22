#pragma once
// #300 (docs/design/shared-materials.md): one material (or mesh with its materials) per source and constant values, shared
// by every effect that draws with it. A shared resource is never changed after it is stored; a draw that sets a value
// later keeps its own copy. Main thread. The draws keep the resource alive: the cache holds object ids only, so the last
// draw frees it and an id is never reused.

#include <cstdint>

#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/array.hpp>

namespace liberafx::godot_adapter::shared_materials {

// The live resource stored under key, or null. The key is everything that makes two copies different: source object ids
// (id), names and values.
auto find(const godot::Array& key) -> godot::Ref<godot::Resource>;
void store(const godot::Array& key, const godot::Ref<godot::Resource>& resource);

auto id(const godot::Ref<godot::Resource>& resource) -> std::int64_t;

// Appends what a copy of source reads from it now, so a source edited since the copy was taken gets a new copy.
void appendState(godot::Array& key, const godot::Ref<godot::Resource>& source);
void appendMeshState(godot::Array& key, const godot::Ref<godot::Mesh>& source);

// The shared resources alive (tests).
auto count() -> std::int64_t;

// Forgets the keys; before the extension unloads (they are engine values).
void release();

} // namespace liberafx::godot_adapter::shared_materials
