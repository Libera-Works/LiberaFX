// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
// LiberaGpuNAME is the GPU VM's rule for errors around the formula: 0 for an input that is not allowed.
// Portable Libera shader source: see docs/design/shader-sdk.md.

bool LiberaFinite(float x) { return (asuint(x) & 0x7f800000u) != 0x7f800000u; }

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
    return LiberaFinite(x) && LiberaFinite(low) && LiberaFinite(high) && low != high && abs(high - low) <= 8.0e37 ? LiberaFormulaSmoothstep(x, low, high) : 0.0;
}

float LiberaFormulaSaturate(float x) { return x > 0.0 ? (x < 1.0 ? x : 1.0) : 0.0; }
float LiberaGpuSaturate(float x)
{
    return LiberaFinite(x) ? LiberaFormulaSaturate(x) : 0.0;
}
