#pragma once
#include <cstring>
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include <unordered_map>

namespace liberafx::procedural_adapter {
using Identity = std::vector<std::uint8_t>;

// #300: the rows of a Procedural Material (kind 2) that has no wire: the same for every effect of the template and every
// frame, also when the program reads the local time (the draw passes that). Empty otherwise.
inline auto constantProgram(const Definition& definition) -> std::vector<float>
{
    return definition.kind == 2 && definition.inputs.empty() ? definition.rows : std::vector<float>{};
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
    auto time = std::uint32_t{};
    if (!definition.inputs.empty() ||
        libera_procedural_pixel_validate(&definition.pixel, definition.rows.data(), rowCount(definition), &time) != LIBERA_OK || time != 0)
    {
        return {};
    }
    append(&definition.textureMask, sizeof(definition.textureMask));
    append(&definition.pixel, sizeof(definition.pixel));
    append(definition.rows.data(), definition.rows.size() * sizeof(float));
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

// #394: the memory that the live scopes of one effect keep in procedural resources. A resource that several scopes hold
// counts once, from its first user to its last. Owner thread, like the cache.
class RetainedBytes final
{
    struct Entry { std::uint64_t bytes = 0, users = 0; };
    std::unordered_map<const void*, Entry> entries_;
    std::uint64_t total_ = 0;
public:
    [[nodiscard]] auto total() const noexcept -> std::uint64_t { return total_; }
    void acquire(const void* resource, std::uint64_t bytes)
    {
        auto& entry = entries_[resource];
        if (entry.users++ != 0) return;
        entry.bytes = bytes;
        total_ += bytes;
    }
    void release(const void* resource)
    {
        const auto entry = entries_.find(resource);
        if (entry == entries_.end() || --entry->second.users != 0) return;
        total_ -= entry->second.bytes;
        entries_.erase(entry);
    }
};
}
