// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
// LiberaGpuNAME is the GPU VM's rule for errors around the formula: 0 for an input that is not allowed and for a result that is not finite.
// Portable Libera shader source: see docs/design/shader-sdk.md.

bool LiberaFinite(float x) { return (asuint(x) & 0x7f800000u) != 0x7f800000u; }
bool LiberaFinite(float3 v) { return LiberaFinite(v.x) && LiberaFinite(v.y) && LiberaFinite(v.z); }
bool LiberaFinite(float4 v) { return LiberaFinite(v.x) && LiberaFinite(v.y) && LiberaFinite(v.z) && LiberaFinite(v.w); }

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
