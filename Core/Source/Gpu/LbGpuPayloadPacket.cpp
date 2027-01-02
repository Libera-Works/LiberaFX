// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): LGPK packet validation. Simulation packets (stages 0 and 1) are
// checked instruction by instruction against the GpuParticle interpreter's contract; Render-stage packets (stage 2:
// renderer Render Graphs, Ribbon Render Graphs, Custom Topology rule graphs) against the opcodes, inputs and output
// rows their kernels accept.
#include "LbGpuPayloadDetail.h"
#include "liberafx/engine/Gpu/LbGpuInstructions.generated.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"
#include "../Math/LbCurveLut.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <unordered_set>

namespace liberafx::gpu_payload {

namespace gpu_payload_packet_detail {

using detail::isFloat;
using detail::kLbMissingRegister;
using detail::lanes;
using detail::word;
using detail::floatWord;
using Op = gpu::LbGpuInstruction; // an operator of a project has a number behind the names

constexpr auto kHeader = gpu::kLbGpuPacketHeaderBytes;
constexpr auto kInstruction = gpu::kLbGpuInstructionBytes;

auto failed(std::string* message, std::string text, Result result = Result::InvalidBinary) -> Result
{
    if (message) *message = std::move(text);
    return result;
}

// #225: one decoded 32-byte instruction (words: op | type << 16, destination, a, b, c, d, aux, integer).
struct Instruction final {
    std::uint32_t op = 0, type = 0, flags = 0, dst = 0, aux = 0, integer = 0;
    std::uint32_t args[4]{};
};

auto decode(const std::uint8_t* bytes, std::uint32_t index) noexcept -> Instruction
{
    const auto* at = bytes + kHeader + std::size_t{kInstruction} * index;
    auto out = Instruction{};
    const auto head = word(at);
    out.op = head & 0xffffu;
    out.type = (head >> 16) & 0xffu;
    out.flags = head >> 24;
    out.dst = word(at + 4);
    for (auto j = 0u; j < 4u; ++j) out.args[j] = word(at + 8 + 4 * j);
    out.aux = word(at + 24);
    out.integer = word(at + 28);
    return out;
}

auto operandType(std::uint32_t operand) noexcept -> std::uint32_t { return (operand >> 24) & 15u; }
auto operandOffset(std::uint32_t operand) noexcept -> std::uint32_t { return operand & 0xffffffu; }
auto isConstant(std::uint32_t operand) noexcept -> bool { return (operand & gpu::kLbGpuConstantOperand) != 0; }

// The register words a packet has written so far: each word knows the start and type of the value in it, so an
// operand must name a value exactly as it was written, or as a Float one lane of a Float2..4 that still stands there whole
// (#395; no stale or never-written read).
struct Words final {
    const std::uint8_t* constants = nullptr;
    std::uint32_t constantWords = 0, registerWords = 0;
    std::vector<std::uint32_t> tags;

    Words(const std::uint8_t* pool, std::uint32_t constantCount, std::uint32_t registers)
        : constants(pool), constantWords(constantCount), registerWords(registers), tags(registers, 0u) {}

    static auto tag(std::uint32_t start, std::uint32_t type) noexcept -> std::uint32_t { return 0x80000000u | type << 24 | start; }

    // write() clears every word of a value that is overwritten in part, so one word's tag speaks for the whole value.
    static auto isVector(std::uint32_t tagged) noexcept -> bool
    {
        const auto type = (tagged >> 24) & 15u;
        return tagged != 0 && type >= 4 && type <= 6;
    }

    auto valid(std::uint32_t operand) const noexcept -> bool
    {
        if (operand == gpu::kLbGpuNoOperand) return false;
        const auto type = operandType(operand), offset = operandOffset(operand);
        if ((operand & 0x70000000u) != 0 || type > 6) return false;
        const auto count = lanes(type);
        if (isConstant(operand)) return std::uint64_t{offset} + count <= constantWords;
        if (std::uint64_t{offset} + count > registerWords) return false;
        if (type == 0 && isVector(tags[offset])) return true;
        for (auto k = 0u; k < count; ++k)
            if (tags[offset + k] != tag(offset, type)) return false;
        return true;
    }

    // The k-th word of a constant operand (valid() first).
    auto constant(std::uint32_t operand, std::uint32_t k) const noexcept -> std::uint32_t
    {
        return word(constants + 4u * (operandOffset(operand) + k));
    }

    auto write(std::uint32_t dst, std::uint32_t type) noexcept -> bool
    {
        const auto count = lanes(type);
        const auto align = count == 1 ? 1u : count == 2 ? 2u : 4u;
        if (dst % align != 0 || std::uint64_t{dst} + count > registerWords) return false;
        // A value overwritten in part leaves no readable value behind it.
        for (auto& value : tags)
        {
            const auto start = value & 0xffffffu, valueType = (value >> 24) & 15u;
            if (value != 0 && start < dst + count && start + lanes(valueType) > dst) value = 0;
        }
        for (auto k = 0u; k < count; ++k) tags[dst + k] = tag(dst, type);
        return true;
    }
};

// Constant words are finite floats or the integers their type allows.
auto validConstants(const Words& words, std::uint32_t operand) noexcept -> bool
{
    if (operand == gpu::kLbGpuNoOperand || !isConstant(operand)) return true;
    const auto type = operandType(operand);
    for (auto k = 0u; k < lanes(type); ++k)
    {
        const auto bits = words.constant(operand, k);
        if (isFloat(type) && (bits & 0x7f800000u) == 0x7f800000u) return false;
        if (type == 3 && bits > 1) return false;
    }
    return true;
}

// #270 CurveLut: a Float time; d = the Float4 header (time min, steps per second, unit, bias) as an immediate
// constant; integer = samples | bits << 16 | steps << 24; aux = the first word of the samples in the constant pool,
// all inside it (with steps, the marker words too).
auto validCurveLut(const Words& words, std::uint32_t aux, std::uint32_t integer, std::uint32_t header) noexcept -> bool
{
    const auto samples = integer & 0xffffu, bits = (integer >> 16u) & 0xffu, steps = integer >> 24u;
    if (!isConstant(header) || operandType(header) != 6 || !words.valid(header) || !validConstants(words, header) ||
        samples < vfx_runtime_detail::kLbCurveLutMinSamples || samples > vfx_runtime_detail::kLbCurveLutMaxSamples ||
        !vfx_runtime_detail::curveLutBitsValid(bits) || steps > 1u)
        return false;
    return std::uint64_t{aux} + vfx_runtime_detail::curveLutWordCount(samples, bits, steps == 1u) <= words.constantWords;
}

// The arity of a simulation opcode (operands read from registers).
auto arity(Op op, std::uint32_t type) noexcept -> std::uint32_t
{
    const auto basicMath = (op >= Op::Add && op <= Op::Div) || (op >= Op::Clamp && op <= Op::Max);
    if (op == Op::Compose) return lanes(type);
    if (op == Op::Clamp || op == Op::Select || op == Op::Random) return 3; // Random(seed, sample, stream), #213: sample and stream optional
    if (basicMath) return 2;
    if (op == Op::Mod || op == Op::Pow || (op >= Op::Dot && op <= Op::Distance) || op == Op::GradientNoise3D || op == Op::GreaterThan || op == Op::LessThan || op == Op::Ease || op == Op::FAtan2 || op == Op::FPow)
        return 2;
    if ((op >= Op::Lerp && op <= Op::Remap) || op == Op::EaseSpeeds || op == Op::Mad) return 3;
    if ((op >= Op::Fbm && op <= Op::CurlNoise) || op == Op::DecomposeTransform || op == Op::RandomInteger) return 4; // RandomInteger(seed, sample, range, stream), #562: stream optional
    if (op == Op::WorldField || op == Op::SceneDepth) return 2; // the place and, if wanted, a Bool that skips the read (#521)
    if (op == Op::WorldFieldOutput || op == Op::PointSetRead || op == Op::CurveLut) return 1;
    if (op == Op::PointSetSample) return 2; // Point Set Sample(index, curve), #116: curve optional
    if (op == Op::PointSetCount) return 0;
    if (op == Op::EmitEvent) return 1;
    if (op == Op::SceneCollide) return 3;
    return op > Op::ReadUniform ? 1u : 0u;
}

} // namespace gpu_payload_packet_detail
using namespace gpu_payload_packet_detail;

auto validateKernelPacket(const std::uint8_t* bytes, std::size_t size, const std::string& kernelId, std::uint32_t stage,
    PacketUse& use, std::string* message) -> Result
{
    use = {};
    if (!bytes || size < kHeader || std::memcmp(bytes, "LGPK", 4) != 0) return failed(message, "missing LGPK packet header");
    if (word(bytes + 4) != gpu::kLbGpuPacketVersion)
        return failed(message, "unsupported LGPK version", Result::UnsupportedBinary);
    const auto ownOperators = detail::projectOperators(); // #326
    if (word(bytes + 24) != gpu::kLbGpuBuiltInPacketHash && !usesProjectOperators(bytes, size))
        return failed(message, "the packet's instruction table (" + operatorTableText(word(bytes + 24)) +
            ") is not this engine's table of node pack '" + gpu::kLbGpuBuiltInPack + "' (" +
            operatorTableText(gpu::kLbGpuBuiltInPacketHash) + ")", Result::UnsupportedBinary);
    const auto count = word(bytes + 12);
    const auto registerWords = word(bytes + 16);
    const auto constantWords = word(bytes + 28);
    if (stage > 1 || word(bytes + 8) != kInstruction || word(bytes + 20) != stage ||
        count > gpu::kLbGpuMaxInstructions ||
        constantWords > gpu::kLbGpuMaxConstantWords ||
        word(bytes + 48) > 2 || word(bytes + 56) > 3 || word(bytes + 60) >= (1u << 24) ||
        gpu::gpuPacketBytes(count, constantWords) != static_cast<std::uint64_t>(size))
        return failed(message, "invalid LGPK layout or stage");
    use.particleLayout = word(bytes + 52);
    if (!gpu::gpuParticleLayoutKnown(use.particleLayout))
        return failed(message, "the packet has a particle layout this runtime does not know: export the effect again", Result::UnsupportedBinary);
    if (registerWords > gpu::kLbGpuMaxRegisterWords)
        return failed(message, "at most 512 register words per LGPK kernel", Result::UnsupportedBinary);
    const auto key = kernelKey(kernelId);
    if (std::memcmp(key.data(), bytes + 32, key.size()) != 0)
        return failed(message, "LGPK kernel identity does not match its declared id");

    constexpr auto attributeTypes = gpu::kLbGpuAttributeTypes;
    constexpr std::uint32_t uniformTypes[] = {0u, 0u, 5u, 6u, 6u, 6u, 6u};
    auto words = Words(bytes + kHeader + std::size_t{kInstruction} * count, constantWords, registerWords);
    auto& writes = use.writes;
    auto stores = false, remembers = false;
    auto search = kLbMissingRegister, searched = kLbMissingRegister; // the last World Field: where its value stands, and its Field
    auto ownCalls = std::map<std::string, std::set<std::string>>{}; // the calls of each project pack, once
    for (auto i = 0u; i < count; ++i)
    {
        const auto instruction = decode(bytes, i);
        const auto op = Op{instruction.op};
        const auto type = instruction.type, aux = instruction.aux, dst = instruction.dst;
        const auto* args = instruction.args;
        const auto invalid = [&](const std::string& what, Result code = Result::InvalidBinary) {
            return failed(message, "LGPK instruction " + std::to_string(i) + ": " + what, code);
        };
        // gpuInstructionInKernel is generated from the converter's own list. #225: no Constant (0); constants are pool operands.
        const auto* own = ownOperators->find(instruction.op);
        if (own) ownCalls[own->pack].insert(own->call);
        if ((!own && !gpu::gpuInstructionInKernel(instruction.op)) || type > 6 ||
            instruction.flags != 0)
            return invalid("unsupported opcode " + std::to_string(instruction.op) + " or type " + std::to_string(type), Result::UnsupportedBinary);
        const auto basicMath = (op >= Op::Add && op <= Op::Div) || (op >= Op::Clamp && op <= Op::Max);
        const auto operands = own ? own->inputs : arity(op, type);
        // d is the Float4 immediate constant.
        const auto immediate = op == Op::SceneDepth || op == Op::SceneCollide || op == Op::PointSetSample || op == Op::CurveLut;
        for (auto j = 0u; j < 4u; ++j)
        {
            if (immediate && j == 3)
            {
                if (!isConstant(args[3]) || operandType(args[3]) != 6 || !words.valid(args[3]))
                    return invalid("expected a Float4 immediate constant");
                continue;
            }
            if ((((op == Op::Random || op == Op::PointSetSample || op == Op::WorldField || op == Op::SceneDepth) && j > 0) || (op == Op::RandomInteger && j == 3)) && args[j] == detail::kLbMissingRegister) continue;
            if ((j < operands && (!words.valid(args[j]) || !validConstants(words, args[j]))) ||
                (j >= operands && args[j] != detail::kLbMissingRegister))
                return invalid("invalid, stale or forward operand");
        }
        if (op == Op::WriteAttribute ? dst != detail::kLbMissingRegister : (stores || dst == detail::kLbMissingRegister))
            return invalid("expected values followed by stores");
        stores |= op == Op::WriteAttribute;
        const auto argType = [&](std::uint32_t j) { return operandType(args[j]); };
        const auto whole = [&](std::uint32_t j) { return argType(j) == 2 || argType(j) == 0; }; // #562: a calculated Seed is a float
        const auto constantWord = [&](std::uint32_t j, std::uint32_t k) { return words.constant(args[j], k); };
        const auto constantFloat = [&](std::uint32_t j, std::uint32_t k) {
            const auto bits = constantWord(j, k);
            auto value = 0.0f;
            std::memcpy(&value, &bits, sizeof value);
            return value;
        };
        auto valid = false;
        if (op == Op::ReadAttribute || op == Op::WriteAttribute)
        {
            valid = gpu::validGpuAttribute(aux, type, use.particleLayout);
            if (valid && op == Op::WriteAttribute)
            {
                const auto fixed = aux < attributeTypes.size();
                valid = argType(0) == type && (fixed ? (writes & (1u << aux)) == 0
                    : use.named.emplace(aux - static_cast<std::uint32_t>(attributeTypes.size()), lanes(type)).second);
                if (fixed) writes |= 1u << aux;
            }
        }
        else if (op == Op::ReadUniform)
        {
            // 12 particle index, 22 quality tier: Float. Owner Discontinuity (FieldMappings rows 4-9): 24-26 Float,
            // 27 Offset Float3, 28-31 Delta Matrix rows Float4. #182 Emitter Delta (FieldMappings rows 10-14):
            // 7-10 Delta Matrix rows Float4, 11 Delta Position Float3.
            // #212: 13 Spawn Index Float (Spawn and Update packets).
            // #290: 64 Is Finishing, 65 Time Since Finish, 66 Finish Progress, Float.
            valid = aux == 12 || (aux >= 64 && aux <= 66) || aux == 13 || aux == 22 || (aux >= 24 && aux <= 26) ? type == 0 : aux == 27 || aux == 11 ? type == 5
                : (aux >= 28 && aux <= 31) || (aux >= 7 && aux <= 10) ? type == 6 : aux < 7 && type == uniformTypes[aux];
            // #562: 14 Particle ID, Float: of this birth in Spawn, in Update from the UInt attribute in Integer0, which Spawn has
            // stored with 15, the same number as a UInt.
            if (aux == 14) valid = type == 0 && (stage == 0 ? instruction.integer == 0 : gpu::validGpuAttribute(instruction.integer, 2, use.particleLayout));
            if (aux == 15) valid = type == 2 && stage == 0;
        }
        else if (own || basicMath || op == Op::Mod || op == Op::Pow || op == Op::Lerp || op == Op::Smoothstep || op == Op::Ease || op == Op::EaseSpeeds || op == Op::FAtan2 || op == Op::FPow || op == Op::Mad)
        {
            // FAtan2 and FPow (#252): float lanes, b broadcast from a Float, as Pow.
            valid = aux == 0 && ((own || op == Op::Pow || op == Op::Lerp || op == Op::Smoothstep || op == Op::Ease || op == Op::EaseSpeeds || op == Op::FAtan2 || op == Op::FPow || op == Op::Mad) ? isFloat(type) : type != 3);
            auto exact = false;
            for (auto j = 0u; j < operands; ++j)
            {
                exact |= argType(j) == type;
                valid &= argType(j) == type || (argType(j) == 0 && isFloat(type));
            }
            valid &= exact;
        }
        else if (op == Op::Sin || op == Op::Cos)
        {
            valid = aux == 0 && isFloat(type) && argType(0) == type;
        }
        else if (op == Op::Normalize)
        {
            valid = aux == 0 && type >= 4 && argType(0) == type;
        }
        else if (op == Op::Length)
        {
            valid = aux == 0 && type == 0 && argType(0) >= 4;
        }
        else if (op == Op::Compose)
        {
            valid = aux == 0 && type >= 4;
            for (auto j = 0u; j < operands; ++j) valid &= argType(j) == 0;
        }
        else if (op == Op::Select)
        {
            valid = aux == 0 && argType(0) == 3 && argType(1) == type && argType(2) == type;
        }
        else if (op == Op::Random)
        {
            valid = aux == 0 && type == 0 && whole(0) &&
                (args[1] == kLbMissingRegister || whole(1)) && (args[2] == kLbMissingRegister || argType(2) == 2) &&
                (args[1] != kLbMissingRegister || args[2] == kLbMissingRegister);
        }
        else if (op == Op::RandomInteger)
        {
            valid = aux == 0 && type == 0 && whole(0) && whole(1) && argType(2) == 4 && (args[3] == kLbMissingRegister || argType(3) == 2);
        }
        else if (op == Op::Component)
        {
            valid = type == 0 && argType(0) >= 4 && aux < lanes(argType(0));
        }
        else if (op == Op::Abs || op == Op::Sign)
        {
            valid = aux == 0 && type != 3 && argType(0) == type;
        }
        else if ((op >= Op::Floor && op <= Op::Frac) || (op >= Op::Sqrt && op <= Op::Log) || op == Op::Saturate || (op >= Op::FSin && op <= Op::FLog))
        {
            // FSin, FCos, FTan, FExp, FLog (#252): float lanes, as Sin and Exp.
            valid = aux == 0 && isFloat(type) && argType(0) == type;
        }
        else if (op == Op::Remap)
        {
            valid = aux == 0 && isFloat(type) && argType(0) == type && argType(1) == 4 && argType(2) == 4;
        }
        else if (op == Op::Dot)
        {
            valid = aux == 0 && type == 0 && argType(0) >= 4 && argType(0) == argType(1);
        }
        else if (op == Op::Cross)
        {
            valid = aux == 0 && type == 5 && argType(0) == 5 && argType(1) == 5;
        }
        else if (op == Op::Distance)
        {
            valid = aux == 0 && type == 0 && isFloat(argType(0)) && argType(0) == argType(1);
        }
        else if (op == Op::GradientNoise3D)
        {
            valid = aux == 0 && type == 0 && argType(0) == 5 && argType(1) == 2;
        }
        else if (op == Op::GreaterThan || op == Op::LessThan)
        {
            valid = aux == 0 && type == 3 && argType(0) == 0 && argType(1) == 0;
        }
        else if (op == Op::DecomposeTransform)
        {
            // Decompose Transform (#182): four Float4 matrix rows; aux = output (0 position, 1 rotation, 2 scale: Float3;
            // 3 valid: Float; 4 quaternion: Float4).
            valid = aux <= 4 && type == (aux == 4 ? 6u : aux == 3 ? 0u : 5u);
            for (auto j = 0u; j < 4u; ++j) valid &= argType(j) == 6;
        }
        else if (op == Op::WorldField || op == Op::WorldFieldOutput)
        {
            // World Field: a Float3 effect-space position and a Bool that skips it; aux = Field index, Integer0 = output selector
            // (4, 7, 10, 14, 20 Float3; 23 carried colour and 27 external shape channels (#100) Float4; 31 density, 32 temperature, #455).
            const auto selector = instruction.integer;
            const auto vector = selector == 4 || selector == 7 || selector == 10 || selector == 14 || selector == 20;
            // #523 another output: a = the value of the last search, of the same Field.
            if (op == Op::WorldField)
            {
                valid = argType(0) == 5 && (args[1] == kLbMissingRegister || argType(1) == 3);
                search = dst;
                searched = aux;
            }
            else valid = !isConstant(args[0]) && operandOffset(args[0]) == search && aux == searched;
            valid = valid && aux < 4096u && type == (selector == 23 || selector == 27 ? 6u : vector ? 5u : 0u) &&
                (selector <= 4 || selector == 7 || selector == 10 || selector == 13 || selector == 14 ||
                    (selector >= 17 && selector <= 20) || selector == 23 || selector == 27 || selector == 31 || selector == 32);
        }
        else if (op >= Op::PointSetSample && op <= Op::PointSetCount)
        {
            // Point Sets: aux = set index (Sample, Count), Integer0 = domain or attribute, Float0 = random stream.
            // Curve picks: 2 curve, 3 sweep (Float0 = duration), 4 uniform; reads 6 Binormal, 7 Scale, 8..23 the scope's
            // user attributes (#107, Float..Float4; 0xffff: one no set has, zeros), 24 and 25 bone indices and weights (#101).
            const auto selector = instruction.integer;
            const auto stream = op == Op::PointSetSample ? constantFloat(3, 0) : 0.0f;
            if (op == Op::PointSetSample) valid = constantWord(3, 1) == 0 && constantWord(3, 2) == 0 && constantWord(3, 3) == 0;
            if (op == Op::PointSetSample)
                valid = valid && aux < 64u && selector <= 4 && type == 6 && argType(0) == 0 &&
                    (args[1] == kLbMissingRegister || (selector >= 2 && argType(1) == 0)) &&
                    (selector <= 1 ? stream >= 0.0f && stream <= 1000.0f
                        : selector == 3 ? stream > 0.0f && std::isfinite(stream) : stream == 0.0f);
            else if (op == Op::PointSetRead)
                valid = aux == 0 && argType(0) == 6 &&
                    ((selector >= 8 && selector <= 23) || selector == 0xffffu
                            ? isFloat(type)
                            : selector <= 25 && type == (selector <= 1 || selector == 6 || selector == 7 ? 5u : selector == 3 || selector == 4 ? 4u : 6u));
            else
                valid = aux < 64u && selector <= 1 && type == 0;
        }
        else if (op == Op::CurveLut)
            valid = type == 0 && argType(0) == 0 && validCurveLut(words, aux, instruction.integer, args[3]);
        else if (op == Op::ReadAttributeById || op == Op::ReadParticleFound)
        {
            // #562 Read Particle By ID: any whole number or Float as the ID; Integer0 = the kept word | the slot of the Particle ID << 16.
            const auto kept = instruction.integer & 0xffffu;
            valid = argType(0) <= 2 && gpu::validGpuAttribute(instruction.integer >> 16, 2, use.particleLayout) &&
                (op == Op::ReadParticleFound ? type == 3 && aux == 0 && kept == 0
                    : gpu::validGpuAttribute(aux, type, use.particleLayout) && kept != 0 && kept + lanes(type) <= registerWords);
            remembers = true;
        }
        else if (op == Op::EmitEvent)
            // #175 Emit Event: a Float condition; the result is unused (0). Integer = the number of its name (#347).
            valid = aux == 0 && type == 0 && argType(0) == 0 && instruction.integer < gpu_point_set::kLbMaxEventNames;
        else if (op == Op::SceneDepth || op == Op::SceneCollide)
        {
            // Scene Depth: Integer0 = output, Float0 = thickness.
            const auto selector = instruction.integer;
            const auto vector = op == Op::SceneDepth ? selector == 4 || selector == 7 : selector <= 1;
            const auto thickness = constantFloat(3, 0);
            valid = aux == 0 && argType(0) == 5 &&
                (op == Op::SceneDepth ? args[1] == kLbMissingRegister || argType(1) == 3 : argType(1) == 5 && argType(2) == 5) &&
                (op == Op::SceneDepth ? selector == 1 || selector == 2 || selector == 4 || selector == 7 : selector <= 2) &&
                type == (vector ? 5u : 0u) && std::isfinite(thickness) && thickness > 0.0f &&
                constantWord(3, 1) == 0 && constantWord(3, 2) == 0 && constantWord(3, 3) == 0;
            if (valid) use.sceneDepth = true;
        }
        else if (op >= Op::Fbm && op <= Op::CurlNoise)
        {
            valid = aux == 0 && type == (op == Op::CurlNoise ? 5u : 0u) && argType(0) == 5 && argType(1) == 2 && argType(2) == 1 &&
                argType(3) == 0;
            // Constant octaves and gain stay inside their ranges (a computed value is clamped by the kernel).
            if (valid && isConstant(args[2]))
            {
                const auto value = static_cast<std::int32_t>(constantWord(2, 0));
                valid &= value >= 1 && value <= 8;
            }
            if (valid && isConstant(args[3]))
            {
                const auto value = constantFloat(3, 0);
                valid &= value >= 0.0f && value <= 1.0f;
            }
        }
        if (!valid) return invalid("invalid operand type, attribute/uniform slot, or store");
        // The integer word belongs to the ops that read it.
        const auto usesInteger = (op >= Op::WorldField && op <= Op::PointSetCount) || op == Op::WorldFieldOutput || op == Op::ReadAttributeById || op == Op::ReadParticleFound || op == Op::EmitEvent || op == Op::CurveLut || (op == Op::ReadUniform && aux == 14);
        if (!usesInteger && instruction.integer != 0) return invalid("nonzero inactive integer field");
        if (op != Op::WriteAttribute && !words.write(dst, type)) return invalid("invalid or misaligned destination word");
    }
    if (remembers != ((word(bytes + 56) & 2u) != 0)) return failed(message, "the packet header does not say whether it reads other particles");
    if (!ownCalls.empty())
    {
        auto ownPacks = std::vector<std::pair<std::string, std::uint32_t>>{{gpu::kLbGpuBuiltInPack, gpu::kLbGpuBuiltInTableHash}};
        for (const auto& [id, calls] : ownCalls) ownPacks.emplace_back(id, operatorCallsHash({calls.begin(), calls.end()}));
        if (word(bytes + 24) != packetTableHash(ownPacks))
            return failed(message, "the packet's instruction table hash does not match its node packs", Result::UnsupportedBinary);
    }
    // 1: the Update ages particles before the packet. 2: the packet holds the Age (#465), so no part of a step ends its particles.
    const auto ages = word(bytes + 48);
    if (stage == 1 && (writes & (1u << 5)) != 0 ? ages == 1 : ages != stage)
        return failed(message, "LGPK default age flag disagrees with stores");
    return Result::Ok;
}

} // namespace liberafx::gpu_payload

namespace liberafx::gpu_payload::detail {

namespace gpu_payload_packet_detail {

struct Layout final {
    std::uint32_t count = 0, registers = 0, constants = 0;
};

// A Render-stage packet's header (#225: stage 2, 1..8192 instructions, 1..512 register words, the constant pool).
auto renderHeader(const std::vector<std::uint8_t>& bytes, Layout& out) noexcept -> bool
{
    const auto size = static_cast<std::uint64_t>(bytes.size());
    if (size < kHeader || std::memcmp(bytes.data(), "LGPK", 4) != 0) return false;
    out.count = word(bytes.data() + 12);
    out.registers = word(bytes.data() + 16);
    out.constants = word(bytes.data() + 28);
    return word(bytes.data() + 8) == kInstruction && word(bytes.data() + 20) == 2 && out.count != 0 && out.count <= 8192 &&
        out.registers != 0 && out.registers <= gpu::kLbGpuMaxRegisterWords && out.constants <= gpu::kLbGpuMaxConstantWords &&
        size == gpu::gpuPacketBytes(out.count, out.constants);
}

constexpr auto kBirthNumber = 25u; // the uniform slot RenderBirthNumber of the converter

// The instructions of a Render-stage kernel (gpuInstructionInRenderGraph, generated from the converter's own list);
// operands that name written register words or pool constants (#225); attribute reads of the fixed slots, and named slots that
// `named` allows (first word, numbers); stores inside the output row. uniform decides which uniform
// inputs (ReadUniform) the kernel provides. written: a bit for each float of the output row that has a store. There are no jumps, so each
// living particle runs every store.
template <typename Uniform, typename Named>
auto renderInstructions(const std::vector<std::uint8_t>& bytes, const Layout& layout, std::uint32_t stride,
    const Uniform& uniform, const Named& named, std::uint64_t& written, std::uint32_t& reads) -> bool
{
    constexpr auto fixedSlots = static_cast<std::uint32_t>(gpu::kLbGpuAttributeTypes.size());
    written = 0;
    reads = 0;
    auto words = Words(bytes.data() + kHeader + std::size_t{kInstruction} * layout.count, layout.constants, layout.registers);
    for (auto n = 0u; n < layout.count; ++n)
    {
        const auto instruction = decode(bytes.data(), n);
        const auto op = Op{instruction.op};
        const auto type = instruction.type, aux = instruction.aux;
        auto references = instruction.flags == 0 && (op == Op::CurveLut ? validCurveLut(words, aux, instruction.integer, instruction.args[3]) &&
            type == 0 && operandType(instruction.args[0]) == 0 && instruction.args[1] == detail::kLbMissingRegister &&
            instruction.args[2] == detail::kLbMissingRegister :
            // #562: the number of the birth stands in the named word that Integer0 says.
            op == Op::ReadUniform && aux == kBirthNumber ? type == 0 && instruction.integer >= fixedSlots && named(instruction.integer - fixedSlots, 1) : instruction.integer == 0);
        for (const auto operand : instruction.args)
            references &= operand == detail::kLbMissingRegister || (words.valid(operand) && validConstants(words, operand));
        const auto width = type >= 4 && type <= 6 ? type - 2 : 1u;
        if (!gpu::gpuInstructionInRenderGraph(instruction.op) || !references ||
            type > 6 ||
            (op == Op::WriteAttribute) != (instruction.dst == detail::kLbMissingRegister) ||
            (op == Op::ReadAttribute && aux >= fixedSlots && !named(aux - fixedSlots, width)) || (op == Op::ReadUniform && !uniform(aux, type)) || (op == Op::WriteAttribute && aux + width > stride))
            return false;
        if (op != Op::WriteAttribute && !words.write(instruction.dst, type)) return false;
        if (op == Op::WriteAttribute) written |= ((std::uint64_t{1} << width) - 1) << aux;
        if (op == Op::ReadAttribute && aux < fixedSlots) reads |= 1u << aux;
    }
    return true;
}

} // namespace gpu_payload_packet_detail
using namespace gpu_payload_packet_detail;

auto renderProgram(Reader& reader, GraphSource graph, const std::string& where, RendererKind kind, bool ribbon,
    RenderProgram& out, std::uint32_t named) -> bool
{
    out = {};
    const auto stride = graph.stride;
    if (stride < 1 || stride > 64) return reader.fail(where + ".stride", "must be 1..64");
    if (ribbon && stride != 12 && stride != 15)
        return reader.fail(where + ".stride", "a ribbon Render Graph has stride 12, or 15 with a Width Direction");
    out.stride = stride;
    out.packet = std::move(graph.packet);
    if (out.packet.empty() || out.packet.size() > kLbMaxRenderPacket)
        return reader.fail(where + ".packet", "missing, or larger than 768 KiB");
    if (!resolveOperators(reader, graph.names, where, out.packet)) return false;
    auto layout = Layout{};
    if (!renderHeader(out.packet, layout)) return reader.fail(where, "invalid Render-stage LGPK packet");
    // #225: the slots of the named attributes follow from the layout of the particle.
    out.particleLayout = word(out.packet.data() + 52);
    if (ribbon ? out.particleLayout != 0 : named != 0 ? out.particleLayout != named : !gpu::gpuUploadLayoutKnown(out.particleLayout))
        return reader.fail(where, "the Render Graph reads a particle of another layout: export the effect again", Result::UnsupportedBinary);
    const auto namedWord = [&](std::uint32_t first, std::uint32_t numbers) {
        return ribbon ? first + numbers <= named : gpu::validGpuNamedWord(first, numbers, out.particleLayout);
    };
    out.instructions = layout.count;
    out.registers = layout.registers;
    // Uniforms: 1 time; 13-20 view and draw rows, 21 size scale, 22 quality tier, 23 projection, 25 the number
    // of the particle's birth; a ribbon: 13-20, 22, 23 and 24 the strip tangent (Float3). Both: 26-30 the clocks of the scope (#562).
    const auto uniform = [ribbon](std::uint32_t aux, std::uint32_t type) {
        if (aux == 1 || (aux >= 26 && aux <= 30) || (aux >= 64 && aux <= 66)) return true; // #290: 64-66 the Finish State
        if (!ribbon) return (aux >= 13 && aux <= 23) || aux == kBirthNumber;
        return (aux >= 13 && aux <= 20) || aux == 22 || aux == 23 || (aux == 24 && type == 5);
    };
    auto written = std::uint64_t{};
    if (!renderInstructions(out.packet, layout, out.stride, uniform, namedWord, written, out.reads))
        return reader.fail(where, "the Render Graph packet contains an unsupported instruction", Result::UnsupportedBinary);
    // The buffer of the rows is not cleared: a float without a store would be whatever was there before (#574).
    for (auto lane = 0u; lane < out.stride; ++lane)
        if ((written >> lane & 1) == 0) return reader.fail(where, "the Render Graph does not write float " + std::to_string(lane) + " of its output row");
    struct Slot { const char* id; std::uint32_t width; std::int32_t offset; };
    static const Slot sprite[] = {{"position", 3, -1}, {"right", 3, -1}, {"up", 3, -1}, {"size", 2, -1}, {"color", 4, -1}};
    static const Slot model[] = {{"position", 3, -1}, {"xAxis", 3, -1}, {"yAxis", 3, -1}, {"zAxis", 3, -1}, {"scale", 3, -1},
        {"color", 4, -1}};
    static const Slot metaball[] = {{"position", 3, -1}, {"radius", 1, -1}, {"weight", 1, -1}, {"color", 4, -1}};
    static const Slot decal[] = {{"position", 3, -1}, {"xAxis", 3, -1}, {"yAxis", 3, -1}, {"zAxis", 3, -1}, {"size", 3, -1},
        {"color", 4, -1}};
    static const Slot light[] = {{"position", 3, -1}, {"color", 4, -1}, {"brightness", 1, -1}, {"radius", 1, -1}};
    static const Slot strip[] = {{"position", 3, 0}, {"size", 2, 3}, {"color", 4, 5}, {"normal", 3, 9},
        {"widthDirection", 3, 12}};
    const Slot* slots = ribbon ? strip : kind == RendererKind::Model ? model : kind == RendererKind::Metaball ? metaball
        : kind == RendererKind::Decal ? decal : kind == RendererKind::Light ? light : sprite;
    const auto count = ribbon ? (stride == 15 ? 5u : 4u) : kind == RendererKind::Model || kind == RendererKind::Decal ? 6u
        : kind == RendererKind::Metaball || kind == RendererKind::Light ? 4u : 5u;
    // Outputs have unique ids; the contract outputs have their widths. Sprite and model graphs may carry more
    // outputs (custom data); metaball, light and ribbon graphs only theirs.
    const auto& outputs = graph.outputs;
    auto ids = std::unordered_set<std::string_view>{};
    for (auto index = 0u; index < outputs.size(); ++index)
    {
        const auto& output = outputs[index];
        const auto at = path(where + ".outputs", index);
        const auto offset = output.offset, width = output.width;
        if (!token(output.id) || offset > 63 || width < 1 || width > 4 || offset + width > stride)
            return reader.fail(at, "an output needs an id, offset and width inside the stride");
        if (!ids.insert(output.id).second) return reader.fail(at, "duplicate output id");
        auto matched = false;
        for (auto slot = 0u; slot < count; ++slot)
        {
            if (output.id != slots[slot].id) continue;
            if (out.slots[slot] >= 0 || width != slots[slot].width || (slots[slot].offset >= 0 && offset != static_cast<std::uint32_t>(slots[slot].offset)))
                return reader.fail(at, std::string("output ") + slots[slot].id + " does not match the renderer contract");
            out.slots[slot] = static_cast<std::int32_t>(offset);
            matched = true;
        }
        if (!ribbon && kind == RendererKind::Metaball)
            for (const auto& shape : metaball::kLbShapeOutputs) matched = matched || output.id == shape.id;
        if (!matched && (ribbon || kind == RendererKind::Metaball || kind == RendererKind::Light))
            return reader.fail(at, "output " + std::string(output.id) + " is not in the renderer contract");
    }
    for (auto slot = 0u; slot < count; ++slot)
        if (out.slots[slot] < 0)
            return reader.fail(where, std::string("the Render Graph needs output ") + slots[slot].id + " (width " +
                std::to_string(slots[slot].width) + ")");
    if (ribbon || kind != RendererKind::Metaball) return true;
    const auto problem = metaball::FindShape([&](const char* id, std::uint32_t& offset, std::uint32_t& width) {
        for (const auto& output : outputs)
            if (output.id == id)
            {
                offset = output.offset;
                width = output.width;
                return true;
            }
        return false;
    }, out.slots[4]);
    return problem ? reader.fail(where, problem) : true;
}

auto customTopology(const BlockReader& in, const blocks::GpuCustomTopologyRecord& record, const std::string& where, CustomTopology& out) -> bool
{
    out = {};
    auto& reader = in.reader;
    if (!whole(record.stride, 6, 64, out.stride) || !whole(record.linkTo, 0, record.stride - 1, out.linkTo) ||
        !whole(record.width, 0, record.stride - 1, out.width) || !whole(record.color, 0, record.stride - 4, out.color))
        return reader.fail(where, "needs stride 6..64, and linkTo, width and color inside it");
    out.wrap = record.wrap != 0;
    const auto inputs = in.block.data<float>(record.inputs);
    if (inputs.size() % 4 != 0 || inputs.size() > 4u * kLbMaxCustomTopologyInputs)
        return reader.fail(where + ".inputs", "at most 32 inputs of 4 numbers");
    for (auto index = std::size_t{}; index < inputs.size(); index += 4)
    {
        const auto* values = &inputs[index];
        // Kinds 0..5 (LbRibbonTopologyCustom.cpp); nearest (2, 3): pick 0..2 and radius > 0; birth offset (4): |n| <= 65536.
        const auto kind = values[0], pick = values[1];
        const auto nearest = kind == 2 || kind == 3;
        if (std::floor(kind) != kind || kind < 0 || kind > 5 || std::floor(pick) != pick || pick < 0 || pick > 2 ||
            (!nearest && pick != 0) || (nearest && !(values[2] > 0 && values[2] <= 1e15f)) || (kind == 4 && std::fabs(values[2]) > 65536))
            return reader.fail(path(where + ".inputs", index / 4), "invalid Custom Topology input");
        out.inputs.push_back({values[0], values[1], values[2], 0.0f});
    }
    const auto packet = in.block.data(record.packet);
    if (packet.empty() || packet.size() > kLbMaxRenderPacket) return reader.fail(where + ".packet", "missing, or larger than 768 KiB");
    out.packet.assign(packet.begin(), packet.end());
    if (!resolveOperators(reader, packetNames(in, record.operators, record.operatorPacks), where, out.packet)) return false;
    auto layout = Layout{};
    if (!renderHeader(out.packet, layout)) return reader.fail(where + ".packet", "invalid Custom Topology packet");
    out.instructions = layout.count;
    out.registers = layout.registers;
    // Inputs: time (1) and the topology inputs (32 + k); no view or draw rows.
    const auto inputCount = static_cast<std::uint32_t>(out.inputs.size());
    const auto uniform = [inputCount](std::uint32_t aux, std::uint32_t) { return aux == 1 || (aux >= 32 && aux < 32 + inputCount); };
    auto written = std::uint64_t{};
    auto reads = 0u;
    if (!renderInstructions(out.packet, layout, out.stride, uniform, [](std::uint32_t, std::uint32_t) { return false; }, written, reads))
        return reader.fail(where + ".packet", "the Custom Topology packet contains an unsupported instruction");
    return true;
}

} // namespace liberafx::gpu_payload::detail
