#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace liberafx::gpu {
// PRIVATE wire policies: 1 sequential Chain, 2 per-particle position-history
// Trail (explicit point cap). One root system, no authored branches,
// group changes or parent inputs. Not a public asset/runtime capability.
struct OrderedRibbonWire final {
    static constexpr auto maxCapacity = std::uint32_t{1000000};
    static constexpr auto maxTrailPoints = std::uint32_t{1024};
    static constexpr auto vertexCapacity(std::uint32_t capacity, std::uint32_t planes,
        std::uint32_t profile, std::uint32_t trailPoints) noexcept -> std::uint32_t
    {
        if (capacity == 0 || capacity > maxCapacity || (planes != 1 && planes != 2) || profile > 1 ||
            (trailPoints && (trailPoints < 2 || trailPoints > maxTrailPoints))) return 0;
        const auto count = std::uint64_t{capacity} * (trailPoints ? trailPoints - 1 : 1) * 6 * planes * (profile ? 16 : 1);
        // Each vertex occupies three float4 elements in the shader buffer.
        return count <= std::numeric_limits<std::uint32_t>::max() / 3 ? static_cast<std::uint32_t>(count) : 0;
    }
    static constexpr auto stateWords = std::size_t{20};
    static constexpr auto vertexStride = std::size_t{48}; // Three float4s.
    using State = std::array<std::uint32_t, stateWords>;
    using Guard = std::array<std::uint32_t,8>;
    using IndirectGuard = std::array<std::uint32_t,12>; // Prefix8 + nonindexed GPU indirect args4.
    using CrossGuard = IndirectGuard; // Existing Cross name stays compatible.
    // Engine-neutral descriptor key. Constructed from immutable recording
    // metadata, never from downloaded particles or an engine fence.
    struct DisplayKey {
        std::uint64_t scope=0, nonce=0;
        std::uint32_t selector=0, capacity=0;
        std::uint32_t planes=1;
        std::uint32_t profile=0;
        std::uint32_t trailPoints=0;
        auto valid() const noexcept -> bool
        {
            return scope!=0 && scope<=0x7fffffffffffffffull &&
                nonce!=0 && nonce<=0x7fffffffffffffffull &&
                (selector>>1)>=2 && (selector&1)==(((selector>>1)&1)^1) &&
                vertexCapacity(capacity,planes,profile,trailPoints)!=0;
        }
    };
    // Validation-only CPU mirror. Does NOT grant GPU acceptance or Host ACK.
    static auto guardMatches(const Guard& guard,const DisplayKey& key) noexcept -> bool
    {
        return key.valid() && guard[0]==1 && guard[1]==std::uint32_t(key.scope) &&
            guard[2]==std::uint32_t(key.scope>>32) && guard[3]==key.selector &&
            guard[4]==std::uint32_t(key.nonce) && guard[5]==std::uint32_t(key.nonce>>32) &&
            guard[6]==key.planes && guard[7]==key.capacity;
    }
    static auto matches(const State& state, const std::array<std::uint32_t, 9>& receipt,
        std::uint32_t selector, std::uint32_t capacity, std::uint32_t planes=1,
        std::uint32_t profile=0, std::uint32_t trailPoints=0) noexcept -> bool
    {
        if (vertexCapacity(capacity,planes,profile,trailPoints)==0 ||
            capacity == 0 || capacity > maxCapacity || state[0] != 1 || receipt[0] != 1 ||
            (receipt[1] | receipt[2]) == 0 || receipt[2] > 0x7fffffffu ||
            receipt[4] > 0x7fffffffu || receipt[5] > capacity ||
            (receipt[7] | receipt[8]) == 0 || receipt[8] > 0x7fffffffu ||
            (receipt[6] >> 1) == 0 || (receipt[6] >> 1) == 0x7fffffffu ||
            selector != ((((receipt[6] >> 1) + 1) << 1) | ((receipt[6] & 1) ^ 1)) ||
            state[10] != selector || state[11] > capacity ||
            state[14] > (trailPoints?capacity*(trailPoints-1):capacity-1) ||
            state[15] < state[14] * 6 * planes || state[15] > state[14] * 6 * planes * (profile?16:1) ||
            state[15] % (6*planes) != 0 || state[16] != (trailPoints?2u:1u) || state[17] != capacity ||
            state[18] != planes-1 || state[19] != (profile|(trailPoints<<8)) || state[12] != receipt[3] || state[13] != receipt[4])
        {
            return false;
        }
        for (auto index = std::size_t{}; index < receipt.size(); ++index)
        {
            if (state[1 + index] != receipt[index])
            {
                return false;
            }
        }
        return (state[11] == 0) == ((state[12] | state[13]) == 0);
    }
    static auto indirectGuardMatches(const IndirectGuard& guard, const DisplayKey& key,
        const State& state, const std::array<std::uint32_t,9>& receipt) noexcept -> bool
    {
        auto prefix=Guard{};
        for (auto index=std::size_t{};index<prefix.size();++index)
        {
            prefix[index]=guard[index];
        }
        return (key.planes==2 || key.profile!=0 || key.trailPoints!=0) && guardMatches(prefix,key) &&
            matches(state,receipt,key.selector,key.capacity,key.planes,key.profile,key.trailPoints) &&
            guard[8]==state[15] && guard[9]==1 && guard[10]==0 && guard[11]==0;
    }
    static auto crossGuardMatches(const CrossGuard& guard, const DisplayKey& key,
        const State& state, const std::array<std::uint32_t,9>& receipt) noexcept -> bool
    {
        return key.planes==2 && indirectGuardMatches(guard,key,state,receipt);
    }
};
} // namespace liberafx::gpu
