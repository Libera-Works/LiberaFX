// GPU particle math support (stable ABI: the CPU interpreter and the editor preview
// compute the same values; Converter/Gpu.Tests holds the canonical references).
// Original engine-neutral algorithms, no bindings. Imported by the GPU particle modules, after Random.lsl and
// VmFormulas.generated.lsl, which has the operations that the CPU VM shares (#395).
// Portable Libera shader source: see docs/design/shader-sdk.md.

bool LiberaGpuIsFinite(float a) { return (asuint(a) & 0x7f800000u) != 0x7f800000u; }
bool LiberaGpuIsFinite(float2 a) { return LiberaGpuIsFinite(a.x) && LiberaGpuIsFinite(a.y); }
bool LiberaGpuIsFinite(float3 a) { return LiberaGpuIsFinite(a.x) && LiberaGpuIsFinite(a.y) && LiberaGpuIsFinite(a.z); }
bool LiberaGpuIsFinite(float4 a) { return LiberaGpuIsFinite(a.x) && LiberaGpuIsFinite(a.y) && LiberaGpuIsFinite(a.z) && LiberaGpuIsFinite(a.w); }
float LiberaGpuFiniteOrZero(float a) { return LiberaGpuIsFinite(a) ? a : 0.0; }
// A sum or product that is too large stays infinite: these run too often for a test of their result.
float4 LiberaGpuAdd(float4 a, float4 b) { return float4(LiberaFormulaAdd(a.x, b.x), LiberaFormulaAdd(a.y, b.y), LiberaFormulaAdd(a.z, b.z), LiberaFormulaAdd(a.w, b.w)); }
float4 LiberaGpuSub(float4 a, float4 b) { return float4(LiberaFormulaSub(a.x, b.x), LiberaFormulaSub(a.y, b.y), LiberaFormulaSub(a.z, b.z), LiberaFormulaSub(a.w, b.w)); }
float4 LiberaGpuMul(float4 a, float4 b) { return float4(LiberaFormulaMul(a.x, b.x), LiberaFormulaMul(a.y, b.y), LiberaFormulaMul(a.z, b.z), LiberaFormulaMul(a.w, b.w)); }
int LiberaGpuDiv(int a, int b) { if (b == 0) return 0; if (a == (-2147483647 - 1) && b == -1) return (-2147483647 - 1); return a / b; }
uint LiberaGpuDiv(uint a, uint b) { return b == 0u ? 0u : a / b; }
// #562: a graphics card may give a quotient that is a whole number as the number just below it (180 / 30 = 5.9999995), and Floor
// or Frac after it is then wrong by one.
float LiberaGpuDiv(float a, float b)
{
    if (b == 0.0) return 0.0;
    float quotient = LiberaFormulaDiv(a, b);
    float whole = round(quotient);
    return whole * b == a ? whole : quotient;
}
float2 LiberaGpuDiv(float2 a, float2 b) { return float2(LiberaGpuDiv(a.x, b.x), LiberaGpuDiv(a.y, b.y)); }
float3 LiberaGpuDiv(float3 a, float3 b) { return float3(LiberaGpuDiv(a.x, b.x), LiberaGpuDiv(a.y, b.y), LiberaGpuDiv(a.z, b.z)); }
float4 LiberaGpuDiv(float4 a, float4 b) { return float4(LiberaGpuDiv(a.x, b.x), LiberaGpuDiv(a.y, b.y), LiberaGpuDiv(a.z, b.z), LiberaGpuDiv(a.w, b.w)); }
int LiberaGpuAbs(int a) { return a == (-2147483647 - 1) ? a : abs(a); }
uint LiberaGpuAbs(uint a) { return a; }
int LiberaGpuSign(int a) { return a > 0 ? 1 : (a < 0 ? -1 : 0); }
uint LiberaGpuSign(uint a) { return a > 0u ? 1u : 0u; }
// The interpreter runs these four lanes at once.
float4 LiberaGpuMin(float4 a, float4 b) { return float4(LiberaGpuMin(a.x, b.x), LiberaGpuMin(a.y, b.y), LiberaGpuMin(a.z, b.z), LiberaGpuMin(a.w, b.w)); }
float4 LiberaGpuMax(float4 a, float4 b) { return float4(LiberaGpuMax(a.x, b.x), LiberaGpuMax(a.y, b.y), LiberaGpuMax(a.z, b.z), LiberaGpuMax(a.w, b.w)); }
float4 LiberaGpuClamp(float4 a, float4 low, float4 high)
{
    return float4(LiberaGpuClamp(a.x, low.x, high.x), LiberaGpuClamp(a.y, low.y, high.y), LiberaGpuClamp(a.z, low.z, high.z), LiberaGpuClamp(a.w, low.w, high.w));
}
float4 LiberaGpuMad(float4 a, float4 b, float4 c)
{
    return float4(LiberaGpuMad(a.x, b.x, c.x), LiberaGpuMad(a.y, b.y, c.y), LiberaGpuMad(a.z, b.z, c.z), LiberaGpuMad(a.w, b.w, c.w));
}
int LiberaGpuMod(int a, int b) { if (b == 0 || (a == (-2147483647 - 1) && b == -1)) return 0; return a % b; }
uint LiberaGpuMod(uint a, uint b) { return b == 0u ? 0u : a % b; }

// #182 Decompose Transform (interpreter opcode 66): the CPU Decompose Transform (Core/Source/Math/LbTypedRotation.cpp
// decompose, then quaternionFromEuler) on a matrix given as its rows (column vectors, translation in w). The columns are
// scaled by a power of two, each must be longer than 2^-20 of the longest, the axes orthogonal within 2^-12 and the
// determinant +-1; a reflection goes onto the X scale; the angles must rebuild the matrix. selector: 0 position,
// 1 rotation (degrees: X roll, Y pitch, Z yaw), 2 quaternion (x, y, z, w), 3 scale, 4 valid. A failure reads zero
// (the quaternion identity). The tools read this function compiled into Core (libera_gpu_pure_operation, #291).
float LiberaGpuWrapDegrees(float radians)
{
    float degrees = radians * 57.29577951308232;
    return degrees >= 180.0 ? degrees - 360.0 : degrees;
}
float4 LiberaGpuQuaternionMultiply(float4 a, float4 b)
{
    return float4(((a.w * b.x + a.x * b.w) + a.y * b.z) - a.z * b.y,
        ((a.w * b.y - a.x * b.z) + a.y * b.w) + a.z * b.x,
        ((a.w * b.z + a.x * b.y) - a.y * b.x) + a.z * b.w,
        ((a.w * b.w - a.x * b.x) - a.y * b.y) - a.z * b.z);
}
float4 LiberaGpuDecompose(float4 row0, float4 row1, float4 row2, float4 row3, uint selector)
{
    float4 failure = selector == 4u ? float4(0.0, 0.0, 0.0, 1.0) : float4(0.0, 0.0, 0.0, 0.0);
    if (!LiberaGpuIsFinite(row0) || !LiberaGpuIsFinite(row1) || !LiberaGpuIsFinite(row2) ||
        row3.x != 0.0 || row3.y != 0.0 || row3.z != 0.0 || row3.w != 1.0) return failure;
    float3 c0 = float3(row0.x, row1.x, row2.x);
    float3 c1 = float3(row0.y, row1.y, row2.y);
    float3 c2 = float3(row0.z, row1.z, row2.z);
    float largest = max(max(max(abs(c0.x), abs(c0.y)), max(abs(c0.z), abs(c1.x))),
        max(max(abs(c1.y), abs(c1.z)), max(max(abs(c2.x), abs(c2.y)), abs(c2.z))));
    uint bits = (asuint(largest) >> 23u) & 0xffu;
    if (bits == 0u) return failure;
    // largest = m * 2^exponent with m in [0.5, 1) (frexp); scaling by powers of two is exact.
    int exponent = int(bits) - 126;
    float down = asfloat(uint(clamp(127 - exponent, 1, 254)) << 23u);
    float up = asfloat(uint(clamp(127 + exponent, 1, 254)) << 23u);
    c0 = c0 * down;
    c1 = c1 * down;
    c2 = c2 * down;
    float m0 = sqrt((c0.x * c0.x + c0.y * c0.y) + c0.z * c0.z);
    float m1 = sqrt((c1.x * c1.x + c1.y * c1.y) + c1.z * c1.z);
    float m2 = sqrt((c2.x * c2.x + c2.y * c2.y) + c2.z * c2.z);
    float shortest = (1.0 / 1048576.0) * max(max(m0, m1), m2);
    if (!(m0 > shortest) || !(m1 > shortest) || !(m2 > shortest)) return failure;
    float3 a0 = c0 / m0;
    float3 a1 = c1 / m1;
    float3 a2 = c2 / m2;
    float shear = 1.0 / 4096.0;
    if (abs((a0.x * a1.x + a0.y * a1.y) + a0.z * a1.z) > shear || abs((a0.x * a2.x + a0.y * a2.y) + a0.z * a2.z) > shear ||
        abs((a1.x * a2.x + a1.y * a2.y) + a1.z * a2.z) > shear) return failure;
    float determinant = (a0.x * (a1.y * a2.z - a2.y * a1.z) - a1.x * (a0.y * a2.z - a2.y * a0.z)) +
        a2.x * (a0.y * a1.z - a1.y * a0.z);
    if (abs(abs(determinant) - 1.0) > 4.0 * shear) return failure;
    if (determinant < 0.0)
    {
        m0 = -m0;
        a0 = -a0;
    }
    float sinPitch = clamp(a0.z, -1.0, 1.0);
    float cosPitch = sqrt(a0.x * a0.x + a0.y * a0.y);
    float3 rotation = float3(0.0, sinPitch < 0.0 ? -90.0 : 90.0, LiberaGpuWrapDegrees(LiberaMathAtan2(-a1.x, a1.y)));
    if (cosPitch > shear)
        rotation = float3(LiberaGpuWrapDegrees(LiberaMathAtan2(-a1.z, a2.z)), LiberaMathAtan2(sinPitch, cosPitch) * 57.29577951308232,
            LiberaGpuWrapDegrees(LiberaMathAtan2(a0.y, a0.x)));
    float3 scale = float3(m0, m1, m2) * up;
    if (!LiberaGpuIsFinite(scale)) return failure;
    // The angles must rebuild the matrix (Rz(yaw) Ry(-pitch) Rx(-roll), then the scale per column).
    float3 angles = rotation * 0.017453292519943295;
    float sr = LiberaMathSin(angles.x);
    float cr = LiberaMathCos(angles.x);
    float sp = LiberaMathSin(angles.y);
    float cp = LiberaMathCos(angles.y);
    float sy = LiberaMathSin(angles.z);
    float cy = LiberaMathCos(angles.z);
    float3 r0 = float3(cy * cp, (cy * sp) * sr - sy * cr, (-cy * sp) * cr - sy * sr) * scale;
    float3 r1 = float3(sy * cp, (sy * sp) * sr + cy * cr, (-sy * sp) * cr + cy * sr) * scale;
    float3 r2 = float3(sp, -cp * sr, cp * cr) * scale;
    float3 allowed = shear * abs(scale);
    float3 d0 = abs(r0 - row0.xyz);
    float3 d1 = abs(r1 - row1.xyz);
    float3 d2 = abs(r2 - row2.xyz);
    if (!(d0.x <= allowed.x) || !(d0.y <= allowed.y) || !(d0.z <= allowed.z) ||
        !(d1.x <= allowed.x) || !(d1.y <= allowed.y) || !(d1.z <= allowed.z) ||
        !(d2.x <= allowed.x) || !(d2.y <= allowed.y) || !(d2.z <= allowed.z)) return failure;
    if (selector == 0u) return float4(row0.w, row1.w, row2.w, 0.0);
    if (selector == 1u) return float4(rotation, 0.0);
    if (selector == 2u) return float4(scale, 0.0);
    if (selector == 3u) return float4(1.0, 0.0, 0.0, 0.0);
    float3 halfAngles = rotation * (0.5 * 0.017453292519943295);
    float4 qx = float4(LiberaMathSin(-halfAngles.x), 0.0, 0.0, LiberaMathCos(-halfAngles.x));
    float4 qy = float4(0.0, LiberaMathSin(-halfAngles.y), 0.0, LiberaMathCos(-halfAngles.y));
    float4 qz = float4(0.0, 0.0, LiberaMathSin(halfAngles.z), LiberaMathCos(halfAngles.z));
    return LiberaGpuQuaternionMultiply(qz, LiberaGpuQuaternionMultiply(qy, qx));
}
