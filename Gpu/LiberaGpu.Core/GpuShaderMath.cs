namespace LiberaGpu.Core;

/// <summary>#144 C# twin of Runtime/Shared/Shaders/GpuShared/LiberaMath.lsl, statement for statement and constant for
/// constant, in float (.NET does not contract a * b + c into a fused multiply-add). The F* functions are also Core's
/// Runtime/Core/LbFastMath.cpp: the editor's previews and the GPU references give the same bits as the CPU runtime.
/// The accurate functions are the shader's float twins of Core's LbDeterministicMath (within the documented tolerance).</summary>
public static class GpuShaderMath
{
    private static uint Bits(float x) => BitConverter.SingleToUInt32Bits(x);
    private static float FromBits(uint x) => BitConverter.UInt32BitsToSingle(x);
    private static bool Finite(float x) => (Bits(x) & 0x7f800000u) != 0x7f800000u;
    private static bool Negative(float x) => (Bits(x) & 0x80000000u) != 0u;

    private static float Scale(float value, int n)
    {
        var first = n / 2;
        var rest = n - first;
        return (value * FromBits((uint)(first + 127) << 23)) * FromBits((uint)(rest + 127) << 23);
    }

    private static (float R, uint Q) FReduce(float x)
    {
        var y = x;
        for (var pass = 0; pass < 6; pass++)
            if (y > 65536f || y < -65536f) y = y - 6.28318531f * MathF.Floor(y * 0.159154943f);
        var n = MathF.Floor(y * 0.636619772f + 0.5f);
        var r = (y - n * 1.5703125f) - n * 4.83826794897e-4f;
        var q = n - 4f * MathF.Floor(n * 0.25f);
        return (r, (uint)q);
    }
    private static float FKernelSin(float r) { var z = r * r; return r + (r * z) * (-1.666337740e-01f + z * 8.162947385e-03f); }
    private static float FKernelCos(float r) { var z = r * r; return (1f - 0.5f * z) + (z * z) * (4.166104861e-02f + z * -1.364823070e-03f); }

    public static float FSin(float x)
    {
        if (!Finite(x)) return float.NaN;
        if (x == 0f) return x;
        var (r, q) = FReduce(x);
        return q switch { 0 => FKernelSin(r), 1 => FKernelCos(r), 2 => -FKernelSin(r), _ => -FKernelCos(r) };
    }
    public static float FCos(float x)
    {
        if (!Finite(x)) return float.NaN;
        var (r, q) = FReduce(x);
        return q switch { 0 => FKernelCos(r), 1 => -FKernelSin(r), 2 => -FKernelCos(r), _ => FKernelSin(r) };
    }
    public static float FTan(float x)
    {
        if (!Finite(x)) return float.NaN;
        if (x == 0f) return x;
        var (r, q) = FReduce(x);
        var s = FKernelSin(r);
        var c = FKernelCos(r);
        return (q & 1u) != 0 ? -c / s : s / c;
    }
    private static float FExpKernel(float x)
    {
        var n = MathF.Floor(x * 1.44269504f + 0.5f);
        var r = (x - n * 0.693359375f) - n * -2.12194440e-4f;
        var p = (1f + r) + (r * r) * (4.999920177e-01f + r * (1.666713329e-01f + r * (4.189449810e-02f + r * 8.312040658e-03f)));
        return Scale(p, (int)n);
    }
    public static float FExp(float x)
    {
        if (float.IsNaN(x)) return float.NaN;
        if (x > 88.7228394f) return float.PositiveInfinity;
        if (x < -103.972084f) return 0f;
        return FExpKernel(x);
    }
    private static (float Exponent, float Mantissa) Split(float x)
    {
        var value = x;
        var bias = 0;
        if (value < 1.17549435e-38f)
        {
            value = value * 8388608f;
            bias = -23;
        }
        var word = Bits(value);
        var exponent = (int)(word >> 23) - 127 + bias;
        var mantissa = FromBits((word & 0x007fffffu) | 0x3f800000u);
        if (mantissa > 1.41421356f)
        {
            mantissa = mantissa * 0.5f;
            exponent = exponent + 1;
        }
        return (exponent, mantissa);
    }
    private static float FLogKernel(float x)
    {
        var (e, m) = Split(x);
        var f = m - 1f;
        var s = f / (2f + f);
        var z = s * s;
        var twoS = 2f * s;
        var fraction = twoS + (twoS * z) * (3.333339152e-01f + z * (1.998831355e-01f + z * 1.494919857e-01f));
        return e * 0.693359375f + (e * -2.12194440e-4f + fraction);
    }
    public static float FLog(float x)
    {
        if (float.IsNaN(x) || x < 0f) return float.NaN;
        if (x == 0f) return float.NegativeInfinity;
        if (!Finite(x)) return x;
        return FLogKernel(x);
    }
    private static float FAtanUnit(float t)
    {
        var u = t;
        var b = 0f;
        if (u > 0.267949194f)
        {
            u = (u * 1.73205081f - 1f) / (u + 1.73205081f);
            b = 0.523598776f;
        }
        var z = u * u;
        return b + (u + (u * z) * (-3.330297064e-01f + z * 1.863118385e-01f));
    }
    public static float FRsqrt(float x)
    {
        if (float.IsNaN(x) || x < 0f) return float.NaN;
        if (x == 0f) return Negative(x) ? float.NegativeInfinity : float.PositiveInfinity;
        if (!Finite(x)) return 0f;
        var value = x;
        var factor = 1f;
        if (value < 1.17549435e-38f)
        {
            value = value * 16777216f;
            factor = 4096f;
        }
        var y = FromBits(0x5f375a86u - (Bits(value) >> 1));
        var halfX = 0.5f * value;
        y = y * (1.5f - (halfX * y) * y);
        y = y * (1.5f - (halfX * y) * y);
        return y * factor;
    }
    public static float FSqrt(float x)
    {
        if (float.IsNaN(x) || x < 0f) return float.NaN;
        if (x == 0f || !Finite(x)) return x;
        return x * FRsqrt(x);
    }

    private static (float R, uint Q) Reduce(float x)
    {
        var y = x;
        for (var pass = 0; pass < 6; pass++)
            if (y > 65536f || y < -65536f) y = y - 6.28318531f * MathF.Floor(y * 0.159154943f);
        var n = MathF.Floor(y * 0.636619772f + 0.5f);
        var r = ((y - n * 1.5703125f) - n * 4.83751296997e-4f) - n * 7.54978995489e-8f;
        var q = n - 4f * MathF.Floor(n * 0.25f);
        return (r, (uint)q);
    }
    private static float KernelSin(float r) { var z = r * r; return r + (r * z) * (-1.666665454e-01f + z * (8.332156058e-03f + z * -1.951463236e-04f)); }
    private static float KernelCos(float r) { var z = r * r; return (1f - 0.5f * z) + (z * z) * (4.166664555e-02f + z * (-1.388730984e-03f + z * 2.443241027e-05f)); }

    public static float Sin(float x)
    {
        if (!Finite(x)) return float.NaN;
        if (x == 0f) return x;
        var (r, q) = Reduce(x);
        return q switch { 0 => KernelSin(r), 1 => KernelCos(r), 2 => -KernelSin(r), _ => -KernelCos(r) };
    }
    public static float Cos(float x)
    {
        if (!Finite(x)) return float.NaN;
        var (r, q) = Reduce(x);
        return q switch { 0 => KernelCos(r), 1 => -KernelSin(r), 2 => -KernelCos(r), _ => KernelSin(r) };
    }
    public static float Tan(float x)
    {
        if (!Finite(x)) return float.NaN;
        if (x == 0f) return x;
        var (r, q) = Reduce(x);
        var s = KernelSin(r);
        var c = KernelCos(r);
        return (q & 1u) != 0 ? -c / s : s / c;
    }
    private static float ExpKernel(float x)
    {
        var n = MathF.Floor(x * 1.44269504f + 0.5f);
        var r = (x - n * 0.693359375f) - n * -2.12194440e-4f;
        var p = (1f + r) + (r * r) * (4.999999305e-01f + r * (1.666651479e-01f + r * (4.166845693e-02f +
            r * (8.369419230e-03f + r * 1.381313600e-03f))));
        return Scale(p, (int)n);
    }
    public static float Exp(float x)
    {
        if (float.IsNaN(x)) return float.NaN;
        if (x > 88.7228394f) return float.PositiveInfinity;
        if (x < -103.972084f) return 0f;
        return ExpKernel(x);
    }
    public static float Exp2(float x) => Exp(x * 0.693147181f);
    private static float LogPrecise(float x, float y)
    {
        var (e, m) = Split(x);
        var f = m - 1f;
        var s = f / (2f + f);
        var z = s * s;
        var twoS = 2f * s;
        var fraction = twoS + (twoS * z) * (3.333339152e-01f + z * (1.998831355e-01f + z * 1.494919857e-01f));
        return (y * e) * 0.693359375f + y * (e * -2.12194440e-4f + fraction);
    }
    public static float Log(float x)
    {
        if (float.IsNaN(x) || x < 0f) return float.NaN;
        if (x == 0f) return float.NegativeInfinity;
        if (!Finite(x)) return x;
        return LogPrecise(x, 1f);
    }
    public static float Log2(float x) => Log(x) * 1.44269504f;
    private static float AtanUnit(float t)
    {
        var u = t;
        var b = 0f;
        if (u > 0.267949194f)
        {
            u = (u * 1.73205081f - 1f) / (u + 1.73205081f);
            b = 0.523598776f;
        }
        var z = u * u;
        return b + (u + (u * z) * (-3.333262388e-01f + z * (1.994038206e-01f + z * -1.284247724e-01f)));
    }
    private static float PowWith(float x, float y, bool fast)
    {
        if (y == 0f || x == 1f) return 1f;
        if (float.IsNaN(x) || float.IsNaN(y)) return float.NaN;
        var integral = MathF.Floor(y) == y;
        var odd = integral && MathF.Floor(y * 0.5f) * 2f != y;
        var magnitude = x;
        var signValue = 1f;
        if (x < 0f || (x == 0f && Negative(x)))
        {
            if (!integral && x != 0f) return float.NaN;
            magnitude = -x;
            if (odd) signValue = -1f;
        }
        if (!Finite(y))
        {
            if (magnitude == 1f) return 1f;
            return (magnitude < 1f) == (y > 0f) ? 0f : float.PositiveInfinity;
        }
        if (magnitude == 0f) return y > 0f ? signValue * 0f : signValue * float.PositiveInfinity;
        if (!Finite(magnitude)) return y > 0f ? signValue * float.PositiveInfinity : signValue * 0f;
        var exponent = fast ? y * FLogKernel(magnitude) : LogPrecise(magnitude, y);
        if (exponent > 88.7228394f) return signValue * float.PositiveInfinity;
        if (exponent < -103.972084f) return signValue * 0f;
        return signValue * (fast ? FExpKernel(exponent) : ExpKernel(exponent));
    }
    private static float Atan2With(float y, float x, bool fast)
    {
        if (float.IsNaN(x) || float.IsNaN(y)) return float.NaN;
        var yNegative = Negative(y);
        var xNegative = Negative(x);
        var ay = MathF.Abs(y);
        var ax = MathF.Abs(x);
        float angle;
        if (ay == 0f) angle = xNegative ? 3.14159265f : 0f;
        else if (!Finite(ax) && !Finite(ay)) angle = xNegative ? 2.35619449f : 0.785398163f;
        else if (!Finite(ax)) angle = xNegative ? 3.14159265f : 0f;
        else if (!Finite(ay) || ax == 0f) angle = 1.57079633f;
        else
        {
            var t = ay > ax ? ax / ay : ay / ax;
            var a = fast ? FAtanUnit(t) : AtanUnit(t);
            angle = ay > ax ? 1.57079633f - a : a;
            if (xNegative) angle = 3.14159265f - angle;
        }
        return yNegative ? -angle : angle;
    }
    public static float FPow(float x, float y) => PowWith(x, y, true);
    public static float FAtan2(float y, float x) => Atan2With(y, x, true);
    public static float Pow(float x, float y) => PowWith(x, y, false);
    public static float Atan2(float y, float x) => Atan2With(y, x, false);
    public static float Atan(float x) => Atan2(x, 1f);
    public static float Asin(float x) => x < -1f || x > 1f ? float.NaN : Atan2(x, MathF.Sqrt((1f - x) * (1f + x)));
    public static float Acos(float x) => x < -1f || x > 1f ? float.NaN : Atan2(MathF.Sqrt((1f - x) * (1f + x)), x);
}
