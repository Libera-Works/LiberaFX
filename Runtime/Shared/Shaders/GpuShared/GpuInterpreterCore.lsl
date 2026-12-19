// The GPU particle register interpreter shared by the simulation (GpuParticle), the Render Graph (GpuRenderGraph)
// and the topology (GpuTopologyCustom, GpuTopologyRender) modules (#225, docs/design/vm-typed-values.md). A packet is
// the 64-byte LGPK header (Instructions[0..3]: instruction count word 3, register words 4, stage 5, constant words 7,
// default-age flag 12, custom attribute stride 13, records-events flag 14, system Seed 15), then 32-byte instructions
// (Instructions[4 + 2n] = op | type << 16, destination word, a, b; [5 + 2n] = c, d, aux, integer), then the constant
// pool (word k = Instructions[4 + 2 * count + k / 4][k % 4]). An operand is 0xffffffff (none) or a word offset
// (bits 0-23) with its value type (bits 24-27) and bit 31 set for a constant. Registers are words, word-major:
// Registers[word * stride + particle], where stride is the kernel's thread bound.
// The importing module declares Instructions and Registers, and imports GpuLayout.generated.lsl (the particle) before this file.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

bool LiberaGpuFiniteParticle(LiberaParticle p)
{
    return LiberaGpuIsFinite(p.positionAge) && LiberaGpuIsFinite(p.velocityLifetime) &&
        LiberaGpuIsFinite(p.color) && LiberaGpuIsFinite(p.sizeRotation);
}

uint LiberaGpuInstructionCount() { return LIBERA_LOAD(Instructions, 0u).w; }

// #290 Finish State (uniforms 64 Is Finishing, 65 Time Since Finish, 66 Progress). time is the effect seconds since
// Finish + 1 while finishing, else 0, so constants nobody filled read "not finishing".
uint4 LiberaGpuFinishUniform(uint aux, float time, float progress)
{
    float value = aux == 64u ? (time > 0.0 ? 1.0 : 0.0) : aux == 65u ? max(time - 1.0, 0.0) : progress;
    return asuint(float4(value, 0.0, 0.0, 0.0));
}

// Value types: 0 float, 1 int, 2 uint, 3 bool, 4..6 two..four float lanes.
uint LiberaGpuLanes(uint type) { return type >= 4u ? type - 2u : 1u; }
uint LiberaGpuOperandType(uint operand) { return (operand >> 24u) & 15u; }

uint LiberaGpuConstantWord(uint k)
{
    uint4 row = LIBERA_LOAD(Instructions, 4u + 2u * LiberaGpuInstructionCount() + (k >> 2u));
    uint lane = k & 3u;
    return lane == 0u ? row.x : lane == 1u ? row.y : lane == 2u ? row.z : row.w;
}

// BEGIN CurveLut (#270 F-Curve tables, docs/design/vm-speed.md "F-Curve tables"; compiled as C++ by
// liberafx_curve_lut_tests): Core's curveLutLookup (Runtime/Core/LbCurveLut.h) and GpuCurveTable.Lookup operation for
// operation. Samples are 8, 16 or 24 bit levels packed low bits first into the constant words from `first`;
// header = (time min, steps per second, unit, bias). The integer interpolation, the integer round to float and the
// multiply by the power-of-two unit are exact, so the only rounding is the final add and a compiler that fuses
// multiply-add gives the same bits.
uint LiberaGpuCurveLutLevel(uint first, uint bits, uint index)
{
    uint bit = index * bits;
    uint offset = bit & 31u;
    uint word = first + (bit >> 5u);
    uint value = LiberaGpuConstantWord(word) >> offset;
    if (offset + bits > 32u) value = value | (LiberaGpuConstantWord(word + 1u) << (32u - offset));
    return value & ((1u << bits) - 1u);
}

// value rounded to the nearest float, ties to even, with integer operations (exact below 2^24); the top bit comes from
// the converted float's exponent, corrected by an integer check, so the conversion's own rounding never matters.
float LiberaGpuCurveLutRound(uint value)
{
    if (value < 16777216u) return float(value);
    int top = int(asuint(float(value)) >> 23u) - 127;
    top = min(top, 31);
    if ((value >> uint(top)) == 0u) top = top - 1;
    uint shift = uint(top - 23);
    uint mantissa = value >> shift;
    uint rest = value - (mantissa << shift);
    uint halfway = 1u << (shift - 1u);
    if (rest > halfway || (rest == halfway && (mantissa & 1u) != 0u)) mantissa = mantissa + 1u;
    return float(mantissa) * asfloat((127u + shift) << 23u);
}

// flags = samples | bits << 16 | steps << 24: with steps, one marker bit per sample follows the levels and a marked
// sample holds its value up to the next sample (a snapped step).
float LiberaGpuCurveLut(float time, float4 header, uint first, uint flags)
{
    uint samples = flags & 0xffffu;
    uint bits = (flags >> 16u) & 0xffu;
    float q = (time - header.x) * header.y;
    q = q >= 0.0 ? q : 0.0;
    float last = float((samples - 1u) * 256u);
    q = q < last ? q : last;
    uint steps = uint(q);
    uint index = min(steps / 256u, samples - 2u);
    uint fraction = steps - index * 256u;
    if ((flags >> 24u) != 0u && fraction < 256u)
    {
        uint markers = first + ((samples * bits + 31u) >> 5u);
        if (((LiberaGpuConstantWord(markers + (index >> 5u)) >> (index & 31u)) & 1u) != 0u) fraction = 0u;
    }
    uint mixed = LiberaGpuCurveLutLevel(first, bits, index) * (256u - fraction) +
        LiberaGpuCurveLutLevel(first, bits, index + 1u) * fraction;
    return header.w + LiberaGpuCurveLutRound(mixed) * header.z;
}
// END CurveLut

uint LiberaGpuOperandWord(uint operand, uint k, uint stride, uint particle)
{
    uint offset = (operand & 0xffffffu) + k;
    if ((operand & 0x80000000u) != 0u) return LiberaGpuConstantWord(offset);
    return LIBERA_LOAD(Registers, offset * stride + particle);
}

// The lanes of an operand (the rest zero); a missing operand is zero.
uint4 LiberaGpuLoadOperand(uint operand, uint stride, uint particle)
{
    uint4 v = uint4(0u, 0u, 0u, 0u);
    if (operand == 0xffffffffu) return v;
    uint lanes = LiberaGpuLanes(LiberaGpuOperandType(operand));
    v.x = LiberaGpuOperandWord(operand, 0u, stride, particle);
    if (lanes > 1u) v.y = LiberaGpuOperandWord(operand, 1u, stride, particle);
    if (lanes > 2u) v.z = LiberaGpuOperandWord(operand, 2u, stride, particle);
    if (lanes > 3u) v.w = LiberaGpuOperandWord(operand, 3u, stride, particle);
    return v;
}

// Each thread reads only the words it wrote itself, so program order is enough (no barrier).
void LiberaGpuStoreResult(uint destination, uint type, uint stride, uint particle, uint4 v)
{
    if (destination == 0xffffffffu) return;
    uint lanes = LiberaGpuLanes(type);
    LIBERA_STORE(Registers, destination * stride + particle, v.x);
    if (lanes > 1u) LIBERA_STORE(Registers, (destination + 1u) * stride + particle, v.y);
    if (lanes > 2u) LIBERA_STORE(Registers, (destination + 2u) * stride + particle, v.z);
    if (lanes > 3u) LIBERA_STORE(Registers, (destination + 3u) * stride + particle, v.w);
}

// A float operand; a scalar widens to every lane of a vector result.
float4 LiberaGpuFloatInput(uint4 bits, uint operand, uint resultType)
{
    float4 v = asfloat(bits);
    return LiberaGpuOperandType(operand) == 0u && resultType >= 4u ? v.xxxx : v;
}

// The attribute slots 0..11 of the fixed particle record (custom attributes are module business).
uint4 LiberaGpuParticleAttribute(LiberaParticle p, uint slot)
{
    if (slot == 0u) return asuint(float4(p.positionAge.xyz, 0.0));
    if (slot == 1u) return asuint(float4(p.velocityLifetime.xyz, 0.0));
    if (slot == 2u) return asuint(p.color);
    if (slot == 3u) return asuint(float4(p.sizeRotation.xy, 0.0, 0.0));
    if (slot == 4u) return asuint(float4(p.sizeRotation.z, 0.0, 0.0, 0.0));
    if (slot == 5u) return asuint(float4(p.positionAge.w, 0.0, 0.0, 0.0));
    if (slot == 6u) return asuint(float4(p.velocityLifetime.w, 0.0, 0.0, 0.0));
    if (slot == 7u) return uint4(p.seedAlive.y != 0u ? 1u : 0u, 0u, 0u, 0u);
    if (slot == 9u) return asuint(float4(p.sizeRotation.w, 0.0, 0.0, 0.0));
    if (slot == 10u) return uint4(p.seedAlive.z, 0u, 0u, 0u);
    if (slot == 11u) return uint4(p.seedAlive.w, 0u, 0u, 0u);
    return uint4(p.seedAlive.x, 0u, 0u, 0u);
}

float LiberaGpuExtendedScalar(uint op, float a, float b, float c, float2 sourceRange, float2 targetRange)
{
    if (op == 19u) return LiberaGpuAbs(a);
    if (op == 20u) return LiberaGpuFloor(a);
    if (op == 21u) return LiberaGpuCeil(a);
    if (op == 22u) return LiberaGpuRound(a);
    if (op == 23u) return LiberaGpuFrac(a);
    if (op == 24u) return LiberaGpuMod(a, b);
    if (op == 25u) return LiberaGpuSign(a);
    if (op == 26u) return LiberaGpuPow(a, b);
    if (op == 27u) return LiberaGpuSqrt(a);
    if (op == 28u) return LiberaGpuExp(a);
    if (op == 29u) return LiberaGpuLog(a);
    if (op == 30u) return LiberaGpuLerp(a, b, c);
    if (op == 31u) return LiberaGpuSmoothstep(a, b, c);
    if (op == 32u) return LiberaGpuRemap(a, sourceRange, targetRange);
    if (op == 48u) return LiberaGpuEase(a, b);
    // #144 Fast math (FSin family): the guarded policy of the float operations above, nonfinite in or out is zero.
    if (op >= 70u && op <= 76u)
    {
        if (!LiberaGpuIsFinite(a) || !LiberaGpuIsFinite(b)) return 0.0;
        float r = 0.0;
        if (op == 70u) r = LiberaMathFSin(a);
        else if (op == 71u) r = LiberaMathFCos(a);
        else if (op == 72u) r = LiberaMathFTan(a);
        else if (op == 73u) r = LiberaMathFExp(a);
        else if (op == 74u) r = a > 0.0 ? LiberaMathFLog(a) : 0.0;
        else if (op == 75u) r = LiberaMathFAtan2(a, b);
        else r = LiberaMathFPow(a, b);
        return LiberaGpuFiniteOrZero(r);
    }
    return LiberaGpuSaturate(a);
}

// LiberaGpuExtendedScalar runs a lane at a time from one call site: four inlined copies of it made FXC (Unity)
// several times slower on every shader that runs programs. Only the lanes the instruction stores are computed; the rest
// read zero. No dynamic index: SM5 cannot write a temporary's lanes that way in a loop.
float LiberaGpuLane(float4 v, uint lane)
{
    return lane == 0u ? v.x : (lane == 1u ? v.y : (lane == 2u ? v.z : v.w));
}
float4 LiberaGpuWithLane(float4 v, uint lane, float value)
{
    return float4(lane == 0u ? value : v.x, lane == 1u ? value : v.y, lane == 2u ? value : v.z, lane == 3u ? value : v.w);
}

// Every operation that only reads its operands (no particle, globals, outputs or textures).
// Returns false for the operations the importing kernel handles itself.
// first = (op | type << 16, destination, a, b), second = (c, d, aux, integer): the operand words.
bool LiberaGpuPureOperation(uint op, uint type, uint4 first, uint4 second,
    uint4 a, uint4 b, uint4 c, uint4 d, inout uint4 result)
{
    uint aux = second.z;
    if ((op >= 3u && op <= 6u) || (op >= 9u && op <= 11u))
    {
        if (type == 1u || type == 2u)
        {
            uint x = a.x;
            uint y = b.x;
            uint z = c.x;
            uint r = 0u;
            if (op == 3u) r = x + y;
            else if (op == 4u) r = x - y;
            else if (op == 5u) r = x * y;
            else if (op == 6u) r = type == 1u ? asuint(LiberaGpuDiv(asint(x), asint(y))) : LiberaGpuDiv(x, y);
            else if (type == 1u)
            {
                if (op == 9u) r = asuint(min(max(asint(x), asint(y)), asint(z)));
                else if (op == 10u) r = asuint(min(asint(x), asint(y)));
                else r = asuint(max(asint(x), asint(y)));
            }
            else if (op == 9u) r = min(max(x, y), z);
            else if (op == 10u) r = min(x, y);
            else r = max(x, y);
            result = uint4(r, 0u, 0u, 0u);
        }
        else
        {
            float4 x = LiberaGpuFloatInput(a, first.z, type);
            float4 y = LiberaGpuFloatInput(b, first.w, type);
            float4 z = float4(0.0, 0.0, 0.0, 0.0);
            if (op == 9u) z = LiberaGpuFloatInput(c, second.x, type);
            float4 r;
            if (op == 3u) r = x + y;
            else if (op == 4u) r = x - y;
            else if (op == 5u) r = x * y;
            else if (op == 6u) r = LiberaGpuDiv(x, y);
            else if (op == 9u) r = min(max(x, y), z);
            else if (op == 10u) r = min(x, y);
            else r = max(x, y);
            result = asuint(r);
        }
    }
    else if (op == 7u) result = asuint(LiberaMathSin4(asfloat(a)));
    else if (op == 8u) result = asuint(LiberaMathCos4(asfloat(a)));
    else if (op == 12u || op == 13u)
    {
        float4 v = asfloat(a);
        uint components = LiberaGpuOperandType(first.z) - 2u;
        if (components < 4u) v.w = 0.0;
        if (components < 3u) v.z = 0.0;
        if (op == 13u) result = asuint(float4(length(v), 0.0, 0.0, 0.0));
        else result = asuint(LiberaGpuNormalize(v));
    }
    else if (op == 14u) result = uint4(a.x, b.x, c.x, d.x);
    else if (op == 15u) result = a.x != 0u ? b : c;
    else if (op == 16u) result = uint4(asuint(LiberaRandomUnit(a.x, b.x, c.x)), 0u, 0u, 0u); // #213: seed, sample, stream
    else if (op == 17u) result = uint4(a[aux], 0u, 0u, 0u);
    else if ((op >= 19u && op <= 32u) || op == 36u || op == 48u || (op >= 70u && op <= 76u))
    {
        if (type == 1u)
        {
            int value = asint(a.x);
            int r = 0;
            if (op == 19u) r = LiberaGpuAbs(value);
            else if (op == 25u) r = LiberaGpuSign(value);
            else r = LiberaGpuMod(value, asint(b.x));
            result = uint4(asuint(r), 0u, 0u, 0u);
        }
        else if (type == 2u)
        {
            uint r = 0u;
            if (op == 19u) r = LiberaGpuAbs(a.x);
            else if (op == 25u) r = LiberaGpuSign(a.x);
            else r = LiberaGpuMod(a.x, b.x);
            result = uint4(r, 0u, 0u, 0u);
        }
        else
        {
            float4 x = asfloat(a);
            float4 y = asfloat(b);
            float4 z = asfloat(c);
            if (op == 24u || op == 26u || op == 30u || op == 31u || op == 48u || op == 75u || op == 76u)
            {
                x = LiberaGpuFloatInput(a, first.z, type);
                y = LiberaGpuFloatInput(b, first.w, type);
                if (op == 30u || op == 31u) z = LiberaGpuFloatInput(c, second.x, type);
            }
            float2 sourceRange = asfloat(b).xy;
            float2 targetRange = asfloat(c).xy;
            float4 r = float4(0.0, 0.0, 0.0, 0.0);
            LIBERA_LOOP for (uint lane = 0u; lane < LiberaGpuLanes(type); ++lane)
                r = LiberaGpuWithLane(r, lane, LiberaGpuExtendedScalar(op, LiberaGpuLane(x, lane), LiberaGpuLane(y, lane),
                    LiberaGpuLane(z, lane), sourceRange, targetRange));
            result = asuint(r);
        }
    }
    else if (op == 33u || op == 35u)
    {
        float4 x = asfloat(a);
        float4 y = asfloat(b);
        uint sourceType = LiberaGpuOperandType(first.z);
        float value = 0.0;
        if (op == 33u)
        {
            if (sourceType == 4u) value = LiberaGpuDot(x.xy, y.xy);
            else if (sourceType == 5u) value = LiberaGpuDot(x.xyz, y.xyz);
            else value = LiberaGpuDot(x, y);
        }
        else
        {
            if (sourceType == 0u) value = LiberaGpuDistance(x.x, y.x);
            else if (sourceType == 4u) value = LiberaGpuDistance(x.xy, y.xy);
            else if (sourceType == 5u) value = LiberaGpuDistance(x.xyz, y.xyz);
            else value = LiberaGpuDistance(x, y);
        }
        result = uint4(asuint(value), 0u, 0u, 0u);
    }
    else if (op == 34u) result = asuint(float4(LiberaGpuCross(asfloat(a).xyz, asfloat(b).xyz), 0.0));
    // #270 Curve table: a = time, d = (time min, steps per second, unit, bias), aux = first sample word in the
    // constant pool, integer = samples | bits << 16 | steps << 24.
    else if (op == 77u) result = uint4(asuint(LiberaGpuCurveLut(asfloat(a.x), asfloat(d), aux, second.w)), 0u, 0u, 0u);
    else if (op == 37u) result = uint4(asuint(LiberaGpuGradientNoise3D(asfloat(a).xyz, b.x)), 0u, 0u, 0u);
    else if (op == 38u) result = uint4(asuint(LiberaGpuFbm(asfloat(a).xyz, b.x, asint(c.x), asfloat(d.x))), 0u, 0u, 0u);
    else if (op == 39u) result = uint4(asuint(LiberaGpuTurbulence(asfloat(a).xyz, b.x, asint(c.x), asfloat(d.x))), 0u, 0u, 0u);
    else if (op == 40u) result = asuint(float4(LiberaGpuCurlNoise(asfloat(a).xyz, b.x, asint(c.x), asfloat(d.x)), 0.0));
    else if (op == 42u) result = uint4(asfloat(a.x) > asfloat(b.x) ? 1u : 0u, 0u, 0u, 0u);
    else if (op == 43u) result = uint4(asfloat(a.x) < asfloat(b.x) ? 1u : 0u, 0u, 0u, 0u);
    // #182 Decompose Transform: a, b, c, d = the matrix rows; aux = output.
    else if (op == 66u) result = asuint(LiberaGpuDecompose(asfloat(a), asfloat(b), asfloat(c), asfloat(d), aux));
    else return false;
    return true;
}
