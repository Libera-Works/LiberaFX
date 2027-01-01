#pragma once

// The graphics memory of one effect (docs/design/limits-and-costs.md, limit effect-gpu-memory): one number for everything that its
// live scopes hold, the same in every engine. The size of a texture is the author's choice and does not count (LbDrawDescription.h).

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace liberafx {

inline constexpr std::uint64_t kLbEffectMemoryBytes = 512ull * 1024 * 1024;

inline auto fitsEffectMemory(std::uint64_t held, std::uint64_t wanted) noexcept -> bool
{
    return held <= kLbEffectMemoryBytes && wanted <= kLbEffectMemoryBytes - held;
}

// What an engine writes into its log when something does not fit. effect: its name; empty when nobody gave one.
inline auto effectMemoryRefusal(std::string_view effect, std::uint64_t held, std::uint64_t wanted) -> std::string
{
    const auto mebibytes = [](std::uint64_t bytes) { return std::to_string(bytes / (1024 * 1024) + (bytes % (1024 * 1024) != 0 ? 1 : 0)); };
    return (effect.empty() ? std::string("The effect") : "The effect '" + std::string(effect) + "'") + " needs " + mebibytes(wanted) + " MiB more graphics memory. It holds " + mebibytes(held) +
        " MiB, and one effect may hold " + mebibytes(kLbEffectMemoryBytes) +
        " MiB. Use smaller grids, lower capacities or fewer instances at once.";
}

// What the live scopes of one effect hold: GPU systems, fluids, procedural resources. The host of the effect has it
// (SpawnableHost::takeGraphicsMemory). Owner thread.
class EffectMemory final {
public:
    [[nodiscard]] auto held() const noexcept -> std::uint64_t { return held_; }
    void add(std::uint64_t bytes) noexcept { held_ += bytes; }
    void release(std::uint64_t bytes) noexcept { held_ -= std::min(bytes, held_); }

private:
    friend class EffectMemoryShare;
    struct Resource { std::uint64_t bytes = 0, users = 0; };
    std::uint64_t held_ = 0;
    std::unordered_map<std::uint64_t, Resource> resources_; // that several scopes may show: each counts once
};

// A part of it, given back when this goes. It may outlive the host. Owner thread.
class EffectMemoryShare final {
public:
    EffectMemoryShare() = default;
    EffectMemoryShare(EffectMemoryShare&& from) noexcept : memory_(std::move(from.memory_)), resource_(from.resource_), bytes_(from.bytes_) {}
    auto operator=(EffectMemoryShare&& from) noexcept -> EffectMemoryShare&
    {
        if (this == &from) return *this;
        reset();
        memory_ = std::move(from.memory_);
        resource_ = from.resource_;
        bytes_ = from.bytes_;
        return *this;
    }
    ~EffectMemoryShare() { reset(); }
    // resource: 0, or the number of something that other scopes of the effect may show too. Empty: there is no room.
    [[nodiscard]] static auto take(const std::shared_ptr<EffectMemory>& memory, std::uint64_t bytes, std::uint64_t resource) -> EffectMemoryShare
    {
        auto share = EffectMemoryShare{};
        if (resource != 0)
        {
            const auto known = memory->resources_.find(resource);
            if (known == memory->resources_.end())
            {
                if (!fitsEffectMemory(memory->held_, bytes)) return share;
                memory->resources_.emplace(resource, EffectMemory::Resource{bytes, 1});
                memory->add(bytes);
            }
            else ++known->second.users;
        }
        else
        {
            if (!fitsEffectMemory(memory->held_, bytes)) return share;
            memory->add(bytes);
        }
        share.memory_ = memory;
        share.resource_ = resource;
        share.bytes_ = bytes;
        return share;
    }
    void reset() noexcept
    {
        const auto memory = std::move(memory_);
        memory_.reset();
        if (!memory) return;
        if (resource_ == 0) return memory->release(bytes_);
        const auto known = memory->resources_.find(resource_);
        if (known == memory->resources_.end() || --known->second.users != 0) return;
        memory->release(known->second.bytes);
        memory->resources_.erase(known);
    }
    explicit operator bool() const noexcept { return memory_ != nullptr; }

private:
    std::shared_ptr<EffectMemory> memory_;
    std::uint64_t resource_ = 0, bytes_ = 0;
};

}
