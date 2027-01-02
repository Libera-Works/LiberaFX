// One form of the pixel interpreter as C++: the including file defines LIBERA_PIXEL_FORM, the namespace it gets, and
// LIBERA_PIXEL_ARRAY, the size of its array of registers or 0 (PixelInterpreter.lsl).
namespace LIBERA_PIXEL_FORM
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
#define LIBERA_CONST(name) kConst##name
#define kConstLocalTime context.time
#define kConstStepCount context.program.stepCount
#define kConstResultInput context.program.output
#define LIBERA_PIXEL_SIZE(uv) splatfloat2(1.0f / static_cast<float>(context.program.resolution))
#define LIBERA_PIXEL_SLOPE(uv) float4{1.0f, 0.0f, 0.0f, 1.0f} // as acrossX and acrossY below: along U, and along V
#define LIBERA_INSERT(name) LIBERA_INSERT_##name
#define LIBERA_INSERT_registers
#define LIBERA_INSERT_customRead                                                                                       \
    inline float ParticleCustomRead(ParticleMaterialValues particle, uint channel, uint kind, const PixelContext& context) \
    {                                                                                                                  \
        if (channel < 16u) return ParticleCustomDecode(ParticleMaterialBuiltinCustom(particle, channel), kind);        \
        return channel - 16u < context.extraCount ? ParticleCustomDecode(context.extraCustom[channel - 16u], kind) : 0.0f; \
    }
// The caller has the textures, so there can be more of them than an engine binds: an editor shows such a material too.
#define LIBERA_INSERT_pixelTexture                                                                                     \
    inline float2 PixelTextureSize(uint, PixelContext&) { return {}; }                                                 \
    inline float4 PixelTexture(uint slot, float2 uv, float4, PixelContext& context) { return samplePicture(context, slot, uv); }
// No sprite data here: a cell is the whole texture (sprite-materials.md).
#define LIBERA_INSERT_spriteCell                                                                                       \
    inline float2 ParticleSpriteCellUv(float2 uv, float4) { return {saturate(uv.x), saturate(uv.y)}; }                           \
    inline float4 ParticleSpriteCellSlope(float4 slope, float4) { return slope; }
#define LIBERA_PARTICLE_CUSTOM_READ(particle, channel, kind) ParticleCustomRead(particle, channel, kind, context)
#include "LbPixelShader.generated.inl"
#undef LIBERA_DECLARATIONS
#undef LIBERA_LOOP
#undef LIBERA_UNROLL
#undef LIBERA_SPLAT4
#undef LIBERA_CONTEXT_PARAMS
#undef LIBERA_CONTEXT_ARGS
#undef LIBERA_LOAD
#undef LIBERA_CONST
#undef kConstLocalTime
#undef kConstStepCount
#undef kConstResultInput
#undef LIBERA_PIXEL_REGISTERS
#undef LIBERA_PIXEL_READ
#undef LIBERA_PIXEL_WRITE
#undef LIBERA_PIXEL_INPUT
#undef LIBERA_PIXEL_SIZE
#undef LIBERA_PIXEL_SLOPE
#undef LIBERA_INSERT
#undef LIBERA_INSERT_registers
#undef LIBERA_INSERT_customRead
#undef LIBERA_INSERT_pixelTexture
#undef LIBERA_INSERT_spriteCell
#undef LIBERA_PARTICLE_CUSTOM_READ
// One pixel, without checking the program (LbPixelInterpreter.h).
inline auto run(const LiberaProceduralPixelProgram& program, const float* rows, std::uint32_t rowCount, float u, float v, float time,
    LiberaProceduralPixelSampleTexture sampler, void* user, const LiberaParticleMaterialValues* particle, const float* extraCustom,
    std::uint32_t extraCount, float rgba[4]) -> LiberaResult
{
    auto values = ParticleMaterialValues{};
    if (particle)
    {
        const auto four = [](const float* from) { return float4{from[0], from[1], from[2], from[3]}; };
        values.standard = four(particle->standard);
        values.color = four(particle->color);
        values.custom0 = four(particle->custom);
        values.custom1 = four(particle->custom + 4);
        values.custom2 = four(particle->custom + 8);
        values.custom3 = four(particle->custom + 12);
    }
    // No scene here: its depth and the camera count as far, so nothing fades (soft-particles.md).
    values.view = {65504.0f, 65504.0f, 0.0f, 0.0f};
    // The surface is a ball that fills the picture; there is none around it (#410).
    const auto across = u * 2.0f - 1.0f, up = 1.0f - v * 2.0f, height = 1.0f - across * across - up * up;
    if (height > 0.0f)
    {
        const auto front = std::sqrt(height);
        values.normal = {across, up, front};
        values.acrossX = {2.0f, 0.0f, -2.0f * across / front};
        values.acrossY = {0.0f, -2.0f, 2.0f * up / front};
    }
    values.toward = {0.0f, 0.0f, 1.0f};
    // One looks at it along LIBERA's Z (#490).
    values.axisX = {1.0f, 0.0f, 0.0f};
    values.axisY = {0.0f, 1.0f, 0.0f};
    values.axisZ = {0.0f, 0.0f, -1.0f};
    values.cameraX = values.axisX;
    values.cameraY = values.axisY;
    values.cameraZ = {0.0f, 0.0f, 1.0f};
    auto context = PixelContext{program, rows, rowCount, time, sampler, user, extraCustom, extraCount};
    const auto result = EvaluatePixel({u, v}, values, context);
    if (context.status != LIBERA_OK) return context.status;
    rgba[0] = result.x;
    rgba[1] = result.y;
    rgba[2] = result.z;
    rgba[3] = result.w;
    return LIBERA_OK;
}
} // namespace LIBERA_PIXEL_FORM
#undef LIBERA_PIXEL_FORM
#undef LIBERA_PIXEL_ARRAY
