// #139 GPU payloads (liberafx/gpu/LbGpuPayload.h): LGPK packet validation. Simulation packets (stages 0 and 1) are
// checked instruction by instruction against the GpuParticle interpreter's contract; Render-stage packets (stage 2:
// renderer Render Graphs, Ribbon Render Graphs, Custom Topology rule graphs) against the opcodes, inputs and output
// rows their kernels accept.
#include "LbGpuPayloadDetail.h"
#include "liberafx/gpu/LbGpuParticleLayout.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace liberafx::gpu_payload {

namespace gpu_payload_packet_detail {

using detail::isFloat;
using detail::kLbMissingRegister;
using detail::lanes;
using detail::word;
using detail::floatWord;

constexpr auto kBlock = gpu::kLbGpuInstructionBlockBytes;

auto failed(std::string* message, std::string text, Result result = Result::InvalidBinary) -> Result
{
    if (message) *message = std::move(text);
    return result;
}

// The arity of a simulation opcode (operands read from registers).
auto arity(std::uint32_t op, std::uint32_t type) noexcept -> std::uint32_t
{
    const auto basicMath = (op >= 3 && op <= 6) || (op >= 9 && op <= 11);
    if (op == 14) return lanes(type);
    if (op == 9 || op == 15 || op == 16) return 3; // 16 Random(seed, sample, stream), #213: sample and stream optional
    if (basicMath) return 2;
    if (op == 24 || op == 26 || (op >= 33 && op <= 35) || op == 37 || op == 42 || op == 43 || op == 48) return 2;
    if (op >= 30 && op <= 32) return 3;
    if ((op >= 38 && op <= 40) || op == 66) return 4;
    if (op == 54 || op == 52 || op == 53 || op == 55 || op == 57 || op == 58) return 1;
    if (op == 59) return 0;
    if (op == 69) return 1;
    if (op == 56) return 3;
    return op >= 7 ? 1u : 0u;
}

} // namespace gpu_payload_packet_detail
using namespace gpu_payload_packet_detail;

auto validateKernelPacket(const std::uint8_t* bytes, std::size_t size, const std::string& kernelId, std::uint32_t stage,
    std::uint32_t customStride, PacketUse& use, std::string* message) -> Result
{
    use = {};
    if (!bytes || size < kBlock || std::memcmp(bytes, "LGPK", 4) != 0) return failed(message, "missing LGPK packet header");
    if (word(bytes + 4) != gpu::kLbGpuPacketVersion)
        return failed(message, "unsupported LGPK version", Result::UnsupportedBinary);
    const auto count = word(bytes + 12);
    const auto registers = word(bytes + 16);
    if (stage > 1 || word(bytes + 8) != kBlock || word(bytes + 20) != stage ||
        word(bytes + 24) != gpu::kLbGpuParticleStrideBytes || word(bytes + 28) != gpu::kLbGpuUniformBufferBytes ||
        word(bytes + 48) > 1 || word(bytes + 52) != customStride || word(bytes + 56) > 1 || word(bytes + 60) >= (1u << 24) ||
        count < registers || count - registers > std::uint64_t{customStride} + gpu::kLbGpuAttributeTypes.size() ||
        (std::uint64_t{count} + 1) * kBlock != static_cast<std::uint64_t>(size))
        return failed(message, "invalid LGPK layout or stage");
    if (registers > gpu::kLbGpuMaxRegisters)
        return failed(message, "at most 128 registers per LGPK kernel", Result::UnsupportedBinary);
    const auto key = kernelKey(kernelId);
    if (std::memcmp(key.data(), bytes + 32, key.size()) != 0)
        return failed(message, "LGPK kernel identity does not match its declared id");

    constexpr auto attributeTypes = gpu::kLbGpuAttributeTypes;
    constexpr std::uint32_t uniformTypes[] = {0u, 0u, 5u, 6u, 6u, 6u, 6u};
    auto types = std::array<std::uint32_t, gpu::kLbGpuMaxRegisters>{};
    auto writes = 0u;
    auto customWrites = std::unordered_set<std::uint32_t>{};
    for (auto i = 0u; i < count; ++i)
    {
        const auto* instruction = bytes + kBlock * (i + 1);
        const auto op = word(instruction);
        const auto dst = word(instruction + 4);
        const std::uint32_t args[4] = {word(instruction + 8), word(instruction + 12), word(instruction + 16), word(instruction + 28)};
        const auto type = word(instruction + 20);
        const auto aux = word(instruction + 24);
        const auto invalid = [&](const std::string& what, Result code = Result::InvalidBinary) {
            return failed(message, "LGPK instruction " + std::to_string(i) + ": " + what, code);
        };
        // Opcodes 0..43, 48 (Ease, #99), 52..59, 66 (Decompose Transform, #182) and 69 (Emit Event, #175).
        if ((op > 43 && op != 48 && (op < 52 || op > 59) && op != 66 && op != 69) || type > 6)
            return invalid("unsupported opcode " + std::to_string(op) + " or type " + std::to_string(type), Result::UnsupportedBinary);
        const auto basicMath = (op >= 3 && op <= 6) || (op >= 9 && op <= 11);
        const auto operands = arity(op, type);
        for (auto j = 0u; j < 4u; ++j)
        {
            if (op == 41 && type == 5 && j == 3) continue;
            if (op == 16 && j > 0 && args[j] == kLbMissingRegister) continue;
            if ((j < operands && args[j] >= std::min(i, registers)) || (j >= operands && args[j] != kLbMissingRegister))
                return invalid("invalid or forward register reference");
        }
        if ((i < registers && (op == 18 || dst != i)) || (i >= registers && (op != 18 || dst != kLbMissingRegister)))
            return invalid("expected SSA instructions followed by stores");
        const auto argType = [&](std::uint32_t j) { return types[args[j]]; };
        auto valid = false;
        if (op == 0)
        {
            valid = aux == 0 && (type != 3 || word(instruction + 48) <= 1);
        }
        else if (op == 1 || op == 18)
        {
            valid = gpu::validGpuAttribute(aux, type, customStride);
            if (valid && op == 18)
            {
                valid = argType(0) == type &&
                    (aux < attributeTypes.size() ? (writes & (1u << aux)) == 0 : customWrites.count(aux) == 0);
                if (aux < attributeTypes.size()) writes |= 1u << aux;
                else customWrites.insert(aux);
            }
        }
        else if (op == 2)
        {
            // 12 particle index, 22 quality tier: Float. Owner Discontinuity (FieldMappings rows 16-21): 24-26 Float,
            // 27 Offset Float3, 28-31 Delta Matrix rows Float4. #182 Emitter Delta (FieldMappings rows 22-26):
            // 7-10 Delta Matrix rows Float4, 11 Delta Position Float3.
            // #212: 13 Spawn Index Float (Spawn and Update packets).
            valid = aux == 12 || aux == 13 || aux == 22 || (aux >= 24 && aux <= 26) ? type == 0 : aux == 27 || aux == 11 ? type == 5
                : (aux >= 28 && aux <= 31) || (aux >= 7 && aux <= 10) ? type == 6 : aux < 7 && type == uniformTypes[aux];
        }
        else if (basicMath || op == 24 || op == 26 || op == 30 || op == 31 || op == 48)
        {
            valid = aux == 0 && ((op == 26 || op == 30 || op == 31 || op == 48) ? isFloat(type) : type != 3);
            auto exact = false;
            for (auto j = 0u; j < operands; ++j)
            {
                exact |= argType(j) == type;
                valid &= argType(j) == type || (argType(j) == 0 && isFloat(type));
            }
            valid &= exact;
        }
        else if (op == 7 || op == 8)
        {
            valid = aux == 0 && isFloat(type) && argType(0) == type;
        }
        else if (op == 12)
        {
            valid = aux == 0 && type >= 4 && argType(0) == type;
        }
        else if (op == 13)
        {
            valid = aux == 0 && type == 0 && argType(0) >= 4;
        }
        else if (op == 14)
        {
            valid = aux == 0 && type >= 4;
            for (auto j = 0u; j < operands; ++j) valid &= argType(j) == 0;
        }
        else if (op == 15)
        {
            valid = aux == 0 && argType(0) == 3 && argType(1) == type && argType(2) == type;
        }
        else if (op == 16)
        {
            valid = aux == 0 && type == 0 && argType(0) == 2 &&
                (args[1] == kLbMissingRegister || argType(1) == 2) && (args[2] == kLbMissingRegister || argType(2) == 2) &&
                (args[1] != kLbMissingRegister || args[2] == kLbMissingRegister);
        }
        else if (op == 17)
        {
            valid = type == 0 && argType(0) >= 4 && aux < lanes(argType(0));
        }
        else if (op == 19 || op == 25)
        {
            valid = aux == 0 && type != 3 && argType(0) == type;
        }
        else if ((op >= 20 && op <= 23) || (op >= 27 && op <= 29) || op == 36)
        {
            valid = aux == 0 && isFloat(type) && argType(0) == type;
        }
        else if (op == 32)
        {
            valid = aux == 0 && isFloat(type) && argType(0) == type && argType(1) == 4 && argType(2) == 4;
        }
        else if (op == 33)
        {
            valid = aux == 0 && type == 0 && argType(0) >= 4 && argType(0) == argType(1);
        }
        else if (op == 34)
        {
            valid = aux == 0 && type == 5 && argType(0) == 5 && argType(1) == 5;
        }
        else if (op == 35)
        {
            valid = aux == 0 && type == 0 && isFloat(argType(0)) && argType(0) == argType(1);
        }
        else if (op == 37)
        {
            valid = aux == 0 && type == 0 && argType(0) == 5 && argType(1) == 2;
        }
        else if (op == 41)
        {
            // FlowMap sample: aux = the FlowMap2D slot; a Float3 position reads axes from the fourth operand word.
            valid = (type == 4 || type == 5) && argType(0) == type && aux < kLbMaxResources;
            if (valid && type == 5)
            {
                const auto axes = args[3];
                const auto u = axes & 3u, v = (axes >> 2) & 3u;
                valid = (axes & ~0xfu) == 0 && u < 3 && v < 3 && u != v;
            }
            if (valid) use.flowMap[aux] = true;
        }
        else if (op == 42 || op == 43)
        {
            valid = aux == 0 && type == 3 && argType(0) == 0 && argType(1) == 0;
        }
        else if (op == 66)
        {
            // Decompose Transform (#182): four Float4 matrix rows; aux = output (0 position, 1 rotation, 2 scale: Float3;
            // 3 valid: Float; 4 quaternion: Float4).
            valid = aux <= 4 && type == (aux == 4 ? 6u : aux == 3 ? 0u : 5u);
            for (auto j = 0u; j < 4u; ++j) valid &= argType(j) == 6;
        }
        else if (op == 52 || op == 53)
        {
            // Sample Field / Field Inside: a Float3 simulation-space position into a Field2D slot.
            // Integer0 = channel | outOfBounds << 4 | nearest << 8 | Fluid 3D volume << 9.
            const auto encoding = word(instruction + 48);
            valid = aux < kLbMaxResources && argType(0) == 5 && (op == 53 ? type == 3 : isFloat(type)) &&
                (encoding & ~0x3ffu) == 0 && (encoding & 15u) != 1u && (encoding & 15u) <= 3u && ((encoding >> 4) & 15u) <= 2u;
            if (valid) use.field[aux] = true;
        }
        else if (op == 54)
        {
            // World Field: a Float3 effect-space position; aux = Field index, Integer0 = output selector
            // (4, 7, 10, 14, 20 Float3; 23 carried colour and 27 external shape channels (#100) Float4).
            const auto selector = word(instruction + 48);
            const auto vector = selector == 4 || selector == 7 || selector == 10 || selector == 14 || selector == 20;
            valid = aux < 4096u && argType(0) == 5 && type == (selector == 23 || selector == 27 ? 6u : vector ? 5u : 0u) &&
                (selector <= 4 || selector == 7 || selector == 10 || selector == 13 || selector == 14 ||
                    (selector >= 17 && selector <= 20) || selector == 23 || selector == 27);
        }
        else if (op >= 57 && op <= 59)
        {
            // Point Sets: aux = set index (Sample, Count), Integer0 = domain or attribute, Float0 = random stream.
            // Curve picks: 2 curve, 3 sweep (Float0 = duration), 4 uniform; reads 6 Binormal, 7 Scale.
            const auto selector = word(instruction + 48);
            const auto stream = floatWord(instruction + 32);
            if (op == 57)
                valid = aux < 64u && selector <= 4 && type == 6 && argType(0) == 0 &&
                    (selector <= 1 ? stream >= 0.0f && stream <= 1000.0f
                        : selector == 3 ? stream > 0.0f && std::isfinite(stream) : stream == 0.0f);
            else if (op == 58)
                valid = aux == 0 && selector <= 7 && argType(0) == 6 &&
                    type == (selector <= 1 || selector >= 6 ? 5u : selector == 3 || selector == 4 ? 4u : 6u);
            else
                valid = aux < 64u && selector <= 1 && type == 0;
        }
        else if (op == 69)
            // #175 Emit Event: a Float condition; the result is unused (0).
            valid = aux == 0 && type == 0 && argType(0) == 0;
        else if (op == 55 || op == 56)
        {
            // Scene Depth: aux = the SceneDepth slot, Integer0 = output, Float0 = thickness.
            const auto selector = word(instruction + 48);
            const auto vector = op == 55 ? selector == 4 || selector == 7 : selector <= 1;
            const auto thickness = floatWord(instruction + 32);
            valid = aux < kLbMaxResources && argType(0) == 5 && (op == 55 || (argType(1) == 5 && argType(2) == 5)) &&
                (op == 55 ? selector == 1 || selector == 2 || selector == 4 || selector == 7 : selector <= 2) &&
                type == (vector ? 5u : 0u) && std::isfinite(thickness) && thickness > 0.0f;
            if (valid) use.sceneDepth[aux] = true;
        }
        else if (op >= 38 && op <= 40)
        {
            valid = aux == 0 && type == (op == 40 ? 5u : 0u) && argType(0) == 5 && argType(1) == 2 && argType(2) == 1 &&
                argType(3) == 0;
            if (valid)
            {
                const auto* octaves = bytes + kBlock * (args[2] + 1);
                const auto* gain = bytes + kBlock * (args[3] + 1);
                if (word(octaves) == 0)
                {
                    const auto value = word(octaves + 48);
                    valid &= value >= 1 && value <= 8;
                }
                if (word(gain) == 0)
                {
                    const auto value = floatWord(gain + 32);
                    valid &= value >= 0.0f && value <= 1.0f;
                }
            }
        }
        if (!valid) return invalid("invalid operand type, attribute/uniform slot, or store");
        for (auto j = 0u; j < 4u; ++j)
        {
            const auto floatBits = word(instruction + 32 + j * 4);
            const auto integerBits = word(instruction + 48 + j * 4);
            if (op == 0 && isFloat(type) && j < lanes(type))
            {
                if (integerBits || (floatBits & 0x7f800000u) == 0x7f800000u) return invalid("invalid float immediate");
            }
            else if (op == 41 && type == 5)
            {
                const auto value = floatWord(instruction + 32 + j * 4);
                if ((j == 0 ? integerBits > 2 : integerBits != 0) || !std::isfinite(value) || (j >= 2 && value <= 0.0f))
                    return invalid("invalid FlowMap world bounds");
            }
            else if (op == 54)
            {
                if (floatBits || (j > 0 && integerBits)) return invalid("nonzero inactive immediate fields");
            }
            else if (op == 55 || op == 56)
            {
                if (j > 0 && (floatBits || integerBits)) return invalid("nonzero inactive immediate fields");
            }
            else if (op >= 57 && op <= 59)
            {
                if ((j > 0 && (floatBits || integerBits)) || (op != 57 && floatBits)) return invalid("nonzero inactive immediate fields");
            }
            else if (op == 52 || op == 53)
            {
                // The default value (outside the field) and the encoding, checked above.
                if ((floatBits & 0x7f800000u) == 0x7f800000u || (j > 0 && integerBits)) return invalid("invalid field default value");
            }
            else if (floatBits || (integerBits && !((op == 0 && !isFloat(type) && j == 0) || (op == 41 && j == 0 && integerBits <= 2))))
            {
                return invalid("nonzero inactive immediate fields");
            }
        }
        if (i < registers) types[i] = type;
    }
    if (word(bytes + 48) != std::uint32_t(stage == 1 && (writes & (1u << 5)) == 0))
        return failed(message, "LGPK default age flag disagrees with stores");
    return Result::Ok;
}

} // namespace liberafx::gpu_payload

namespace liberafx::gpu_payload::detail {

namespace gpu_payload_packet_detail {

struct Layout final {
    std::uint32_t count = 0, registers = 0;
};

// A Render-stage packet's header (stage 2, 1..8192 instructions and registers).
auto renderHeader(const std::vector<std::uint8_t>& bytes, Layout& out) noexcept -> bool
{
    const auto size = static_cast<std::uint64_t>(bytes.size());
    if (size < kBlock || std::memcmp(bytes.data(), "LGPK", 4) != 0) return false;
    out.count = word(bytes.data() + 12);
    out.registers = word(bytes.data() + 16);
    return word(bytes.data() + 8) == kBlock && word(bytes.data() + 20) == 2 && out.count != 0 && out.count <= 8192 &&
        out.registers != 0 && out.registers <= 8192 && size == kBlock + std::uint64_t{out.count} * kBlock;
}

// The instructions every Render-stage kernel runs: opcodes 0..36, 42, 43, 48 (Ease), 66 (Decompose Transform, #182); references to earlier registers; attribute
// reads 0..11, and 12.. inside the customWords CustomData words (a CPU sprite, #151 2b); stores inside the output row. uniform decides which uniform inputs (op 2) the kernel provides.
template <typename Uniform>
auto renderInstructions(const std::vector<std::uint8_t>& bytes, const Layout& layout, std::uint32_t stride,
    const Uniform& uniform, std::uint32_t customWords, std::uint32_t& writes) noexcept -> bool
{
    writes = 0;
    for (auto n = 0u; n < layout.count; ++n)
    {
        const auto* instruction = bytes.data() + kBlock * (n + 1);
        const auto op = word(instruction), dst = word(instruction + 4), type = word(instruction + 20), aux = word(instruction + 24);
        auto references = true;
        for (const auto offset : {8u, 12u, 16u, 28u})
        {
            const auto reference = word(instruction + offset);
            references &= reference == kLbMissingRegister || reference < layout.registers;
        }
        const auto width = type >= 4 && type <= 6 ? type - 2 : 1u;
        if (!(op <= 36 || op == 42 || op == 43 || op == 48 || op == 66) || !references || type > 6 || (op != 18 && dst >= layout.registers) ||
            (op == 1 && aux > 11 && aux + width > 12 + customWords) || (op == 2 && !uniform(aux, type)) || (op == 18 && aux + width > stride))
            return false;
        writes += op == 18 ? 1u : 0u;
    }
    return true;
}

} // namespace gpu_payload_packet_detail
using namespace gpu_payload_packet_detail;

auto renderProgram(Reader& reader, const json::Value& graph, const std::string& where, RendererKind kind, bool ribbon,
    RenderProgram& out, std::uint32_t customWords) -> bool
{
    out = {};
    if (!graph.isObject() || !graph["outputs"].isArray()) return reader.fail(where, "expected a compiled Render Graph");
    auto stride = std::int64_t{};
    if (!reader.whole(graph["stride"], 1, 64, stride)) return reader.fail(where + ".stride", "must be 1..64");
    if (ribbon && stride != 12) return reader.fail(where + ".stride", "a ribbon Render Graph has stride 12");
    out.stride = static_cast<std::uint32_t>(stride);
    if (!base64(graph["base64"], kLbMaxRenderPacketText, out.packet))
        return reader.fail(where + ".base64", "missing or not canonical Base64 (at most 1 MiB)");
    auto layout = Layout{};
    if (!renderHeader(out.packet, layout) || (customWords && word(out.packet.data() + 52) != customWords))
        return reader.fail(where, "invalid Render-stage LGPK packet");
    out.instructions = layout.count;
    out.registers = layout.registers;
    // Uniforms: 1 time; 13-20 view and draw rows, 21 size scale, 22 quality tier, 23 projection; a ribbon: 13-20,
    // 22, 23 and 24 the strip tangent (Float3).
    const auto uniform = [ribbon](std::uint32_t aux, std::uint32_t type) {
        if (aux == 1) return true;
        if (!ribbon) return aux >= 13 && aux <= 23;
        return (aux >= 13 && aux <= 20) || aux == 22 || aux == 23 || (aux == 24 && type == 5);
    };
    auto writes = 0u;
    if (!renderInstructions(out.packet, layout, out.stride, uniform, customWords, writes))
        return reader.fail(where, "the Render Graph packet contains an unsupported instruction", Result::UnsupportedBinary);
    if (writes == 0) return reader.fail(where, "the Render Graph writes no output");
    struct Slot { const char* id; std::uint32_t width; std::int32_t offset; };
    static const Slot sprite[] = {{"position", 3, -1}, {"right", 3, -1}, {"up", 3, -1}, {"size", 2, -1}, {"color", 4, -1}};
    static const Slot model[] = {{"position", 3, -1}, {"xAxis", 3, -1}, {"yAxis", 3, -1}, {"zAxis", 3, -1}, {"scale", 3, -1},
        {"color", 4, -1}};
    static const Slot metaball[] = {{"position", 3, -1}, {"radius", 1, -1}, {"weight", 1, -1}, {"color", 4, -1}};
    static const Slot decal[] = {{"position", 3, -1}, {"xAxis", 3, -1}, {"yAxis", 3, -1}, {"zAxis", 3, -1}, {"size", 3, -1},
        {"color", 4, -1}};
    static const Slot strip[] = {{"position", 3, 0}, {"size", 2, 3}, {"color", 4, 5}, {"normal", 3, 9}};
    const Slot* slots = ribbon ? strip : kind == RendererKind::Model ? model : kind == RendererKind::Metaball ? metaball
        : kind == RendererKind::Decal ? decal : sprite;
    const auto count = ribbon ? 4u : kind == RendererKind::Model || kind == RendererKind::Decal ? 6u
        : kind == RendererKind::Metaball ? 4u : 5u;
    // Outputs have unique ids; the contract outputs have their widths. Sprite and model graphs may carry more
    // outputs (custom data); metaball and ribbon graphs only theirs.
    const auto& outputs = graph["outputs"];
    auto ids = std::unordered_set<std::string_view>{};
    for (auto index = 0u; index < outputs.size(); ++index)
    {
        const auto& output = outputs.at(index);
        const auto at = path(where + ".outputs", index);
        auto offset = std::int64_t{}, width = std::int64_t{};
        if (!output.isObject() || !token(output["id"].string()) || !reader.whole(output["offset"], 0, 63, offset) ||
            !reader.whole(output["width"], 1, 4, width) || offset + width > stride)
            return reader.fail(at, "an output needs an id, offset and width inside the stride");
        if (!ids.insert(output["id"].string()).second) return reader.fail(at, "duplicate output id");
        auto matched = false;
        for (auto slot = 0u; slot < count; ++slot)
        {
            if (output["id"].string() != slots[slot].id) continue;
            if (out.slots[slot] >= 0 || width != slots[slot].width || (slots[slot].offset >= 0 && offset != slots[slot].offset))
                return reader.fail(at, std::string("output ") + slots[slot].id + " does not match the renderer contract");
            out.slots[slot] = static_cast<std::int32_t>(offset);
            matched = true;
        }
        if (!matched && (ribbon || kind == RendererKind::Metaball))
            return reader.fail(at, "output " + std::string(output["id"].string()) + " is not in the renderer contract");
    }
    for (auto slot = 0u; slot < count; ++slot)
        if (out.slots[slot] < 0)
            return reader.fail(where, std::string("the Render Graph needs output ") + slots[slot].id + " (width " +
                std::to_string(slots[slot].width) + ")");
    return true;
}

auto customTopology(Reader& reader, const json::Value& value, const std::string& where, CustomTopology& out) -> bool
{
    out = {};
    if (!value.isObject() || !value["inputs"].isArray()) return reader.fail(where, "expected a Custom Topology rule graph");
    auto stride = std::int64_t{}, linkTo = std::int64_t{}, width = std::int64_t{}, color = std::int64_t{};
    if (!reader.whole(value["stride"], 6, 64, stride) || !reader.whole(value["linkTo"], 0, stride - 1, linkTo) ||
        !reader.whole(value["width"], 0, stride - 1, width) || !reader.whole(value["color"], 0, stride - 4, color) ||
        !value["wrap"].isBool())
        return reader.fail(where, "needs stride 6..64, linkTo, width and color inside it, and wrap");
    out.stride = static_cast<std::uint32_t>(stride);
    out.linkTo = static_cast<std::uint32_t>(linkTo);
    out.width = static_cast<std::uint32_t>(width);
    out.color = static_cast<std::uint32_t>(color);
    out.wrap = value["wrap"].boolean();
    const auto& inputs = value["inputs"];
    if (inputs.size() % 4 != 0 || inputs.size() > 4u * kLbMaxCustomTopologyInputs)
        return reader.fail(where + ".inputs", "at most 32 inputs of 4 numbers");
    for (auto index = 0u; index < inputs.size(); index += 4)
    {
        double values[4]{};
        for (auto lane = 0u; lane < 4u; ++lane)
            if (!reader.finite(inputs.at(index + lane), values[lane])) return reader.fail(where + ".inputs", "inputs must be finite");
        // Kinds 0..5 (LbRibbonTopologyCustom.cpp); nearest (2, 3): pick 0..2 and radius > 0; birth offset (4): |n| <= 65536.
        const auto kind = values[0], pick = values[1];
        const auto nearest = kind == 2 || kind == 3;
        if (std::floor(kind) != kind || kind < 0 || kind > 5 || std::floor(pick) != pick || pick < 0 || pick > 2 ||
            (!nearest && pick != 0) || (nearest && !(values[2] > 0 && values[2] <= 1e15)) || (kind == 4 && std::fabs(values[2]) > 65536))
            return reader.fail(path(where + ".inputs", index / 4), "invalid Custom Topology input");
        out.inputs.push_back({static_cast<float>(values[0]), static_cast<float>(values[1]), static_cast<float>(values[2]), 0.0f});
    }
    if (!base64(value["packet"], kLbMaxRenderPacketText, out.packet))
        return reader.fail(where + ".packet", "missing or not canonical Base64 (at most 1 MiB)");
    auto layout = Layout{};
    if (!renderHeader(out.packet, layout)) return reader.fail(where + ".packet", "invalid Custom Topology packet");
    out.instructions = layout.count;
    out.registers = layout.registers;
    // Inputs: time (1) and the topology inputs (32 + k); no view or draw rows.
    const auto inputCount = static_cast<std::uint32_t>(out.inputs.size());
    const auto uniform = [inputCount](std::uint32_t aux, std::uint32_t) { return aux == 1 || (aux >= 32 && aux < 32 + inputCount); };
    auto writes = 0u;
    if (!renderInstructions(out.packet, layout, out.stride, uniform, 0u, writes))
        return reader.fail(where + ".packet", "the Custom Topology packet contains an unsupported instruction");
    return true;
}

} // namespace liberafx::gpu_payload::detail
