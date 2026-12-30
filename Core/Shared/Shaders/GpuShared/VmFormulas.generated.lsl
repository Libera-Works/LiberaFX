// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
// LiberaGpuNAME is the GPU VM's rule for errors around the formula: 0 for an input that is not allowed and for a result that is not finite.
// Portable Libera shader source: see docs/design/shader-sdk.md.

bool LiberaFinite(float x) { return (asuint(x) & 0x7f800000u) != 0x7f800000u; }
bool LiberaFinite(float3 v) { return LiberaFinite(v.x) && LiberaFinite(v.y) && LiberaFinite(v.z); }
bool LiberaFinite(float4 v) { return LiberaFinite(v.x) && LiberaFinite(v.y) && LiberaFinite(v.z) && LiberaFinite(v.w); }

float LiberaFormulaAdd(float x, float y) { return x + y; }

float LiberaFormulaSub(float x, float y) { return x - y; }

float LiberaFormulaMul(float x, float y) { return x * y; }

float LiberaFormulaDiv(float x, float y) { return x / y; }

float LiberaFormulaAbs(float x) { return abs(x); }
float LiberaGpuAbs(float x)
{
    return LiberaFinite(x) ? LiberaFormulaAbs(x) : 0.0;
}

float LiberaFormulaSign(float x) { return (x > 0.0 ? 1.0 : 0.0) - (x < 0.0 ? 1.0 : 0.0); }
float LiberaGpuSign(float x)
{
    return LiberaFinite(x) ? LiberaFormulaSign(x) : 0.0;
}

float LiberaFormulaFloor(float x, float size) { return floor(x / size) * size; }
float LiberaGpuFloor(float x)
{
    float size = 1.0;
    float value = LiberaFinite(x) && size != 0.0 ? LiberaFormulaFloor(x, size) : 0.0;
    return LiberaFinite(value) ? value : 0.0;
}

float LiberaFormulaRound(float x)
{
    float whole = trunc(x);
    float rest = x - whole;
    return whole + trunc(rest + rest);
}
float LiberaGpuRound(float x)
{
    return LiberaFinite(x) ? LiberaFormulaRound(x) : 0.0;
}

float LiberaFormulaSqrt(float x) { return sqrt(x); }
float LiberaGpuSqrt(float x)
{
    return LiberaFinite(x) && x >= 0.0 ? LiberaFormulaSqrt(x) : 0.0;
}

float LiberaFormulaMin(float x, float y) { return y < x ? y : x; }
float LiberaGpuMin(float x, float y)
{
    return LiberaFinite(x) && LiberaFinite(y) ? LiberaFormulaMin(x, y) : 0.0;
}

float LiberaFormulaMax(float x, float y) { return x < y ? y : x; }
float LiberaGpuMax(float x, float y)
{
    return LiberaFinite(x) && LiberaFinite(y) ? LiberaFormulaMax(x, y) : 0.0;
}

float LiberaFormulaClamp(float x, float low, float high)
{
    x = low < x ? x : low;
    return high < x ? high : x;
}
float LiberaGpuClamp(float x, float low, float high)
{
    return LiberaFinite(x) && LiberaFinite(low) && LiberaFinite(high) ? LiberaFormulaClamp(x, low, high) : 0.0;
}

float LiberaFormulaLerp(float x, float y, float t) { return x * (1.0 - t) + y * t; }
float LiberaGpuLerp(float x, float y, float t)
{
    float value = LiberaFinite(x) && LiberaFinite(y) && LiberaFinite(t) ? LiberaFormulaLerp(x, y, t) : 0.0;
    return LiberaFinite(value) ? value : 0.0;
}

float LiberaFormulaFrac(float x) { return x - floor(x); }
float LiberaGpuFrac(float x)
{
    return LiberaFinite(x) ? LiberaFormulaFrac(x) : 0.0;
}

float LiberaFormulaCeil(float x) { return ceil(x); }
float LiberaGpuCeil(float x)
{
    return LiberaFinite(x) ? LiberaFormulaCeil(x) : 0.0;
}

float LiberaFormulaSmoothstep(float x, float low, float high)
{
    float t = (x - low) / (high - low);
    t = t > 0.0 ? (t < 1.0 ? t : 1.0) : 0.0;
    return t * t * (3.0 - 2.0 * t);
}
float LiberaGpuSmoothstep(float low, float high, float x)
{
    return LiberaFinite(low) && LiberaFinite(high) && LiberaFinite(x) && low != high && abs(high - low) <= 8.0e37 ? LiberaFormulaSmoothstep(x, low, high) : 0.0;
}

float LiberaFormulaEaseSpeeds(float t, float start, float end)
{
    t = t > 0.0 ? (t < 1.0 ? t : 1.0) : 0.0;
    float rest = 1.0 - t;
    return t * t * (3.0 - 2.0 * t) + start * (t * rest * rest) - end * (t * t * rest);
}
float LiberaGpuEaseSpeeds(float t, float start, float end)
{
    float value = LiberaFinite(t) && LiberaFinite(start) && LiberaFinite(end) ? LiberaFormulaEaseSpeeds(t, start, end) : 0.0;
    return LiberaFinite(value) ? value : 0.0;
}

float LiberaFormulaSaturate(float x) { return x > 0.0 ? (x < 1.0 ? x : 1.0) : 0.0; }
float LiberaGpuSaturate(float x)
{
    return LiberaFinite(x) ? LiberaFormulaSaturate(x) : 0.0;
}

float LiberaFormulaDot(float4 x, float4 y) { return dot(x, y); }
float LiberaGpuDot(float4 x, float4 y)
{
    float value = LiberaFinite(x) && LiberaFinite(y) ? LiberaFormulaDot(x, y) : 0.0;
    return LiberaFinite(value) ? value : 0.0;
}

float3 LiberaFormulaCross(float3 x, float3 y) { return cross(x, y); }
float3 LiberaGpuCross(float3 x, float3 y)
{
    float3 value = LiberaFinite(x) && LiberaFinite(y) ? LiberaFormulaCross(x, y) : float3(0.0, 0.0, 0.0);
    return LiberaFinite(value) ? value : float3(0.0, 0.0, 0.0);
}

float LiberaFormulaLength(float4 v)
{
    float size = max(max(abs(v.x), abs(v.y)), max(abs(v.z), abs(v.w)));
    float4 part = v / (size > 0.0 ? size : 1.0);
    return size * sqrt(dot(part, part));
}
float LiberaGpuLength(float4 v)
{
    float value = LiberaFinite(v) ? LiberaFormulaLength(v) : 0.0;
    return LiberaFinite(value) ? value : 0.0;
}

float4 LiberaFormulaNormalize(float4 v)
{
    float size = max(max(abs(v.x), abs(v.y)), max(abs(v.z), abs(v.w)));
    float4 part = v / (size > 0.0 ? size : 1.0);
    float root = sqrt(dot(part, part));
    return part / (root > 0.0 ? root : 1.0);
}
float4 LiberaGpuNormalize(float4 v)
{
    return LiberaFinite(v) ? LiberaFormulaNormalize(v) : float4(0.0, 0.0, 0.0, 0.0);
}

float LiberaFormulaMod(float x, float y)
{
    uint size = asuint(x) & 0x7fffffffu;
    uint by = asuint(y) & 0x7fffffffu;
    if (size < by) return x;
    int exponent = int(size >> 23u);
    int last = int(by >> 23u);
    uint rest = size & 0x007fffffu;
    uint divisor = by & 0x007fffffu;
    if (exponent > 0) rest = rest | 0x00800000u;
    else exponent = 1;
    if (last > 0) divisor = divisor | 0x00800000u;
    else last = 1;
    rest = rest % divisor;
    LIBERA_LOOP for (int left = exponent - last; left > 0 && rest != 0u; left = left - 8)
        rest = (rest << uint(left < 8 ? left : 8)) % divisor;
    int power = last - 150;
    int part = power / 2;
    float value = float(rest) * asfloat(uint(part + 127) << 23u) * asfloat(uint(power - part + 127) << 23u);
    return (asuint(x) & 0x80000000u) != 0u ? -value : value;
}
float LiberaGpuMod(float x, float y)
{
    return LiberaFinite(x) && LiberaFinite(y) && y != 0.0 ? LiberaFormulaMod(x, y) : 0.0;
}

float LiberaFormulaSin(float x) { return LiberaMathSin(x); }
float LiberaGpuSin(float x)
{
    return LiberaFinite(x) ? LiberaFormulaSin(x) : 0.0;
}

float LiberaFormulaCos(float x) { return LiberaMathCos(x); }
float LiberaGpuCos(float x)
{
    return LiberaFinite(x) ? LiberaFormulaCos(x) : 0.0;
}

float LiberaFormulaExp(float x) { return LiberaMathExp(x); }
float LiberaGpuExp(float x)
{
    float value = LiberaFinite(x) ? LiberaFormulaExp(x) : 0.0;
    return LiberaFinite(value) ? value : 0.0;
}

float LiberaFormulaLog(float x) { return LiberaMathLog(x); }
float LiberaGpuLog(float x)
{
    return LiberaFinite(x) && x > 0.0 ? LiberaFormulaLog(x) : 0.0;
}

float LiberaFormulaPow(float x, float y) { return LiberaMathPow(x, y); }
float LiberaGpuPow(float x, float y)
{
    float value = LiberaFinite(x) && LiberaFinite(y) ? LiberaFormulaPow(x, y) : 0.0;
    return LiberaFinite(value) ? value : 0.0;
}

float LiberaFormulaEase(float t, float type)
{
    float x = t;
    x = clamp(x, 0.0, 1.0);
    float kind = LiberaFormulaRound(type);
    kind = clamp(kind, 0.0, 32.0);
    int k = int(kind);
    float pi = 3.14159265358979323846;
    bool first = x < 0.5;
    float back = -2.0 * x + 2.0;
    if (k == 0 || k == 32) return x;
    if (k == 31) return x * x * (3.0 - 2.0 * x);
    if (k == 2) return LiberaMathSin((x * pi) * 0.5);
    if (k < 4)
    {
        float wave = LiberaMathCos(k == 1 ? (x * pi) * 0.5 : pi * x);
        return k == 1 ? 1.0 - wave : -(wave - 1.0) * 0.5;
    }
    if (k < 16)
    {
        int power = k < 7 ? 2 : (k < 10 ? 3 : (k < 13 ? 4 : 5));
        int side = k - (power * 3 - 2);
        float base = side == 0 ? x : (side == 1 ? 1.0 - x : (first ? x : back));
        float value = base * base;
        float size = 2.0;
        if (power > 2) { value = value * base; size = 4.0; }
        if (power > 3) { value = value * base; size = 8.0; }
        if (power > 4) { value = value * base; size = 16.0; }
        return side == 0 ? value : (side == 1 ? 1.0 - value : (first ? size * value : 1.0 - value * 0.5));
    }
    if (k < 19 || (k > 24 && k < 28))
    {
        if (x == 0.0 || x == 1.0) return x;
        int side = k < 19 ? k - 16 : k - 25;
        float value = LiberaMathPow(2.0, side == 0 ? 10.0 * x - 10.0 : (side == 1 ? -10.0 * x : (first ? 20.0 * x - 10.0 : -20.0 * x + 10.0)));
        if (k < 19) return side == 0 ? value : (side == 1 ? 1.0 - value : (first ? value * 0.5 : (2.0 - value) * 0.5));
        float turn = (2.0 * pi) / 3.0;
        float halfTurn = (2.0 * pi) / 4.5;
        value = value * LiberaMathSin(side == 0 ? (x * 10.0 - 10.75) * turn : (side == 1 ? (x * 10.0 - 0.75) * turn : (20.0 * x - 11.125) * halfTurn));
        return side == 0 ? -value : (side == 1 ? value + 1.0 : (first ? -value * 0.5 : value * 0.5 + 1.0));
    }
    if (k < 22)
    {
        // The square root of 1 - b * b, from the distance 1 - b: a float keeps all its digits near the end of the circle.
        float rest = k == 19 ? 1.0 - x : (k == 20 ? x : (first ? 1.0 - 2.0 * x : 2.0 * x - 1.0));
        float root = sqrt(rest * (2.0 - rest));
        return k == 19 ? 1.0 - root : (k == 20 ? root : (first ? (1.0 - root) * 0.5 : (root + 1.0) * 0.5));
    }
    if (k < 25)
    {
        float over = 1.70158;
        float more = over * 1.525;
        float base = k == 23 ? x - 1.0 : (first ? 2.0 * x : 2.0 * x - 2.0);
        if (k == 22) return (over + 1.0) * x * x * x - over * x * x;
        if (k == 23) return 1.0 + (over + 1.0) * (base * base * base) + over * (base * base);
        return first ? ((base * base) * ((more + 1.0) * 2.0 * x - more)) * 0.5
            : ((base * base) * ((more + 1.0) * (x * 2.0 - 2.0) + more) + 2.0) * 0.5;
    }
    float place = k == 28 ? 1.0 - x : (k == 29 ? x : (first ? 1.0 - 2.0 * x : 2.0 * x - 1.0));
    float rise = 0.0;
    if (place >= 2.5 / 2.75) { place = place - 2.625 / 2.75; rise = 0.984375; }
    else if (place >= 2.0 / 2.75) { place = place - 2.25 / 2.75; rise = 0.9375; }
    else if (place >= 1.0 / 2.75) { place = place - 1.5 / 2.75; rise = 0.75; }
    float value = 7.5625 * place * place + rise;
    return k == 28 ? 1.0 - value : (k == 29 ? value : (first ? (1.0 - value) * 0.5 : (1.0 + value) * 0.5));
}
float LiberaGpuEase(float t, float type)
{
    return LiberaFinite(t) && LiberaFinite(type) ? LiberaFormulaEase(t, type) : 0.0;
}

float LiberaFormulaRemap(float x, float low, float high, float toLow, float toHigh) { return toLow + (x - low) / (high - low) * (toHigh - toLow); }
float LiberaGpuRemap(float x, float2 lowToHigh, float2 toLowToToHigh)
{
    float low = lowToHigh.x;
    float high = lowToHigh.y;
    float toLow = toLowToToHigh.x;
    float toHigh = toLowToToHigh.y;
    float value = LiberaFinite(x) && LiberaFinite(low) && LiberaFinite(high) && LiberaFinite(toLow) && LiberaFinite(toHigh) && low != high ? LiberaFormulaRemap(x, low, high, toLow, toHigh) : 0.0;
    return LiberaFinite(value) ? value : 0.0;
}

float LiberaFormulaMad(float x, float y, float z) { return x * y + z; }
float LiberaGpuMad(float x, float y, float z)
{
    float value = LiberaFinite(x) && LiberaFinite(y) && LiberaFinite(z) ? LiberaFormulaMad(x, y, z) : 0.0;
    return LiberaFinite(value) ? value : 0.0;
}
