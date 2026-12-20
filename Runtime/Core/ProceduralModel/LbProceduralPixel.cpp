#include "liberafx/LbProceduralPixel.h"
#include "liberafx/math/LbDeterministicMath.h"
#include "liberafx/procedural/LbProceduralNoise.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace liberafx::procedural_pixel {
using Pixel = std::array<float, 4>;
static auto saturate(float x) -> float { return std::clamp(x, 0.0f, 1.0f); }
static auto smooth(float lo, float hi, float x) -> float
{
    const auto t = hi == lo ? (x >= hi ? 1.0f : 0.0f) : saturate((x - lo) / (hi - lo));
    return t * t * (3 - 2 * t);
}
static auto scalar(float x) -> Pixel { return {x, x, x, x}; }
// The shock-wave ring of builtin:distortion-ring, as LiberaDistortionRing in the Shader SDK module Distortion
// (Runtime/Shared/Shaders/Distortion/Distortion.lsl): the offset direction in the quad's Right / Up basis.
static auto distortionRing(float u, float v, float radius, float width, float& x, float& y) -> void
{
    const auto px = u * 2 - 1, py = 1 - v * 2;
    const auto r = std::sqrt(px * px + py * py);
    const auto w = std::max(width, 0.0001f);
    const auto bump = 1 - smooth(0, w, std::abs(r - radius));
    const auto edge = 1 - smooth(1 - 0.5f * w, 1, r);
    x = r > 0.000001f ? px * (bump * edge / r) : 0;
    y = r > 0.000001f ? py * (bump * edge / r) : 0;
}
static auto fractal(float x, float y, const LiberaProceduralPixelOperation& op, bool ridged) -> float
{
    auto result = 0.0f, weight = 1.0f, total = 0.0f;
    const auto octaves = static_cast<unsigned>(op.values[4]);
    for (auto i = 0u; i < octaves; ++i)
    {
        auto value = procedural_noise::value2(x, y, op.seed + i * 0x9e3779b9u);
        if (ridged)
        {
            value = 1 - std::abs(2 * value - 1);
        }
        result += weight * value;
        total += weight;
        weight *= op.values[5];
        x *= 2;
        y *= 2;
    }
    return result / total;
}
}

extern "C" LIBERA_PROCEDURAL_API uint32_t LIBERA_INTEROP_CALL libera_procedural_pixel_particle_rows(
    const LiberaProceduralPixelOperation* operations, uint32_t count)
{
    auto rows = 0u;
    for (auto index = 0u; operations && index < count; ++index)
    {
        const auto& op = operations[index];
        if (op.kind >= LIBERA_PIXEL_PARTICLE_NORMALIZED_AGE && op.kind <= LIBERA_PIXEL_PARTICLE_SEED) rows = std::max(rows, 1u);
        if (op.kind != LIBERA_PIXEL_PARTICLE_PARAM || op.values[3] == 2) continue; // 2: 0 everywhere
        if (op.values[3] != 1) return 2; // a Custom slot of its own
        const auto width = std::clamp(static_cast<int>(op.values[2]), 1, 4);
        for (auto lane = 0; lane < width; ++lane) // linked: 0-3 standard, 4-7 colour, 8 and up Custom
        {
            if (op.values[4 + lane] >= 8) return 2;
            if (op.values[4 + lane] < 4) rows = 1;
        }
    }
    return rows;
}

extern "C" LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_validate(
    const LiberaProceduralPixelProgram* program, const LiberaProceduralPixelOperation* operations,
    uint32_t count, uint32_t* usesTime)
{
    if (!program || !operations || !usesTime || program->version != LIBERA_PIXEL_VERSION ||
        count == 0 || count > LIBERA_PIXEL_MAX_OPERATIONS || program->operationCount != count ||
        program->outputRegister == 0 || program->outputRegister > count || program->domain > 1)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    uint32_t time = 0;
    for (auto i = 0u; i < count; ++i)
    {
        const auto& op = operations[i];
        if ((op.kind >= LIBERA_PIXEL_PARTICLE_NORMALIZED_AGE && op.kind <= LIBERA_PIXEL_FLIPBOOK_UV ||
             op.kind >= LIBERA_PIXEL_SPRITE_FLIPBOOK && op.kind <= LIBERA_PIXEL_SPRITE_TIME) &&
            program->domain != LIBERA_PIXEL_DOMAIN_MATERIAL)
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        if (op.kind >= LIBERA_PIXEL_KIND_COUNT || op.inputA > i || op.inputB > i)
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        for (auto value : op.values)
        {
            if (!std::isfinite(value) || std::abs(value) > 1000000)
            {
                return LIBERA_NON_FINITE;
            }
        }
        if (op.kind == LIBERA_PIXEL_COMPOSE_VECTOR3 || op.kind == LIBERA_PIXEL_COMPOSE_VECTOR4)
        {
            const auto extra = op.kind == LIBERA_PIXEL_COMPOSE_VECTOR3 ? 1u : 2u;
            for (auto c = 0u; c < extra; ++c)
                if (op.values[c] < 0 || op.values[c] > i || op.values[c] != std::floor(op.values[c]))
                    return LIBERA_INVALID_ARGUMENT;
        }
        if ((op.kind == LIBERA_PIXEL_FRACTAL || op.kind == LIBERA_PIXEL_RIDGED) &&
            (op.values[4] < 1 || op.values[4] > static_cast<float>(LIBERA_PIXEL_MAX_OCTAVES) ||
             op.values[4] != std::floor(op.values[4]) || op.values[5] < 0 || op.values[5] > 1))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        if ((op.kind == LIBERA_PIXEL_CHANNEL && (op.values[0] < 0 || op.values[0] > 3 ||
            op.values[0] != std::floor(op.values[0]))) ||
            (op.kind == LIBERA_PIXEL_SPRITE_FLIPBOOK_UV && op.values[0] != 0 && op.values[0] != 1) ||
            (op.kind == LIBERA_PIXEL_SPRITE_TIME && (op.values[0] < 0 || op.values[0] > 3 || op.values[0] != std::floor(op.values[0]))) ||
            ((op.kind == LIBERA_PIXEL_TEXTURE_SAMPLE || op.kind == LIBERA_PIXEL_SPRITE_FLIPBOOK) && (program->domain != LIBERA_PIXEL_DOMAIN_MATERIAL ||
            op.values[0] < 0 || op.values[0] >= static_cast<float>(LIBERA_PIXEL_MAX_TEXTURES) || op.values[0] != std::floor(op.values[0]))))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        if (op.kind == LIBERA_PIXEL_OUTPUT_CHANNELS)
        {
            if (op.inputA != 0 || op.inputB != 0) return LIBERA_INVALID_ARGUMENT;
            for (auto c = 0u; c < 4; ++c)
                if (op.values[c] != -1 && (op.values[c] < 0 || op.values[c] > i || op.values[c] != std::floor(op.values[c])) ||
                    op.values[4 + c] < 0 || op.values[4 + c] > 3 || op.values[4 + c] != std::floor(op.values[4 + c]))
                    return LIBERA_INVALID_ARGUMENT;
        }
        if (op.kind == LIBERA_PIXEL_DISTORTION_RING && (op.values[0] < 0 || op.values[0] > 2 || op.values[1] <= 0 || op.values[1] > 2))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        if (((op.kind == LIBERA_PIXEL_DEPTH_FADE || op.kind == LIBERA_PIXEL_CAMERA_FADE || op.kind == LIBERA_PIXEL_LOD_FADE) && program->domain != LIBERA_PIXEL_DOMAIN_MATERIAL) ||
            (op.kind == LIBERA_PIXEL_DEPTH_FADE && !(op.values[0] > 0 && op.values[0] <= 100)) ||
            (op.kind == LIBERA_PIXEL_CAMERA_FADE && !(op.values[0] >= 0 && op.values[0] <= 10000 && op.values[1] > 0 && op.values[1] <= 10000)))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        if (op.kind == LIBERA_PIXEL_PARTICLE_PARAM &&
            (op.values[3] < 0 || op.values[3] > 2 || op.values[3] != std::floor(op.values[3]) ||
             op.values[0] < 0 || op.values[0] > 3 || op.values[0] != std::floor(op.values[0]) ||
             op.values[1] < 0 || op.values[1] > 3 || op.values[1] != std::floor(op.values[1]) ||
             op.values[2] < 1 || op.values[2] > 4 || op.values[2] != std::floor(op.values[2]) ||
             op.values[1] + op.values[2] > 4))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        if (op.kind == LIBERA_PIXEL_PARTICLE_PARAM && op.values[3] == 1)
        {
            for (auto c = 0u; c < static_cast<unsigned>(op.values[2]); ++c)
                if (op.values[4 + c] < 0 || op.values[4 + c] >= 1000000 ||
                    op.values[4 + c] != std::floor(op.values[4 + c]) || op.values[8 + c] < 0 || op.values[8 + c] > 3 ||
                    op.values[8 + c] != std::floor(op.values[8 + c])) return LIBERA_INVALID_ARGUMENT;
        }
        if (op.kind == LIBERA_PIXEL_FLIPBOOK_UV &&
            (op.values[0] < 1 || op.values[0] > 64 || op.values[0] != std::floor(op.values[0]) ||
             op.values[1] < 1 || op.values[1] > 64 || op.values[1] != std::floor(op.values[1]) ||
             op.values[0] * op.values[1] > 4096 || (op.values[2] != 0 && op.values[2] != 1) ||
             op.values[3] < 0 || op.values[3] >= op.values[0] * op.values[1] || op.values[3] != std::floor(op.values[3])))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        if (op.kind == LIBERA_PIXEL_TIME ||
            ((op.kind >= LIBERA_PIXEL_VALUE_NOISE && op.kind <= LIBERA_PIXEL_CURL) &&
             (op.values[2] != 0 || op.values[3] != 0)))
        {
            time = 1;
        }
    }
    *usesTime = time;
    return LIBERA_OK;
}

static auto evaluateRange(
    const LiberaProceduralPixelProgram* program, const LiberaProceduralPixelOperation* operations,
    uint32_t limitCount, float u, float v, double time, LiberaProceduralPixelSampleTexture sampler,
    void* context, const LiberaParticleMaterialValues* particle, const float* extraCustom, uint32_t extraCount, int depth,
    std::array<liberafx::procedural_pixel::Pixel, LIBERA_PIXEL_MAX_OPERATIONS + 1>& registers) -> LiberaResult
{
    using namespace liberafx::procedural_pixel;
    namespace noise = liberafx::procedural_noise;
    registers[0] = {u, v, 0, 1};
    for (auto i = 0u; i < limitCount; ++i)
    {
        const auto& op = operations[i];
        const auto& a = registers[op.inputA];
        const auto& b = registers[op.inputB];
        const auto* p = op.values;
        auto result = a;
        const auto x = static_cast<float>(a[0] * p[0] + time * p[2]);
        const auto y = static_cast<float>(a[1] * p[1] + time * p[3]);
        switch (op.kind)
        {
        case LIBERA_PIXEL_UV: result = registers[0]; break;
        case LIBERA_PIXEL_CONSTANT: result = {p[0], p[1], p[2], p[3]}; break;
        case LIBERA_PIXEL_TIME: result = scalar(static_cast<float>(time)); break;
        case LIBERA_PIXEL_COMPOSE_VECTOR2: result = {a[0], b[0], 0, 0}; break;
        case LIBERA_PIXEL_COMPOSE_VECTOR3:
        case LIBERA_PIXEL_COMPOSE_VECTOR4:
            result = {a[0], b[0], registers[static_cast<uint32_t>(p[0])][0],
                op.kind == LIBERA_PIXEL_COMPOSE_VECTOR4 ? registers[static_cast<uint32_t>(p[1])][0] : 0};
            break;
        case LIBERA_PIXEL_PARTICLE_NORMALIZED_AGE:
        case LIBERA_PIXEL_PARTICLE_AGE:
        case LIBERA_PIXEL_PARTICLE_LIFE:
        case LIBERA_PIXEL_PARTICLE_SEED:
            result = scalar(particle ? particle->standard[op.kind - LIBERA_PIXEL_PARTICLE_NORMALIZED_AGE] : 0);
            break;
        case LIBERA_PIXEL_PARTICLE_COLOR:
            result = particle ? Pixel{particle->color[0], particle->color[1], particle->color[2], particle->color[3]} : Pixel{};
            break;
        case LIBERA_PIXEL_PARTICLE_PARAM:
        {
            result = {};
            if (particle && p[3] != 2)
            {
                const auto offset = static_cast<unsigned>(p[0]) * 4 + static_cast<unsigned>(p[1]);
                const auto width = static_cast<unsigned>(p[2]);
                for (auto c = 0u; c < 4; ++c)
                {
                    if (width != 1 && c >= width) continue;
                    const auto component = width == 1 ? 0 : c;
                    if (p[3] == 1)
                    {
                        const auto channel = static_cast<unsigned>(p[4 + component]);
                        result[c] = channel < 4 ? particle->standard[channel] : channel < 8
                            ? particle->color[channel - 4] : channel < 24 ? particle->custom[channel - 8]
                            : extraCustom && channel - 24 < extraCount ? extraCustom[channel - 24] : 0;
                        if (channel >= 8 && p[8 + component] != 0)
                        {
                            std::uint32_t bits = 0; std::memcpy(&bits, &result[c], sizeof(bits));
                            if (p[8 + component] == 1) { std::int32_t signedBits = 0; std::memcpy(&signedBits, &bits, sizeof(bits)); result[c] = static_cast<float>(signedBits); }
                            else result[c] = p[8 + component] == 2 ? static_cast<float>(bits) : bits != 0 ? 1.0f : 0.0f;
                        }
                    }
                    else result[c] = particle->custom[offset + component];
                }
            }
            break;
        }
        case LIBERA_PIXEL_FLIPBOOK_UV:
        {
            // Phase is measured in frames: Time * FPS or NormalizedAge * frame count.
            const auto cells = p[0] * p[1];
            const auto frame = std::floor(b[0]) + p[3];
            const auto cell = p[2] != 0 ? frame - std::floor(frame / cells) * cells : std::clamp(frame, 0.0f, cells - 1);
            const auto row = std::floor(cell / p[0]);
            result = {(a[0] + cell - row * p[0]) / p[0], (a[1] + row) / p[1], a[2], a[3]};
            break;
        }
        // No sprite data here: a cell is the whole texture, the flipbook values are zero (sprite-materials.md).
        case LIBERA_PIXEL_SPRITE_FLIPBOOK_UV:
            result = {std::clamp(a[0], 0.0f, 1.0f), std::clamp(a[1], 0.0f, 1.0f), a[2], a[3]};
            break;
        case LIBERA_PIXEL_SPRITE_TIME: result = scalar(0); break;
        // No scene here: the depth and the camera count as far (soft-particles.md), so nothing fades.
        case LIBERA_PIXEL_DEPTH_FADE:
        case LIBERA_PIXEL_CAMERA_FADE: result = scalar(1); break;
        case LIBERA_PIXEL_LOD_FADE: result = {1, 1, 0, 0}; break; // fully shown, not switching
        case LIBERA_PIXEL_OUTPUT_CHANNELS:
            for (auto c = 0u; c < 4; ++c)
                result[c] = p[c] < 0 ? p[8 + c] : registers[static_cast<uint32_t>(p[c])][static_cast<uint32_t>(p[4 + c])];
            break;
        case LIBERA_PIXEL_DISTORTION_RING:
        {
            // The quad's Right / Up basis in its UV directions (v grows against Up): (x, -y).
            float ringX = 0, ringY = 0;
            distortionRing(a[0], a[1], p[0], p[1], ringX, ringY);
            result = {ringX * p[2], -ringY * p[2], 0, 0};
            break;
        }
        case LIBERA_PIXEL_TRANSFORM_UV:
        {
            const auto angle = p[4] * 0.0174532925199433f;
            const auto sx = (a[0] - p[5]) * p[0], sy = (a[1] - p[6]) * p[1];
            result = {liberafx::math::deterministic::cos(angle) * sx - liberafx::math::deterministic::sin(angle) * sy + p[5] + p[2],
                liberafx::math::deterministic::sin(angle) * sx + liberafx::math::deterministic::cos(angle) * sy + p[6] + p[3], a[2], a[3]};
            break;
        }
        case LIBERA_PIXEL_LINEAR: result = scalar(a[0] * p[0] + a[1] * p[1] + p[2]); break;
        case LIBERA_PIXEL_RADIAL: result = scalar(liberafx::math::deterministic::hypot(a[0] - p[0], a[1] - p[1]) * p[2]); break;
        case LIBERA_PIXEL_RING: result = scalar(1 - smooth(p[3], p[3] + std::max(p[4], 1e-6f),
            std::abs(liberafx::math::deterministic::hypot(a[0] - p[0], a[1] - p[1]) - p[2]))); break;
        case LIBERA_PIXEL_STRIPES: result = scalar(.5f + .5f * liberafx::math::deterministic::sin((a[0] * p[0] + a[1] * p[1] + p[2]) * 6.28318530718f)); break;
        case LIBERA_PIXEL_CHECKER: result = scalar(std::fmod(std::abs(std::floor(a[0] * p[0]) + std::floor(a[1] * p[1])), 2)); break;
        case LIBERA_PIXEL_VALUE_NOISE: result = scalar(noise::value2(x, y, op.seed)); break;
        case LIBERA_PIXEL_GRADIENT_NOISE: result = scalar(noise::gradient2(x, y, op.seed)); break;
        case LIBERA_PIXEL_CELLULAR: result = scalar(noise::cellular2(x, y, op.seed, false)); break;
        case LIBERA_PIXEL_CELL_EDGES: result = scalar(noise::cellular2(x, y, op.seed, true)); break;
        case LIBERA_PIXEL_FRACTAL: result = scalar(fractal(x, y, op, false)); break;
        case LIBERA_PIXEL_RIDGED: result = scalar(fractal(x, y, op, true)); break;
        case LIBERA_PIXEL_CURL:
        {
            constexpr float e = .01f;
            result = {(noise::value2(x, y + e, op.seed) - noise::value2(x, y - e, op.seed)) / (2 * e),
                -(noise::value2(x + e, y, op.seed) - noise::value2(x - e, y, op.seed)) / (2 * e), 0, 1};
            break;
        }
        case LIBERA_PIXEL_WARP_UV: result = {a[0] + (b[0] - p[1]) * p[0], a[1] + (b[1] - p[1]) * p[0], a[2], a[3]}; break;
        case LIBERA_PIXEL_CHANNEL: result = scalar(a[static_cast<unsigned>(p[0])]); break;
        case LIBERA_PIXEL_ALPHA_MASK: result[3] = a[3] * b[0]; break;
        case LIBERA_PIXEL_TEXTURE_SAMPLE:
        case LIBERA_PIXEL_SPRITE_FLIPBOOK:
        {
            if (!sampler)
            {
                return LIBERA_INVALID_ARGUMENT;
            }
            const auto spriteUv = op.kind == LIBERA_PIXEL_SPRITE_FLIPBOOK;
            const auto status = sampler(context, static_cast<unsigned>(p[0]), spriteUv ? std::clamp(a[0], 0.0f, 1.0f) : a[0],
                spriteUv ? std::clamp(a[1], 0.0f, 1.0f) : a[1], result.data());
            if (status != LIBERA_OK)
            {
                return status;
            }
            break;
        }
        case LIBERA_PIXEL_NORMAL_MAP:
        {
            const auto strength = p[0];
            const auto eps = std::clamp(p[1] > 0.0f ? p[1] : 0.005f, 1e-4f, 0.25f);
            const auto flipY = p[2] >= 0.5f;
            auto sampleHeight = [&](float su, float sv, float& outHeight) -> LiberaResult
            {
                if (op.inputA == 0 || depth >= 1)
                {
                    outHeight = op.inputA == 0 ? su : a[0];
                    return LIBERA_OK;
                }
                std::array<Pixel, LIBERA_PIXEL_MAX_OPERATIONS + 1> subRegs{};
                const auto st = evaluateRange(program, operations, op.inputA, su, sv, time, sampler, context, particle, extraCustom, extraCount, depth + 1, subRegs);
                if (st != LIBERA_OK) return st;
                outHeight = subRegs[op.inputA][0];
                return LIBERA_OK;
            };
            float hL = 0, hR = 0, hD = 0, hU = 0;
            LiberaResult st;
            if ((st = sampleHeight(u - eps, v, hL)) != LIBERA_OK ||
                (st = sampleHeight(u + eps, v, hR)) != LIBERA_OK ||
                (st = sampleHeight(u, v - eps, hD)) != LIBERA_OK ||
                (st = sampleHeight(u, v + eps, hU)) != LIBERA_OK)
            {
                return st;
            }
            const auto dx = (hR - hL) * strength;
            const auto dy = (hU - hD) * strength;
            const auto nx = -dx;
            const auto ny = flipY ? dy : -dy;
            const auto nz = 1.0f;
            const auto invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
            result = {nx * invLen * 0.5f + 0.5f, ny * invLen * 0.5f + 0.5f, nz * invLen * 0.5f + 0.5f, 1.0f};
            break;
        }
        default:
            for (auto c = 0u; c < 4; ++c)
            {
                switch (op.kind)
                {
                case LIBERA_PIXEL_ADD: result[c] = a[c] + b[c]; break;
                case LIBERA_PIXEL_MULTIPLY: result[c] = a[c] * b[c]; break;
                case LIBERA_PIXEL_SUBTRACT: result[c] = a[c] - b[c]; break;
                case LIBERA_PIXEL_MIN: result[c] = std::min(a[c], b[c]); break;
                case LIBERA_PIXEL_MAX: result[c] = std::max(a[c], b[c]); break;
                case LIBERA_PIXEL_LERP: result[c] = a[c] + (b[c] - a[c]) * p[0]; break;
                case LIBERA_PIXEL_POWER: result[c] = liberafx::math::deterministic::pow(std::max(a[c], 1e-6f), std::clamp(p[0], -32.0f, 32.0f)); break;
                case LIBERA_PIXEL_SATURATE: result[c] = saturate(a[c]); break;
                case LIBERA_PIXEL_INVERT: result[c] = 1 - a[c]; break;
                case LIBERA_PIXEL_SMOOTHSTEP: result[c] = smooth(p[0], p[1], a[c]); break;
                case LIBERA_PIXEL_COLOR_RAMP: result[c] = p[c] + (p[c + 4] - p[c]) * smooth(p[8], p[9], a[0]); break;
                default: break;
                }
            }
            break;
        }
        for (const auto value : result)
        {
            if (!std::isfinite(value) || std::abs(value) > 1e20f)
            {
                return LIBERA_NON_FINITE;
            }
        }
        registers[i + 1] = result;
    }
    return LIBERA_OK;
}

extern "C" LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample(
    const LiberaProceduralPixelProgram* program, const LiberaProceduralPixelOperation* operations,
    uint32_t count, float u, float v, double time, LiberaProceduralPixelSampleTexture sampler,
    void* context, float rgba[4])
{
    return libera_procedural_pixel_sample_particle(program, operations, count, u, v, time, sampler, context, nullptr, rgba);
}

extern "C" LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle(
    const LiberaProceduralPixelProgram* program, const LiberaProceduralPixelOperation* operations,
    uint32_t count, float u, float v, double time, LiberaProceduralPixelSampleTexture sampler,
    void* context, const LiberaParticleMaterialValues* particle, float rgba[4])
{
    return libera_procedural_pixel_sample_particle_custom(program, operations, count, u, v, time, sampler, context, particle, nullptr, 0, rgba);
}

extern "C" LIBERA_PROCEDURAL_API LiberaResult LIBERA_INTEROP_CALL libera_procedural_pixel_sample_particle_custom(
    const LiberaProceduralPixelProgram* program, const LiberaProceduralPixelOperation* operations,
    uint32_t count, float u, float v, double time, LiberaProceduralPixelSampleTexture sampler,
    void* context, const LiberaParticleMaterialValues* particle, const float* extraCustom, uint32_t extraCount, float rgba[4])
{
    using namespace liberafx::procedural_pixel;
    uint32_t usesTime = 0;
    const auto validation = libera_procedural_pixel_validate(program, operations, count, &usesTime);
    if (validation != LIBERA_OK)
    {
        return validation;
    }
    if (!rgba || (extraCount && !extraCustom) || !std::isfinite(u) || !std::isfinite(v) || !std::isfinite(time) || std::abs(time) > 1e9)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    std::array<Pixel, LIBERA_PIXEL_MAX_OPERATIONS + 1> registers{};
    const auto status = evaluateRange(program, operations, count, u, v, time, sampler, context, particle, extraCustom, extraCount, 0, registers);
    if (status != LIBERA_OK)
    {
        return status;
    }
    std::copy(registers[program->outputRegister].begin(), registers[program->outputRegister].end(), rgba);
    return LIBERA_OK;
}
