#pragma once
// What every feature of a work list (LbGpuWork.h, #574) is made with. Internal to Core.
#include "liberafx/engine/Gpu/LbGpuWork.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <initializer_list>

namespace liberafx::gpu_work::gpu_work_detail {

template <typename T>
auto append(std::vector<std::uint8_t>& data, const T* values, std::size_t bytes) -> std::uint32_t
{
    const auto offset = data.size();
    data.resize(offset + bytes);
    std::memcpy(data.data() + offset, values, bytes);
    return static_cast<std::uint32_t>(offset);
}

inline auto resource(Builder& builder, const Resource& value) -> std::uint32_t
{
    builder.resources.push_back(value);
    builder.resources.back().owner = builder.owner;
    return static_cast<std::uint32_t>(builder.resources.size() - 1);
}

inline auto groupsFor(std::uint32_t threads) noexcept -> std::uint32_t { return (std::max(threads, 1u) + 63u) / 64u; }

inline auto given(Builder& builder, std::uint32_t external, Module module, std::uint32_t slot) -> std::uint32_t
{
    if (external != kLbUnbound && (external & kLbInList) != 0) return external & ~kLbInList;
    auto value = Resource{};
    value.external = external;
    value.module = static_cast<std::uint32_t>(module);
    value.slot = slot;
    return resource(builder, value);
}

inline auto made(Builder& builder, std::uint32_t stride, std::uint32_t count, Module module, std::uint32_t slot) -> std::uint32_t
{
    auto value = Resource{};
    value.stride = stride;
    value.count = count;
    value.module = static_cast<std::uint32_t>(module);
    value.slot = slot;
    return resource(builder, value);
}

// A buffer of one element, all zero, for a binding the caller has nothing for.
inline auto zeros(Builder& builder, std::uint32_t stride, Module module, std::uint32_t slot) -> std::uint32_t
{
    const float zero[4] = {};
    const auto index = made(builder, stride, 1, module, slot);
    builder.resources[index].dataOffset = append(builder.data, zero, stride);
    builder.resources[index].dataSize = stride;
    return index;
}

// An external buffer starts as zeros.
inline void clear(Builder& builder, std::uint32_t index, std::uint32_t stride, std::uint32_t count)
{
    auto& resource = builder.resources[index];
    resource.clear = 1;
    resource.stride = stride;
    resource.count = count;
}

inline auto bind(Builder& builder, std::initializer_list<std::uint32_t> resources) -> std::uint32_t
{
    const auto first = static_cast<std::uint32_t>(builder.bindings.size());
    builder.bindings.insert(builder.bindings.end(), resources);
    return first;
}

// bindings and constants: their places in the builder (bind, append).
inline void addDispatch(Builder& builder, Module module, std::uint32_t kernel, Stage stage, std::uint32_t step, std::uint32_t bindings,
    std::uint32_t constants, std::size_t constantsSize, std::uint32_t groups)
{
    auto item = Dispatch{};
    item.module = static_cast<std::uint32_t>(module);
    item.kernel = kernel;
    item.stage = static_cast<std::uint32_t>(stage);
    item.step = step;
    item.bindings = bindings;
    item.constants = constants;
    item.constantsSize = static_cast<std::uint32_t>(constantsSize);
    item.groups[0] = groups;
    builder.dispatches.push_back(item);
}

// The one dispatch of a step whose kernels run 64 threads a group.
template <typename Constants>
void addStep(Builder& builder, Module module, std::uint32_t kernel, Stage stage, std::initializer_list<std::uint32_t> bindings,
    const Constants& constants, std::uint32_t threads)
{
    const auto bound = bind(builder, bindings);
    addDispatch(builder, module, kernel, stage, 0, bound, append(builder.data, &constants, sizeof constants), sizeof constants, groupsFor(threads));
}

// The dispatch added last gets its groups from the GPU.
inline void setIndirect(Builder& builder, const IndirectGroups& groups, Module module)
{
    if (groups.buffer == kLbUnbound) return;
    builder.dispatches.back().indirect = given(builder, groups.buffer, module, 0);
    builder.dispatches.back().indirectOffset = groups.offset;
}

} // namespace liberafx::gpu_work::gpu_work_detail
