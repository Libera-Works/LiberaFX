// The Random nodes over a block of particles (#652): each node for itself, one column per value word. They compute what the node computes for one
// particle with the same operations in the same order, so the bits are the same. What is usual takes this way: finite numbers and whole seeds. For a
// block with any other value they answer InvalidArgument, and the caller asks the node particle by particle, which says what was wrong.
#include "../LbFloatPolicy.h"
#include "LbQuaternionRandomNodeSupport.h"
#include <cstring>

namespace liberafx::quaternion_random_node_detail
{
namespace
{
constexpr auto kLbParticleByParticle = Result::InvalidArgument;

auto finiteColumns(const float* const* columns, unsigned count, std::size_t size) noexcept -> bool
{
    auto wrong = 0u;
    for (auto column = 0u; column < count; ++column)
        for (auto p = std::size_t{}; p < size; ++p)
        {
            auto bits = std::uint32_t{};
            std::memcpy(&bits, columns[column] + p, sizeof(bits));
            wrong |= (bits & 0x7f800000u) == 0x7f800000u ? 1u : 0u;
        }
    return wrong == 0;
}

// A number that wholeInput leaves as it is.
inline auto wholeSeed(float value, std::uint32_t& out) noexcept -> bool
{
    if (!(value >= 0.0f && value < 4294967296.0f)) return false;
    out = static_cast<std::uint32_t>(static_cast<std::int64_t>(value));
    return static_cast<float>(out) == value;
}

// randomInputs for the particles of a block, one after the other.
class Seeds final
{
public:
    Seeds(const CustomNodeInvocation& call, const float* seeds, const float* samples, const float* nodeSeeds) noexcept
        : call_(call), seeds_(seeds), samples_(samples), nodeSeeds_(nodeSeeds)
    {
    }

    auto read(std::size_t p, std::uint32_t& seed, std::uint32_t& sample, std::uint32_t& stream) noexcept -> bool
    {
        if (!wholeSeed(seeds_[p], seed) || !wholeSeed(samples_[p], sample)) return false;
        if (p == 0 || nodeSeeds_[p] != nodeSeeds_[p - 1]) // the same for all of them, as a rule
        {
            auto number = std::uint32_t{};
            if (!wholeSeed(nodeSeeds_[p], number) || number >= 3 * math::kLbNodeSeedSourceUnit) return false;
            const auto source = number / math::kLbNodeSeedSourceUnit, nodeSeed = number % math::kLbNodeSeedSourceUnit;
            if (nodeSeed > math::kLbNodeSeedMax || (source != 0 && call_.instanceSeed == nullptr)) return false;
            stream_ = math::nodeSeedStream(nodeSeed);
            if (call_.instanceSeed != nullptr)
                received_ = math::receivedSeed(static_cast<math::SystemSeedSource>(source), *call_.instanceSeed, call_.trulyRandomSeed);
        }
        if (call_.instanceSeed != nullptr) seed = math::instanceSystemSeed(seed, received_);
        stream = stream_;
        return true;
    }

private:
    const CustomNodeInvocation& call_;
    const float *seeds_, *samples_, *nodeSeeds_;
    std::uint32_t stream_ = 0, received_ = 0;
};

// value(p, seed, sample, stream) writes the outputs of one particle.
template <typename Value>
auto eachParticle(CustomNodeInvocation& call, std::size_t size, const float* const* in, unsigned inputCount, unsigned nodeSeed, Value&& value) noexcept -> Result
{
    if (!call.inputsFinite && !finiteColumns(in, inputCount, size)) return kLbParticleByParticle;
    auto seeds = Seeds(call, in[0], in[1], in[nodeSeed]);
    auto seed = std::uint32_t{}, sample = std::uint32_t{}, stream = std::uint32_t{};
    for (auto p = std::size_t{}; p < size; ++p)
    {
        if (!seeds.read(p, seed, sample, stream)) return kLbParticleByParticle;
        value(p, seed, sample, stream);
    }
    return Result::Ok;
}
} // namespace

auto randomFloatColumns(CustomNodeInvocation& call, std::size_t size, const float* const* in, float* const* out) noexcept -> Result
{
    return eachParticle(call, size, in, 5, 4, [&](std::size_t p, std::uint32_t seed, std::uint32_t sample, std::uint32_t stream) noexcept {
        out[0][p] = static_cast<float>(randomRange(in[2][p], in[3][p], math::randomUnit(seed, sample, stream)));
    });
}

auto randomIntColumns(CustomNodeInvocation& call, std::size_t size, const float* const* in, float* const* out) noexcept -> Result
{
    for (auto limit = 2u; limit < 4; ++limit)
        for (auto p = std::size_t{}; p < size; ++p)
            if (!(in[limit][p] >= -2147483648.0f && in[limit][p] < 2147483648.0f) || std::floor(in[limit][p]) != in[limit][p]) return kLbParticleByParticle;
    return eachParticle(call, size, in, 5, 4, [&](std::size_t p, std::uint32_t seed, std::uint32_t sample, std::uint32_t stream) noexcept {
        out[0][p] = static_cast<float>(math::randomInteger(seed, sample, static_cast<std::int32_t>(in[2][p]), static_cast<std::int32_t>(in[3][p]), stream));
    });
}

auto randomVector3Columns(CustomNodeInvocation& call, std::size_t size, const float* const* in, float* const* out) noexcept -> Result
{
    return eachParticle(call, size, in, 9, 8, [&](std::size_t p, std::uint32_t seed, std::uint32_t sample, std::uint32_t stream) noexcept {
        for (auto lane = 0u; lane < 3; ++lane)
            out[lane][p] = static_cast<float>(randomRange(in[2 + lane][p], in[5 + lane][p], math::randomUnit(seed, sample, stream + lane)));
    });
}

auto randomUnitSphereColumns(CustomNodeInvocation& call, std::size_t size, const float* const* in, float* const* out) noexcept -> Result
{
    return eachParticle(call, size, in, 3, 2, [&](std::size_t p, std::uint32_t seed, std::uint32_t sample, std::uint32_t stream) noexcept {
        const auto value = math::randomSphereDirection(seed, sample, stream);
        for (auto lane = 0u; lane < 3; ++lane) out[lane][p] = static_cast<float>(value[lane]);
    });
}

auto randomInSphereColumns(CustomNodeInvocation& call, std::size_t size, const float* const* in, float* const* out) noexcept -> Result
{
    return eachParticle(call, size, in, 3, 2, [&](std::size_t p, std::uint32_t seed, std::uint32_t sample, std::uint32_t stream) noexcept {
        const auto value = math::randomSpherePoint(seed, sample, stream);
        for (auto lane = 0u; lane < 3; ++lane) out[lane][p] = static_cast<float>(value[lane]);
    });
}
} // namespace liberafx::quaternion_random_node_detail
