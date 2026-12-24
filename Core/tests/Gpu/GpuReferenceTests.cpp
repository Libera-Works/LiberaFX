// #291 (docs/design/shared-contracts.md section 4): libera_gpu_pure_operation runs the GPU interpreter's own shader
// source compiled into liberafx_native. The guarded policy (zero for a non-finite or out-of-domain value), the fast math
// (LiberaMath.lsl, the bits of Core's fast functions), the noise (the CPU noise nodes' twin) and Decompose Transform.
#include "liberafx/LiberaFX.h"
#include "../../Source/Math/LbFastMath.h"
#include "../../Source/Fields/LbFieldNoise.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

static int failures = 0;

static void require(bool condition, const char* what)
{
    if (condition) return;
    ++failures;
    std::printf("FAILED: %s\n", what);
}

static auto bitsOf(float value) -> uint32_t
{
    auto bits = uint32_t{};
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

static auto floatOf(uint32_t bits) -> float
{
    auto value = 0.0f;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

// Operand references: word offset k (unused here) with the value type in bits 24-27 (0 float, 1 int, 2 uint,
// 4..6 two..four float lanes).
static auto ref(uint32_t operandType, uint32_t k) -> uint32_t { return operandType << 24u | k; }

struct Call
{
    uint32_t op = 0, type = 0, aux = 0;
    uint32_t types[4]{};
    float a[4]{}, b[4]{}, c[4]{}, d[4]{};
    uint32_t words[4][4]{};
    bool rawWords = false;
};

static auto run(const Call& call, float out[4]) -> LiberaResult
{
    const uint32_t instruction[8] = {call.op | call.type << 16u, 0u, ref(call.types[0], 0u), ref(call.types[1], 4u),
        ref(call.types[2], 8u), ref(call.types[3], 12u), call.aux, 0u};
    uint32_t operands[16]{};
    const float* lanes[4] = {call.a, call.b, call.c, call.d};
    for (auto operand = 0u; operand < 4u; ++operand)
        for (auto lane = 0u; lane < 4u; ++lane)
            operands[operand * 4u + lane] = call.rawWords ? call.words[operand][lane] : bitsOf(lanes[operand][lane]);
    uint32_t result[4]{};
    const auto status = libera_gpu_pure_operation(instruction, operands, nullptr, 0u, result);
    for (auto lane = 0u; lane < 4u; ++lane) out[lane] = floatOf(result[lane]);
    return status;
}

static auto scalar(uint32_t op, float a, float b = 0.0f, float c = 0.0f) -> float
{
    Call call{};
    call.op = op;
    call.a[0] = a;
    call.b[0] = b;
    call.c[0] = c;
    float out[4]{};
    require(run(call, out) == LIBERA_OK, "a scalar operation runs");
    return out[0];
}

int main()
{
    const auto infinity = std::numeric_limits<float>::infinity();
    require(scalar(36u, 1.5f) == 1.0f && scalar(36u, -0.25f) == 0.0f && scalar(36u, infinity) == 0.0f, "Saturate");
    require(scalar(27u, -1.0f) == 0.0f && scalar(27u, 4.0f) == 2.0f, "Sqrt guards a negative input");
    require(scalar(26u, -2.0f, 0.5f) == 0.0f && scalar(26u, 0.0f, 0.0f) == 1.0f && scalar(26u, -2.0f, 3.0f) == -8.0f, "Pow domain");
    require(scalar(24u, 5.5f, 2.0f) == 1.5f && scalar(24u, 1.0f, 0.0f) == 0.0f, "Mod and its zero guard");
    require(scalar(6u, 3.0f, 0.0f) == 0.0f, "Div by zero is zero");
    require(scalar(30u, 2.0f, 6.0f, 0.25f) == 3.0f, "Lerp");
    require(scalar(22u, 2.5f) == 3.0f && scalar(22u, 3.5f) == 4.0f && scalar(22u, -2.5f) == -3.0f, "Round takes a half away from 0");
    require(scalar(48u, 0.0f, 9.0f) == 0.0f && scalar(48u, 1.0f, 9.0f) == 1.0f, "Ease ends");
    for (const auto x : {0.25f, -3.0f, 100.0f, 1.0e30f})
    {
        require(bitsOf(scalar(70u, x)) == bitsOf(liberafx::math::fast::sin(x)), "FSin gives Core's fast sine bits");
        require(bitsOf(scalar(74u, std::fabs(x))) == bitsOf(liberafx::math::fast::log(std::fabs(x))), "FLog gives Core's bits");
    }
    require(scalar(70u, infinity) == 0.0f, "Fast math: a non-finite input is zero");

    // Dot and Cross of Float3 operands.
    Call dot{};
    dot.op = 33u;
    dot.types[0] = dot.types[1] = 5u;
    float a[4] = {1, 2, 3, 0}, b[4] = {4, 5, 6, 0};
    std::memcpy(dot.a, a, sizeof a);
    std::memcpy(dot.b, b, sizeof b);
    float out[4]{};
    require(run(dot, out) == LIBERA_OK && out[0] == 32.0f, "Dot of Float3");
    Call cross = dot;
    cross.op = 34u;
    cross.type = 5u;
    require(run(cross, out) == LIBERA_OK && out[0] == -3.0f && out[1] == 6.0f && out[2] == -3.0f, "Cross of Float3");

    // Curl Noise: a = position, b = seed (uint), c = octaves (int), d = gain; the CPU noise node's twin.
    for (const auto seed : {0u, 7u, 0xffffffffu})
    {
        Call curl{};
        curl.op = 40u;
        curl.type = 5u;
        curl.types[0] = 5u;
        curl.types[1] = 2u;
        curl.types[2] = 1u;
        curl.rawWords = true;
        const float p[3] = {0.23f, 0.41f, -0.67f};
        for (auto lane = 0u; lane < 3u; ++lane) curl.words[0][lane] = bitsOf(p[lane]);
        curl.words[1][0] = seed;
        curl.words[2][0] = 3u;
        curl.words[3][0] = bitsOf(0.5f);
        require(run(curl, out) == LIBERA_OK, "Curl Noise runs");
        const auto cpu = liberafx::world_field::noise::curl({p[0], p[1], p[2]}, seed, 3, 0.5f);
        require(std::fabs(out[0] - cpu[0]) < 1e-6f && std::fabs(out[1] - cpu[1]) < 1e-6f && std::fabs(out[2] - cpu[2]) < 1e-6f,
            "Curl Noise is the CPU node's");
    }

    // Decompose Transform: a translation with a uniform scale of 2; aux selects position, rotation, scale, valid, quaternion.
    Call decompose{};
    decompose.op = 66u;
    decompose.type = 6u;
    for (auto& t : decompose.types) t = 6u;
    const float rows[4][4] = {{2, 0, 0, 1}, {0, 2, 0, 2}, {0, 0, 2, -3}, {0, 0, 0, 1}};
    std::memcpy(decompose.a, rows[0], sizeof rows[0]);
    std::memcpy(decompose.b, rows[1], sizeof rows[1]);
    std::memcpy(decompose.c, rows[2], sizeof rows[2]);
    std::memcpy(decompose.d, rows[3], sizeof rows[3]);
    decompose.aux = 0u;
    require(run(decompose, out) == LIBERA_OK && out[0] == 1.0f && out[1] == 2.0f && out[2] == -3.0f, "Decompose position");
    decompose.aux = 2u;
    require(run(decompose, out) == LIBERA_OK && out[0] == 2.0f && out[1] == 2.0f && out[2] == 2.0f, "Decompose scale");
    decompose.aux = 3u;
    require(run(decompose, out) == LIBERA_OK && out[0] == 1.0f, "Decompose valid");
    decompose.aux = 4u;
    require(run(decompose, out) == LIBERA_OK && out[3] == 1.0f && out[0] == 0.0f, "Decompose quaternion (identity)");

    Call readAttribute{};
    readAttribute.op = 1u;
    require(run(readAttribute, out) == LIBERA_INVALID_ARGUMENT, "an operation that reads the particle is refused");

    if (failures != 0) return 1;
    std::printf("GPU reference operations passed.\n");
    return 0;
}
