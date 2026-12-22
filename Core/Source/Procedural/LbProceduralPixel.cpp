// The pixel program of a Procedural Texture or Material (LbPixelProgram.h) on the CPU: the check of a program, and one pixel
// of it. The operations are not written here: LbPixelShader.generated.inl is the text of the engines' shaders as C++
// (PixelShaderCpp.cmake), so the editor's preview, Point Textures and tests see what the GPU computes.
#include "../Math/LbFloatPolicy.h"
#include "../Gpu/LbLslCpp.h"
#include "LbPixelInterpreter.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Procedural/LbPixelProgram.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstring>

namespace liberafx::pixel_shader
{
using namespace liberafx::gpu_reference;

// What a shader has as resources and constants.
struct PixelContext final
{
    const LiberaProceduralPixelProgram& program;
    const float* rows;
    uint rowCount;
    float time;
    LiberaProceduralPixelSampleTexture sampler;
    void* user;
    const float* extraCustom;
    uint extraCount;
    LiberaResult status = LIBERA_OK;
};
inline auto loadRows(const PixelContext& context, uint row) -> float4
{
    if (row >= context.rowCount) return {};
    const auto* values = context.rows + std::size_t{row} * 4;
    return {values[0], values[1], values[2], values[3]};
}
inline auto samplePicture(PixelContext& context, uint slot, float2 uv) -> float4
{
    float rgba[4]{};
    const auto status = context.sampler ? context.sampler(context.user, slot, uv.x, uv.y, rgba) : LIBERA_INVALID_ARGUMENT;
    if (status != LIBERA_OK) context.status = status;
    return {rgba[0], rgba[1], rgba[2], rgba[3]};
}

#define LIBERA_DECLARATIONS
#define LIBERA_LOOP
#define LIBERA_UNROLL
#define LIBERA_SPLAT4(value) splatfloat4(value)
#define LIBERA_CONTEXT_PARAMS , PixelContext& context
#define LIBERA_CONTEXT_ARGS , context
#define LIBERA_LOAD(buffer, index) load##buffer(context, index)
#define LIBERA_SAMPLE_LEVEL(texture, uv, level) samplePicture(context, kSlot##texture, uv)
#define LIBERA_CONST(name) kConst##name
#define kConstLocalTime context.time
#define kConstStepCount context.program.stepCount
#define kConstResultInput context.program.output
#define kSlotTexture0 0u
#define kSlotTexture1 1u
#define kSlotTexture2 2u
#define kSlotTexture3 3u
#define LIBERA_PIXEL_REGISTERS 128
#define LIBERA_PIXEL_SIZE(uv) splatfloat2(1.0f / static_cast<float>(context.program.resolution))
#define LIBERA_INSERT(name) LIBERA_INSERT_##name
#define LIBERA_INSERT_registers
#define LIBERA_INSERT_customRead                                                                                       \
    inline float ParticleCustomRead(ParticleMaterialValues particle, uint channel, uint kind, const PixelContext& context) \
    {                                                                                                                  \
        if (channel < 16u) return ParticleCustomDecode(ParticleMaterialBuiltinCustom(particle, channel), kind);        \
        return channel - 16u < context.extraCount ? ParticleCustomDecode(context.extraCustom[channel - 16u], kind) : 0.0f; \
    }
// No sprite data here: a cell is the whole texture (sprite-materials.md).
#define LIBERA_INSERT_spriteCell                                                                                       \
    inline float2 ParticleSpriteCellUv(float2 uv, float4) { return {saturate(uv.x), saturate(uv.y)}; }
#define LIBERA_PARTICLE_CUSTOM_READ(particle, channel, kind) ParticleCustomRead(particle, channel, kind, context)
#include "LbPixelShader.generated.inl"
#undef LIBERA_DECLARATIONS
#undef LIBERA_LOOP
#undef LIBERA_UNROLL
#undef LIBERA_SPLAT4
#undef LIBERA_CONTEXT_PARAMS
#undef LIBERA_CONTEXT_ARGS
#undef LIBERA_LOAD
#undef LIBERA_SAMPLE_LEVEL
#undef LIBERA_CONST
#undef kConstLocalTime
#undef kConstStepCount
#undef kConstResultInput
#undef kSlotTexture0
#undef kSlotTexture1
#undef kSlotTexture2
#undef kSlotTexture3
#undef LIBERA_PIXEL_REGISTERS
#undef LIBERA_PIXEL_SIZE
#undef LIBERA_INSERT
#undef LIBERA_INSERT_registers
#undef LIBERA_INSERT_customRead
#undef LIBERA_INSERT_spriteCell
#undef LIBERA_PARTICLE_CUSTOM_READ
} // namespace liberafx::pixel_shader

namespace liberafx::procedural_pixel_detail
{
using procedural::kPixelNoInput;
using Op = procedural::PixelOperation;

// The inputs an operation needs and may have (1 a, 2 b, 4 c, 8 d), its largest variant, and what else it is.
struct Rule final
{
    std::uint32_t operation;
    std::uint8_t needs, may, variants;
    bool table, material;
};
constexpr std::uint8_t kLbA = 1, kLbB = 2, kLbC = 4, kLbD = 8, kLbAB = 3, kLbABC = 7, kLbABCD = 15;
constexpr auto number(Op operation) -> std::uint32_t { return static_cast<std::uint32_t>(operation); }
using Fused = procedural::FusedPixelOperation;
constexpr auto number(Fused operation) -> std::uint32_t { return static_cast<std::uint32_t>(operation); }
constexpr Rule kLbRules[] = {
    // The shared operation table (Editor/Assets/Vm/Operations.json).
    {3, kLbAB, 0, 0, false, false}, {4, kLbAB, 0, 0, false, false}, {5, kLbAB, 0, 0, false, false}, {6, kLbAB, 0, 0, false, false},
    {7, kLbA, 0, 0, false, false}, {8, kLbA, 0, 0, false, false}, {9, kLbABC, 0, 0, false, false}, {10, kLbAB, 0, 0, false, false},
    {11, kLbAB, 0, 0, false, false}, {19, kLbA, 0, 0, false, false}, {20, kLbA, 0, 0, false, false}, {21, kLbA, 0, 0, false, false},
    {22, kLbA, 0, 0, false, false}, {23, kLbA, 0, 0, false, false}, {24, kLbAB, 0, 0, false, false}, {25, kLbA, 0, 0, false, false},
    {26, kLbAB, 0, 0, false, false}, {27, kLbA, 0, 0, false, false}, {28, kLbA, 0, 0, false, false}, {29, kLbA, 0, 0, false, false},
    {30, kLbABC, 0, 0, false, false}, {31, kLbABC, 0, 0, false, false}, {36, kLbA, 0, 0, false, false},
    {42, kLbAB, 0, 0, false, false}, {43, kLbAB, 0, 0, false, false},
    // Several of them in one step.
    {number(Fused::MultiplyAdd), kLbABC, 0, 0, false, false}, {number(Fused::MultiplyDifference), kLbABC, 0, 0, false, false},
    {number(Fused::Product3), kLbABC, 0, 0, false, false}, {number(Fused::Product4), kLbABCD, 0, 0, false, false},
    {number(Fused::Sum), kLbABC, kLbD, 0, false, false}, {number(Fused::Maximum), kLbABCD, 0, 0, false, false},
    {number(Fused::PowerPositive), kLbAB, 0, 0, false, false},
    // The image operations.
    {number(Op::PixelSize), 0, 0, 0, false, false}, {number(Op::Time), 0, 0, 0, false, false},
    {number(Op::TransformUv), kLbABC, 0, 0, false, false}, {number(Op::MoveUv), kLbABCD, 0, 1, false, false},
    {number(Op::ScrollUv), kLbAB, 0, 0, false, false}, {number(Op::FlipbookUv), kLbABC, 0, 0, false, false},
    {number(Op::Linear), kLbAB, 0, 0, false, false}, {number(Op::Radial), kLbAB, 0, 0, false, false},
    {number(Op::Ring), kLbABC, 0, 0, false, false}, {number(Op::Stripes), kLbAB, 0, 0, false, false},
    {number(Op::Checker), kLbAB, 0, 0, false, false}, {number(Op::Noise), kLbABC, kLbD, 11, false, false},
    {number(Op::Curl), kLbABC, 0, 0, false, false}, {number(Op::DistortionRing), kLbAB, 0, 0, false, false},
    {number(Op::TextureSample), kLbAB, 0, 0, false, true}, {number(Op::ColorRamp), kLbA, 0, 2, true, false},
    {number(Op::Curve), kLbA, 0, 0, true, false}, {number(Op::Swizzle), kLbAB, 0, 0, false, false},
    {number(Op::Compose), 0, kLbABCD, 0, false, false}, {number(Op::AlphaMask), kLbAB, 0, 0, false, false},
    {number(Op::NormalFromHeights), kLbABCD, 0, 0, true, false}, {number(Op::OutputChannels), 0, kLbABCD, 0, true, false},
    {number(Op::Particle), 0, 0, 2, false, true}, {number(Op::ParticleParam), 0, 0, 0, true, true},
    {number(Op::SpriteFlipbook), kLbAB, 0, 0, false, true}, {number(Op::SpriteFlipbookUv), kLbA, 0, 1, false, true},
    {number(Op::SpriteTime), 0, 0, 0, false, true}, {number(Op::DepthFade), kLbB, 0, 0, false, true},
    {number(Op::CameraFade), kLbB, 0, 0, false, true},
    // The old noises, until stage D.
    {2009, kLbABC, 0, 0, false, false}, {2010, kLbABC, 0, 0, false, false}, {2011, kLbABC, 0, 0, false, false},
    {2012, kLbABC, 0, 0, false, false}, {2013, kLbABC, 0, 0, false, false}, {2014, kLbABC, 0, 0, false, false},
    {2015, kLbABC, 0, 0, false, false},
};

auto whole(float value, float low, float high) -> bool { return value >= low && value <= high && value == std::floor(value); }
auto within(float value, float low, float high) -> bool { return value >= low && value <= high; }

// One step as whole numbers; only for rows that `readStep` accepted.
struct Step final
{
    std::uint32_t operation = 0, destination = 0;
    std::int32_t inputs[4]{};
    std::uint32_t table = 0, variant = 0;
};
auto readStep(const float* row, Step& step) -> bool
{
    constexpr auto kLbLargest = 16777215.0f;
    for (auto n = 0; n < 8; ++n)
        if (!whole(row[n], n >= 2 && n < 6 ? -kLbLargest : 0.0f, kLbLargest)) return false;
    step.operation = static_cast<std::uint32_t>(row[0]);
    step.destination = static_cast<std::uint32_t>(row[1]);
    if (step.destination >= procedural::kPixelSaturate) step.destination -= procedural::kPixelSaturate;
    for (auto n = 0; n < 4; ++n) step.inputs[n] = static_cast<std::int32_t>(row[2 + n]);
    step.table = static_cast<std::uint32_t>(row[6]);
    step.variant = static_cast<std::uint32_t>(row[7]);
    return true;
}

struct Program final
{
    const LiberaProceduralPixelProgram& header;
    const float* rows;
    auto step(std::uint32_t index) const -> const float* { return rows + std::size_t{index} * 8; }
    auto constant(std::uint32_t row) const -> const float* { return rows + (std::size_t{header.stepCount} * 2 + row) * 4; }
    auto has(std::uint32_t first, std::uint32_t count) const -> bool
    { return first <= header.constantRows && count <= header.constantRows - first; }
};

auto sizeIsRight(const LiberaProceduralPixelProgram* program, const float* rows, std::uint32_t rowCount) -> bool
{
    return program && rowCount <= procedural::kPixelMaximumRows && (rows || rowCount == 0) && program->stepCount <= rowCount / 2 &&
        program->constantRows == rowCount - program->stepCount * 2;
}

auto headerIsRight(const LiberaProceduralPixelProgram& header) -> bool
{
    const auto masked = header.blend == LIBERA_PROCEDURAL_BLEND_MASKED;
    const auto texture = header.kind == LIBERA_PROCEDURAL_KIND_TEXTURE;
    return header.magic == procedural::kPixelProgramMagic && header.version == procedural::kPixelProgramVersion &&
        (texture || header.kind == LIBERA_PROCEDURAL_KIND_MATERIAL) && header.resolution >= 16 &&
        header.resolution <= procedural::kPixelMaximumResolution && (header.resolution & (header.resolution - 1)) == 0 &&
        header.blend <= LIBERA_PROCEDURAL_BLEND_MASKED && header.doubleSided <= 1 && within(header.emission, 0, 64) &&
        within(header.cutoff, 0, 1) && (masked || header.cutoff == 0) && header.registerCount >= 1 &&
        header.registerCount <= (texture ? procedural::kPixelBakeRegisters : procedural::kPixelRegisters);
}

// The rows of a ramp, a curve and the other tables that say what the rest of the table is. No wire may write them.
// visit(first row, rows) is called for each; false when the table does not fit into the constant rows or is broken.
template <typename Visit>
auto tableForm(const Program& program, const Step& step, Visit visit) -> bool
{
    const auto t = step.table;
    if (!program.has(t, 1)) return false;
    const auto* first = program.constant(t);
    switch (static_cast<Op>(step.operation))
    {
    case Op::ColorRamp:
    {
        if (!whole(first[0], 1, static_cast<float>(program.header.constantRows))) return false;
        const auto keys = static_cast<std::uint32_t>(first[0]), positions = (keys + 3) / 4;
        if (!program.has(t, 1 + positions + keys)) return false;
        for (auto key = 1u; key < keys; ++key)
            if (first[4 + key] < first[3 + key]) return false;
        visit(t, 1 + positions);
        return true;
    }
    case Op::Curve:
    {
        if (!program.has(t, 2)) return false;
        const auto* levels = first + 4;
        const auto rows = static_cast<float>(program.header.constantRows);
        if (!whole(levels[0], 2, 65535) || !whole(levels[1], 0, rows) || !whole(levels[2], 0, 1)) return false;
        const auto samples = static_cast<std::uint32_t>(levels[0]), start = static_cast<std::uint32_t>(levels[1]);
        if (!program.has(start, (samples + 3) / 4)) return false;
        const auto* level = program.constant(start);
        for (auto n = 0u; n < samples; ++n)
            if (!whole(level[n], 0, static_cast<float>(procedural::kPixelCurveHolds * 2 - 1))) return false;
        visit(t + 1, 1);
        visit(start, (samples + 3) / 4);
        return true;
    }
    case Op::OutputChannels:
    {
        if (!program.has(t, 2)) return false;
        for (auto lane = 0; lane < 4; ++lane)
            if (!whole(first[lane], -1, 3) || (first[lane] >= 0 && step.inputs[lane] == kPixelNoInput)) return false;
        visit(t, 1);
        return true;
    }
    case Op::ParticleParam:
    {
        if (!program.has(t, 3) || !whole(first[0], 0, 3) || !whole(first[1], 0, 3) || !whole(first[2], 1, 4) ||
            !whole(first[3], 0, 2) || first[1] + first[2] > 4) return false;
        for (auto lane = 0; first[3] == 1 && lane < static_cast<int>(first[2]); ++lane)
            if (!whole(first[4 + lane], 0, 999999) || !whole(first[8 + lane], 0, 3)) return false;
        visit(t, 3);
        return true;
    }
    default: return true; // Normal From Heights: values only
    }
}

// The values an operation can have in a constant row. The shader limits all of them; a file with others is broken.
auto valuesAreRight(const Program& program, const Step& step) -> bool
{
    const auto constant = [&](int input) { return step.inputs[input] < 0 ? program.constant(static_cast<std::uint32_t>(-1 - step.inputs[input])) : nullptr; };
    const auto *b = constant(1), *c = constant(2);
    const auto seed = [](const float* low) { return whole(low[0], 0, 65535) && whole(low[1], 0, 65535); };
    switch (static_cast<Op>(step.operation))
    {
    case Op::FlipbookUv:
        return !c || (whole(c[0], 1, 64) && whole(c[1], 1, 64) && whole(c[2], 0, 1) && whole(c[3], 0, c[0] * c[1] - 1));
    case Op::Noise:
        return (!b || seed(b + 2)) && (step.variant != 8 || step.inputs[3] != kPixelNoInput);
    case Op::Curl: return !b || seed(b + 2);
    case Op::DistortionRing: return !b || (within(b[0], 0, 2) && b[1] > 0 && b[1] <= 2);
    case Op::TextureSample:
    case Op::SpriteFlipbook: return b && whole(b[0], 0, LIBERA_PIXEL_MAX_TEXTURES - 1);
    case Op::Swizzle: return b && whole(b[0], 0, 3) && whole(b[1], 0, 3) && whole(b[2], 0, 3) && whole(b[3], 0, 3);
    case Op::DepthFade: return b && b[0] > 0 && b[0] <= 100;
    case Op::CameraFade: return b && within(b[0], 0, 10000) && b[1] > 0 && b[1] <= 10000;
    default: return step.operation < 2000 || !c || (whole(c[0], 0, 65535) && seed(c + 2));
    }
}

auto findRule(std::uint32_t operation) -> const Rule*
{
    const auto* found = std::lower_bound(std::begin(kLbRules), std::end(kLbRules), operation,
        [](const Rule& rule, std::uint32_t value) { return rule.operation < value; });
    return found != std::end(kLbRules) && found->operation == operation ? found : nullptr;
}

auto check(const Program& program) -> LiberaResult
{
    const auto& header = program.header;
    if (!headerIsRight(header)) return LIBERA_INVALID_ARGUMENT;
    for (auto n = std::size_t{}; n < std::size_t{header.constantRows} * 4; ++n)
        if (!std::isfinite(program.constant(0)[n])) return LIBERA_NON_FINITE;
    auto written = std::bitset<procedural::kPixelBakeRegisters>{1}; // the UV
    const auto readable = [&](std::int32_t input) {
        return input < 0 ? static_cast<std::uint32_t>(-1 - input) < header.constantRows
                         : static_cast<std::uint32_t>(input) < header.registerCount && written[static_cast<std::size_t>(input)];
    };
    for (auto index = 0u; index < header.stepCount; ++index)
    {
        auto step = Step{};
        if (!readStep(program.step(index), step)) return LIBERA_INVALID_ARGUMENT;
        const auto* rule = findRule(step.operation);
        if (!rule || step.destination >= header.registerCount || step.variant > rule->variants || (!rule->table && step.table != 0) ||
            (rule->material && header.kind != LIBERA_PROCEDURAL_KIND_MATERIAL)) return LIBERA_INVALID_ARGUMENT;
        for (auto n = 0; n < 4; ++n)
        {
            const auto bit = 1 << n;
            const auto none = step.inputs[n] == kPixelNoInput;
            if (none ? (rule->needs & bit) != 0 : ((rule->needs | rule->may) & bit) == 0 || !readable(step.inputs[n]))
                return LIBERA_INVALID_ARGUMENT;
        }
        if ((rule->table && !tableForm(program, step, [](std::uint32_t, std::uint32_t) {})) || !valuesAreRight(program, step))
            return LIBERA_INVALID_ARGUMENT;
        written.set(step.destination);
    }
    return header.output != kPixelNoInput && readable(header.output) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

// Calls visit(step) for the steps of a checked program until it returns true.
template <typename Visit>
auto anyStep(const Program& program, Visit visit) -> bool
{
    for (auto index = 0u; index < program.header.stepCount; ++index)
    {
        auto step = Step{};
        if (readStep(program.step(index), step) && visit(step)) return true;
    }
    return false;
}

// About how long a step takes, in plain steps (reading its rows and inputs is most of one). From the instruction counts of
// docs/design/procedural-textures-2.md section 3; a wired number of octaves counts as the largest.
auto stepWork(const Program& program, const Step& step) -> std::uint64_t
{
    const auto old = step.operation >= 2000;
    if (!old && step.operation != number(Op::Noise) && step.operation != number(Op::Curl)) return 1;
    const auto shape = step.inputs[2];
    const auto most = old ? 8.0f : 16.0f;
    const auto octaves = static_cast<std::uint64_t>(shape < 0 && program.has(static_cast<std::uint32_t>(-1 - shape), 1)
        ? std::clamp(program.constant(static_cast<std::uint32_t>(-1 - shape))[0], 1.0f, most) : most);
    if (step.operation == number(Op::Curl)) return 8 * octaves;
    if (old)
    {
        const auto kind = static_cast<procedural::OldPixelNoise>(step.operation);
        const auto cells = kind == procedural::OldPixelNoise::Cellular || kind == procedural::OldPixelNoise::CellEdges;
        const auto many = kind == procedural::OldPixelNoise::Fractal || kind == procedural::OldPixelNoise::Ridged;
        return kind == procedural::OldPixelNoise::Curl ? 8 : cells ? 5 : many ? 2 * octaves : 2;
    }
    // The kinds of PixelNoise.lsl: 4 to 7 search cells, 8 is Gabor, from 9 on octaves are added.
    return step.variant >= 9 ? 2 * octaves : step.variant == 8 ? 22 : step.variant >= 4 ? 8 : 2;
}
// The work of one dispatch, pixels times plain steps: some tens of milliseconds on a slow GPU, far below the two seconds
// after which Windows resets the driver.
constexpr auto kLbBakeWork = std::uint64_t{1} << 27;

auto interpret(const LiberaProceduralPixelProgram& program, const float* rows, std::uint32_t rowCount, float u, float v, float time,
    LiberaProceduralPixelSampleTexture sampler, void* user, const LiberaParticleMaterialValues* particle, const float* extraCustom,
    std::uint32_t extraCount, float rgba[4]) -> LiberaResult
{
    namespace shader = liberafx::pixel_shader;
    auto values = shader::ParticleMaterialValues{};
    if (particle)
    {
        const auto four = [](const float* from) { return shader::float4{from[0], from[1], from[2], from[3]}; };
        values.standard = four(particle->standard);
        values.color = four(particle->color);
        values.custom0 = four(particle->custom);
        values.custom1 = four(particle->custom + 4);
        values.custom2 = four(particle->custom + 8);
        values.custom3 = four(particle->custom + 12);
    }
    // No scene here: its depth and the camera count as far, so nothing fades (soft-particles.md).
    values.view = {65504.0f, 65504.0f, 0.0f, 0.0f};
    auto context = shader::PixelContext{program, rows, rowCount, time, sampler, user, extraCustom, extraCount};
    const auto result = shader::EvaluatePixel({u, v}, values, context);
    if (context.status != LIBERA_OK) return context.status;
    rgba[0] = result.x;
    rgba[1] = result.y;
    rgba[2] = result.z;
    rgba[3] = result.w;
    return LIBERA_OK;
}
} // namespace liberafx::procedural_pixel_detail

extern "C" LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_validate(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, uint32_t* usesTime)
{
    using namespace liberafx::procedural_pixel_detail;
    if (!sizeIsRight(program, rows, rowCount)) return LIBERA_INVALID_ARGUMENT;
    const auto result = check(Program{*program, rows});
    if (result == LIBERA_OK && usesTime) *usesTime = libera_procedural_pixel_uses_time(program, rows, rowCount);
    return result;
}

extern "C" LIBERA_PROCEDURAL_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_uses_time(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount)
{
    using namespace liberafx::procedural_pixel_detail;
    if (!sizeIsRight(program, rows, rowCount)) return 0;
    const auto all = Program{*program, rows};
    return anyStep(all, [&](const Step& step) {
        if (step.operation == number(Op::Time)) return true;
        const auto old = step.operation >= 2000;
        if (step.operation != number(Op::ScrollUv) && !old) return false;
        if (step.inputs[1] >= 0) return true; // computed in the program
        const auto row = static_cast<std::uint32_t>(-1 - step.inputs[1]);
        if (!all.has(row, 1)) return false;
        const auto* b = all.constant(row);
        return old ? b[2] != 0 || b[3] != 0 : b[2] > 0 && (b[0] != 0 || b[1] != 0);
    }) ? 1u : 0u;
}

extern "C" LIBERA_PROCEDURAL_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_row_can_change(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, uint32_t constantRow)
{
    using namespace liberafx::procedural_pixel_detail;
    if (!sizeIsRight(program, rows, rowCount) || constantRow >= program->constantRows) return 0;
    const auto all = Program{*program, rows};
    return anyStep(all, [&](const Step& step) {
        const auto* rule = findRule(step.operation);
        auto found = false;
        const auto good = !rule || !rule->table || tableForm(all, step, [&](std::uint32_t first, std::uint32_t count) {
            found = found || (constantRow >= first && constantRow - first < count);
        });
        return found || !good;
    }) ? 0u : 1u;
}

extern "C" LIBERA_PROCEDURAL_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_particle_rows(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount)
{
    using namespace liberafx::procedural_pixel_detail;
    if (!sizeIsRight(program, rows, rowCount)) return 0;
    const auto all = Program{*program, rows};
    auto needed = 0u;
    anyStep(all, [&](const Step& step) {
        if (step.operation == number(Op::Particle) && step.variant == 0) needed = std::max(needed, 1u);
        if (step.operation != number(Op::ParticleParam) || !all.has(step.table, 3)) return false;
        const auto* how = all.constant(step.table);
        if (how[3] == 2) return false; // 0 everywhere
        if (how[3] != 1) needed = 2; // a Custom slot of its own
        for (auto lane = 0; how[3] == 1 && lane < std::clamp(static_cast<int>(how[2]), 1, 4); ++lane)
        {
            const auto source = how[4 + lane]; // linked: 0-3 standard, 4-7 colour, 8 and up Custom
            if (source >= 8) needed = 2;
            else if (source < 4) needed = std::max(needed, 1u);
        }
        return needed == 2;
    });
    return needed;
}

extern "C" LIBERA_PROCEDURAL_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_has_operation(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, uint32_t operation, uint32_t variant)
{
    using namespace liberafx::procedural_pixel_detail;
    if (!sizeIsRight(program, rows, rowCount)) return 0;
    return anyStep(Program{*program, rows}, [&](const Step& step) {
        return step.operation == operation && (variant == 0xffffffffu || step.variant == variant);
    }) ? 1u : 0u;
}

extern "C" LIBERA_PROCEDURAL_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_bake_lines(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount)
{
    using namespace liberafx::procedural_pixel_detail;
    if (!sizeIsRight(program, rows, rowCount) || program->resolution == 0) return 0;
    const auto all = Program{*program, rows};
    auto work = std::uint64_t{1};
    anyStep(all, [&](const Step& step) {
        work += stepWork(all, step);
        return false;
    });
    const auto lines = kLbBakeWork / (work * program->resolution) / 8 * 8;
    return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(lines, 8, (program->resolution + 7) / 8 * 8));
}

extern "C" LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, float u, float v, double time,
    LiberaProceduralPixelSampleTexture sampler, void* context, float rgba[4])
{
    return libera_procedural_pixel_sample_particle(program, rows, rowCount, u, v, time, sampler, context, nullptr, rgba);
}

extern "C" LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, float u, float v, double time,
    LiberaProceduralPixelSampleTexture sampler, void* context, const LiberaParticleMaterialValues* particle, float rgba[4])
{
    return libera_procedural_pixel_sample_particle_custom(program, rows, rowCount, u, v, time, sampler, context, particle, nullptr, 0, rgba);
}

extern "C" LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle_custom(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, float u, float v, double time,
    LiberaProceduralPixelSampleTexture sampler, void* user, const LiberaParticleMaterialValues* particle, const float* extraCustom,
    uint32_t extraCount, float rgba[4])
{
    const auto validation = libera_procedural_pixel_validate(program, rows, rowCount, nullptr);
    if (validation != LIBERA_OK) return validation;
    if (!rgba || (extraCount && !extraCustom) || !std::isfinite(u) || !std::isfinite(v) || !std::isfinite(time) || std::abs(time) > 1e9)
        return LIBERA_INVALID_ARGUMENT;
    return liberafx::procedural_pixel_detail::interpret(*program, rows, rowCount, u, v, static_cast<float>(time), sampler, user, particle,
        extraCustom, extraCount, rgba);
}
