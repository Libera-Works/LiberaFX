// The pixel program of a Procedural Texture or Material (LbPixelProgram.h) on the CPU: the check of a program, and the C
// functions. LbPixelInterpreter.cpp runs it.
#include "../Math/LbFloatPolicy.h"
#include "LbPixelInterpreter.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Procedural/LbPixelProgram.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstring>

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
constexpr std::uint8_t kLbA = 1, kLbB = 2, kLbD = 8, kLbAB = 3, kLbABC = 7, kLbABCD = 15;
constexpr auto number(Op operation) -> std::uint32_t { return static_cast<std::uint32_t>(operation); }
using Fused = procedural::FusedPixelOperation;
using Shared = procedural::SharedPixelOperation;
constexpr auto number(Shared operation) -> std::uint32_t { return static_cast<std::uint32_t>(operation); }
constexpr auto number(Fused operation) -> std::uint32_t { return static_cast<std::uint32_t>(operation); }
constexpr Rule kLbRules[] = {
    // The GPU's instructions, on four lanes.
    {number(Shared::Add), kLbAB, 0, 0, false, false}, {number(Shared::Subtract), kLbAB, 0, 0, false, false}, {number(Shared::Multiply), kLbAB, 0, 0, false, false},
    {number(Shared::Divide), kLbAB, 0, 0, false, false}, {number(Shared::Sin), kLbA, 0, 0, false, false}, {number(Shared::Cos), kLbA, 0, 0, false, false},
    {number(Shared::Clamp), kLbABC, 0, 0, false, false}, {number(Shared::Min), kLbAB, 0, 0, false, false}, {number(Shared::Max), kLbAB, 0, 0, false, false},
    {number(Shared::Abs), kLbA, 0, 0, false, false}, {number(Shared::Floor), kLbA, 0, 0, false, false}, {number(Shared::Ceil), kLbA, 0, 0, false, false},
    {number(Shared::Round), kLbA, 0, 0, false, false}, {number(Shared::Frac), kLbA, 0, 0, false, false}, {number(Shared::Mod), kLbAB, 0, 0, false, false},
    {number(Shared::Sign), kLbA, 0, 0, false, false}, {number(Shared::Power), kLbAB, 0, 0, false, false}, {number(Shared::Sqrt), kLbA, 0, 0, false, false},
    {number(Shared::Exp), kLbA, 0, 0, false, false}, {number(Shared::Log), kLbA, 0, 0, false, false}, {number(Shared::Lerp), kLbABC, 0, 0, false, false},
    {number(Shared::Smoothstep), kLbABC, 0, 0, false, false}, {number(Shared::Saturate), kLbA, 0, 0, false, false}, {number(Shared::GreaterThan), kLbAB, 0, 0, false, false},
    {number(Shared::Less), kLbAB, 0, 0, false, false},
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
    {number(Op::Tiles), kLbABC, 0, 4, false, false}, {number(Op::Shape), kLbABC, 0, 1, false, false},
    {number(Op::Edge), kLbABC, 0, 6, false, false}, {number(Op::PolarUv), kLbABC, 0, 2, false, false},
    {number(Op::ExposureCompensation), kLbAB, 0, 0, false, true},
    {number(Op::Lines), kLbA, 0, 1, true, false}, {number(Op::Fresnel), kLbB, kLbA, 1, false, true},
    {number(Op::SurfaceNormal), 0, kLbA, 1, false, true}, {number(Op::BendNormal), kLbA, 0, 1, false, true},
    {number(Op::LastPicture), kLbA, 0, 0, false, false},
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
        header.blend <= LIBERA_PROCEDURAL_BLEND_MASKED && (header.flags & ~(LIBERA_PROCEDURAL_DOUBLE_SIDED | LIBERA_PROCEDURAL_IGNORES_FOG)) == 0 && within(header.emission, 0, 64) &&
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
    case Op::Lines:
    {
        if (!whole(first[0], 1, procedural::kPixelMaximumLineCells) || !(first[1] > 0) || first[1] > 2 ||
            !whole(first[2], 1, procedural::kPixelMaximumLinePieces) || !whole(first[3], 0, procedural::kPixelMaximumRows * 4)) return false;
        const auto cells = static_cast<std::uint32_t>(first[0]), pieces = static_cast<std::uint32_t>(first[2]), entries = static_cast<std::uint32_t>(first[3]);
        const auto cellRows = (cells * cells + 1) / 2, entryRows = (entries + 3) / 4, all = 1 + cellRows + entryRows + pieces * 3;
        if (!program.has(t, all)) return false;
        const auto* cell = first + 4;
        for (auto n = 0u; n < cells * cells; ++n)
            if (!whole(cell[n * 2], 0, first[3]) || !whole(cell[n * 2 + 1], 0, first[3] - cell[n * 2])) return false;
        const auto* entry = cell + std::size_t{cellRows} * 4;
        for (auto n = 0u; n < entries; ++n)
            if (!whole(entry[n], 0, first[2] * 2 - 1)) return false;
        const auto* piece = entry + std::size_t{entryRows} * 4;
        for (auto n = 0u; n < pieces; ++n, piece += 12)
            if (!within(piece[8], 0, 1000) || !within(piece[9], 0, 1000) || !whole(piece[10], 0, 3) || !whole(piece[11], 0, 3) ||
                (step.variant == 1 && (piece[4] < 0 || piece[5] < 0))) return false;
        visit(t, all);
        return true;
    }
    default: return true; // Normal From Heights: values only
    }
}

// The values an operation can have in a constant row. The shader limits all of them; a file with others is broken.
auto valuesAreRight(const Program& program, const Step& step) -> bool
{
    const auto constant = [&](int input) { return step.inputs[input] < 0 ? program.constant(static_cast<std::uint32_t>(-1 - step.inputs[input])) : nullptr; };
    const auto *a = constant(0), *b = constant(1), *c = constant(2);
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
    case Op::SpriteFlipbook: return b && whole(b[0], 0, procedural::kPixelTextureSlots - 1) && whole(b[1], 0, 7);
    case Op::LastPicture:
        return a && whole(a[0], -procedural::kPixelMaximumRepeatOffset, procedural::kPixelMaximumRepeatOffset) && whole(a[1], -procedural::kPixelMaximumRepeatOffset, procedural::kPixelMaximumRepeatOffset);
    case Op::Swizzle: return b && whole(b[0], 0, 3) && whole(b[1], 0, 3) && whole(b[2], 0, 3) && whole(b[3], 0, 3);
    case Op::DepthFade: return b && b[0] > 0 && b[0] <= 100;
    case Op::Fresnel: return !b || within(b[0], 0.01f, 100);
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

// `repeats`: a step of a repeated picture, the only place where Last Picture may stand.
auto check(const Program& program, bool repeats = false) -> LiberaResult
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
            (rule->material && header.kind != LIBERA_PROCEDURAL_KIND_MATERIAL) ||
            (step.operation == number(Op::LastPicture) && !repeats) ||
            (step.operation == number(Op::Lines) && header.kind != LIBERA_PROCEDURAL_KIND_TEXTURE)) return LIBERA_INVALID_ARGUMENT;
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
    if (step.operation == number(Op::Lines))
    {
        // A piece is about a plain step. A band is as wide as the picture, so the fullest line of cells counts.
        const auto* first = program.constant(step.table);
        const auto cells = static_cast<std::uint32_t>(first[0]);
        auto most = 0.0f;
        for (auto y = 0u; y < cells; ++y)
        {
            auto pieces = 0.0f;
            for (auto x = 0u; x < cells; ++x) pieces += first[4 + (y * cells + x) * 2 + 1];
            most = std::max(most, pieces);
        }
        return 1 + static_cast<std::uint64_t>(most / static_cast<float>(cells));
    }
    if (step.operation != number(Op::Noise) && step.operation != number(Op::Curl)) return 1;
    const auto shape = step.inputs[2];
    constexpr auto most = 16.0f;
    const auto octaves = static_cast<std::uint64_t>(shape < 0 && program.has(static_cast<std::uint32_t>(-1 - shape), 1)
        ? std::clamp(program.constant(static_cast<std::uint32_t>(-1 - shape))[0], 1.0f, most) : most);
    if (step.operation == number(Op::Curl)) return 8 * octaves;
    // The kinds of PixelNoise.lsl: 4 to 7 search cells, 8 is Gabor, from 9 on octaves are added.
    return step.variant >= 9 ? 2 * octaves : step.variant == 8 ? 22 : step.variant >= 4 ? 8 : 2;
}
// The work of one dispatch, pixels times plain steps: some tens of milliseconds on a slow GPU, far below the two seconds
// after which Windows resets the driver.
constexpr auto kLbBakeWork = std::uint64_t{1} << 27;
} // namespace liberafx::procedural_pixel_detail

extern "C" LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_validate(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, uint32_t* usesTime)
{
    using namespace liberafx::procedural_pixel_detail;
    if (!sizeIsRight(program, rows, rowCount)) return LIBERA_INVALID_ARGUMENT;
    const auto result = check(Program{*program, rows});
    if (result == LIBERA_OK && usesTime) *usesTime = libera_procedural_pixel_uses_time(program, rows, rowCount);
    return result;
}

extern "C" LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_uses_time(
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

extern "C" LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_row_can_change(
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

extern "C" LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_particle_rows(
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

extern "C" LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_has_operation(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, uint32_t operation, uint32_t variant)
{
    using namespace liberafx::procedural_pixel_detail;
    if (!sizeIsRight(program, rows, rowCount)) return 0;
    return anyStep(Program{*program, rows}, [&](const Step& step) {
        return step.operation == operation && (variant == 0xffffffffu || step.variant == variant);
    }) ? 1u : 0u;
}

extern "C" LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_bake_lines(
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

extern "C" LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, float u, float v, double time,
    LiberaProceduralPixelSampleTexture sampler, void* context, float rgba[4])
{
    return libera_procedural_pixel_sample_particle(program, rows, rowCount, u, v, time, sampler, context, nullptr, rgba);
}

extern "C" LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, float u, float v, double time,
    LiberaProceduralPixelSampleTexture sampler, void* context, const LiberaParticleMaterialValues* particle, float rgba[4])
{
    return libera_procedural_pixel_sample_particle_custom(program, rows, rowCount, u, v, time, sampler, context, particle, nullptr, 0, rgba);
}

extern "C" LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle_custom(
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

extern "C" LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_draw_lines(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, double time, uint32_t firstLine,
    uint32_t lineCount, LiberaProceduralPixelSampleTexture sampler, void* user, float* rgba)
{
    return libera_procedural_pixel_draw_sized_lines(program, rows, rowCount, time, program ? program->resolution : 0,
        program ? program->resolution : 0, firstLine, lineCount, sampler, user, nullptr, rgba);
}

extern "C" LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_draw_sized_lines(
    const LiberaProceduralPixelProgram* program, const float* rows, uint32_t rowCount, double time, uint32_t width, uint32_t height, uint32_t firstLine,
    uint32_t lineCount, LiberaProceduralPixelSampleTexture sampler, void* user, const LiberaParticleMaterialValues* particle, float* rgba)
{
    const auto validation = libera_procedural_pixel_validate(program, rows, rowCount, nullptr);
    if (validation != LIBERA_OK) return validation;
    if (!rgba || firstLine > height || lineCount > height - firstLine || !std::isfinite(time) || std::abs(time) > 1e9) return LIBERA_INVALID_ARGUMENT;
    for (auto y = firstLine; y < firstLine + lineCount; ++y)
        for (auto x = 0u; x < width; ++x, rgba += 4)
        {
            const auto result = liberafx::procedural_pixel_detail::interpret(*program, rows, rowCount, (static_cast<float>(x) + .5f) / static_cast<float>(width),
                (static_cast<float>(y) + .5f) / static_cast<float>(height), static_cast<float>(time), sampler, user, particle, nullptr, 0, rgba);
            if (result != LIBERA_OK) return result;
        }
    return LIBERA_OK;
}

extern "C" LIBERA_INTEROP_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_repeat_cells(uint32_t size, uint32_t sixFold)
{
    if (size < 4 || size > liberafx::procedural::kPixelMaximumRepeatSize) return 0;
    // Ring n of a twelfth has n / 2 + 1 cells.
    return sixFold ? (size + 2) * (size + 2) / 4 : size * size;
}

extern "C" LIBERA_INTEROP_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_repeat(
    const LiberaProceduralPixelProgram* start, const float* startRows, uint32_t startRowCount, const LiberaProceduralPixelProgram* next, const float* nextRows,
    uint32_t nextRowCount, uint32_t size, uint32_t sixFold, uint32_t keepsStart, uint32_t steps, uint32_t threads, float* rgba, uint64_t capacity, uint32_t* outSteps)
{
    using namespace liberafx::procedural_pixel_detail;
    const auto cells = libera_procedural_pixel_repeat_cells(size, sixFold);
    if (!cells || sixFold > 1 || keepsStart > 1 || (sixFold && !keepsStart) || steps > liberafx::procedural::kPixelMaximumRepeatSteps || !rgba ||
        capacity < cells || !outSteps || !sizeIsRight(start, startRows, startRowCount) || !sizeIsRight(next, nextRows, nextRowCount) ||
        start->kind != LIBERA_PROCEDURAL_KIND_TEXTURE || next->kind != LIBERA_PROCEDURAL_KIND_TEXTURE) return LIBERA_INVALID_ARGUMENT;
    auto result = check(Program{*start, startRows});
    if (result == LIBERA_OK) result = check(Program{*next, nextRows}, true);
    if (result != LIBERA_OK) return result;
    return repeat(*start, startRows, startRowCount, *next, nextRows, nextRowCount, size, sixFold != 0, keepsStart != 0, steps, threads, rgba, *outSteps);
}
