#pragma once
#include <cstring>
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include <unordered_map>

namespace liberafx::procedural_adapter {
using Identity = std::vector<std::uint8_t>;

// Writes the constant inputs of an unwired texture or material into its operations, as Resource::update does each frame.
// False when an input is wired (its value is the effect's own) or the definition is not valid.
inline auto foldConstants(const Definition& definition, std::vector<LiberaProceduralPixelOperation>& operations) -> bool
{
    if (definition.inputs.size() != operations.size() * 3)
    {
        return false;
    }
    for (auto i = std::size_t{}; i < definition.inputs.size(); ++i)
    {
        // An input of width 1-3 fills the first floats of its block, the rest are 0.
        float read4[4]{};
        if (definition.inputs[i].connected || read(definition.inputs[i], {}, read4) != LIBERA_OK)
        {
            return false;
        }
        std::memcpy(operations[i / 3].values + i % 3 * 4, read4, sizeof(read4));
    }
    return true;
}

// #300: the pixel operations of a Procedural Material (kind 2) whose inputs are all constant: the same for every effect
// of the template and every frame, also when the program reads the local time (the draw passes that). Empty otherwise.
inline auto constantProgram(const Definition& definition) -> std::vector<LiberaProceduralPixelOperation>
{
    auto operations = definition.operations;
    if (definition.kind != 2 || !foldConstants(definition, operations)) return {};
    return operations;
}

// IDs, authoring labels and effect owners are deliberately absent. Equality is
// checked against the complete bytes, so a hash collision never aliases output.
inline auto staticIdentity(const Definition& definition) -> Identity
{
    auto key = Identity{};
    const auto append = [&](const void* data, std::size_t size)
    {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        key.insert(key.end(), bytes, bytes + size);
    };
    append(&definition.kind, sizeof(definition.kind));
    if (definition.kind == 0)
    {
        // A model has only its connected inputs. One that reads Point Sets has the points of its own effect: not shared.
        if (!definition.inputs.empty() || definition.counts.changing != 0 || !definition.pointSets.empty())
        {
            return {};
        }
        append(definition.steps.data(), definition.steps.size() * sizeof(definition.steps[0]));
        return key;
    }
    auto operations = definition.operations;
    if (!foldConstants(definition, operations))
    {
        return {};
    }
    auto time = std::uint32_t{};
    if (libera_procedural_pixel_validate(&definition.pixel, operations.data(),
            static_cast<std::uint32_t>(operations.size()), &time) != LIBERA_OK || time != 0)
    {
        return {};
    }
    append(&definition.resolution, sizeof(definition.resolution));
    append(&definition.blend, sizeof(definition.blend));
    append(&definition.cutoff, sizeof(definition.cutoff));
    append(&definition.doubleSided, sizeof(definition.doubleSided));
    append(&definition.emission, sizeof(definition.emission));
    append(&definition.textureMask, sizeof(definition.textureMask));
    append(&definition.pixel, sizeof(definition.pixel));
    append(operations.data(), operations.size() * sizeof(operations[0]));
    return key;
}

inline auto appendDependency(Identity& key, const Identity& dependency) -> bool
{
    if (key.empty() || dependency.empty())
    {
        key.clear();
        return false;
    }
    const auto size = static_cast<std::uint32_t>(dependency.size());
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&size);
    key.insert(key.end(), bytes, bytes + sizeof(size));
    key.insert(key.end(), dependency.begin(), dependency.end());
    return true;
}

template<class T> class StaticResourceCache final
{
    struct Hash
    {
        auto operator()(const Identity& key) const noexcept -> std::size_t
        {
            auto hash = std::size_t{2166136261u};
            for (const auto value : key) hash = (hash ^ value) * 16777619u;
            return hash;
        }
    };
    std::unordered_map<Identity, std::weak_ptr<T>, Hash> entries_;
public:
    // Engine adapters call on their owner thread. Weak entries retain no GPU
    // objects: the last effect lease releases the output immediately.
    auto find(const Identity& key) -> std::shared_ptr<T>
    {
        const auto found = entries_.find(key);
        return found == entries_.end() ? nullptr : found->second.lock();
    }
    void insert(const Identity& key, const std::shared_ptr<T>& value)
    {
        if (key.empty()) return;
        for (auto entry = entries_.begin(); entry != entries_.end();)
        {
            if (entry->second.expired()) entry = entries_.erase(entry);
            else ++entry;
        }
        if (entries_.size() < 256) entries_[key] = value;
    }
};
}
