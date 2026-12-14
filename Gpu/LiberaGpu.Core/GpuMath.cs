using System.Numerics;

namespace LiberaGpu.Core;

/// <summary>Reference semantics for the guarded math extension. Shaders apply scalar functions per vector lane.
/// New float operations return zero for nonfinite input/result; existing 0..17 operations retain their prior policies.</summary>
public static class GpuMath
{
    private static float Finite(float x) => float.IsFinite(x) ? x : 0;
    private static bool Finite(Vector3 x) => float.IsFinite(x.X) && float.IsFinite(x.Y) && float.IsFinite(x.Z);
    private static bool Finite(Vector2 x) => float.IsFinite(x.X) && float.IsFinite(x.Y);
    private static bool Finite(Vector4 x) => float.IsFinite(x.X) && float.IsFinite(x.Y) && float.IsFinite(x.Z) && float.IsFinite(x.W);
    public static float Abs(float a) => float.IsFinite(a) ? MathF.Abs(a) : 0;
    public static int Abs(int a) => a == int.MinValue ? a : Math.Abs(a);
    public static uint Abs(uint a) => a;
    public static float Floor(float a) => float.IsFinite(a) ? MathF.Floor(a) : 0;
    public static float Ceil(float a) => float.IsFinite(a) ? MathF.Ceiling(a) : 0;
    public static float Round(float a) => float.IsFinite(a) ? MathF.Round(a, MidpointRounding.ToEven) : 0;
    public static float Frac(float a) => float.IsFinite(a) ? a - MathF.Floor(a) : 0;
    public static float Sign(float a) => float.IsFinite(a) ? MathF.Sign(a) : 0;
    public static int Sign(int a) => Math.Sign(a);
    public static uint Sign(uint a) => a > 0 ? 1u : 0u;
    public static float Mod(float a, float b) => float.IsFinite(a) && float.IsFinite(b) && b != 0 ? Finite(a % b) : 0;
    public static int Mod(int a, int b) => b == 0 || a == int.MinValue && b == -1 ? 0 : a % b;
    public static uint Mod(uint a, uint b) => b == 0 ? 0 : a % b;
    public static float Sqrt(float a) => float.IsFinite(a) && a > 0 ? MathF.Sqrt(a) : 0;
    public static float Exp(float a) => float.IsFinite(a) ? Finite(GpuShaderMath.Exp(a)) : 0;
    public static float Log(float a) => float.IsFinite(a) && a > 0 ? GpuShaderMath.Log(a) : 0;
    public static float Pow(float a, float b)
    {
        if (!float.IsFinite(a) || !float.IsFinite(b)) return 0;
        if (a == 0) return b == 0 ? 1 : 0;
        if (a < 0 && b != MathF.Floor(b)) return 0;
        float v = Finite(GpuShaderMath.Pow(MathF.Abs(a), b));
        return a < 0 && MathF.Abs(b) % 2 == 1 ? -v : v;
    }
    /// <summary>#144 Fast math (GpuOp.FSin … FPow, opcodes 70-78): the guarded GPU policy, nonfinite in or out is zero.</summary>
    public static float Fast(GpuOp op, float a, float b)
    {
        if (!float.IsFinite(a) || !float.IsFinite(b)) return 0;
        return Finite(op switch
        {
            GpuOp.FSin => GpuShaderMath.FSin(a),
            GpuOp.FCos => GpuShaderMath.FCos(a),
            GpuOp.FTan => GpuShaderMath.FTan(a),
            GpuOp.FExp => GpuShaderMath.FExp(a),
            GpuOp.FLog => a > 0 ? GpuShaderMath.FLog(a) : 0,
            GpuOp.FSqrt => a > 0 ? GpuShaderMath.FSqrt(a) : 0,
            GpuOp.FRsqrt => a > 0 ? GpuShaderMath.FRsqrt(a) : 0,
            GpuOp.FAtan2 => GpuShaderMath.FAtan2(a, b),
            GpuOp.FPow => GpuShaderMath.FPow(a, b),
            _ => throw new ArgumentOutOfRangeException(nameof(op))
        });
    }
    public static float Lerp(float a, float b, float amount)
        => float.IsFinite(a) && float.IsFinite(b) && float.IsFinite(amount) ? Finite(a + (b - a) * amount) : 0;
    public static float Saturate(float a) => float.IsFinite(a) ? Math.Clamp(a, 0, 1) : 0;
    public static float Smoothstep(float edge0, float edge1, float a)
    {
        if (!float.IsFinite(edge0) || !float.IsFinite(edge1) || !float.IsFinite(a) || edge0 == edge1) return 0;
        float t = Saturate(Finite((a - edge0) / (edge1 - edge0)));
        return t * t * (3 - 2 * t);
    }
    public static float Ease(float t, float type)
    {
        if (!float.IsFinite(t) || !float.IsFinite(type)) return 0;
        float x = Math.Clamp(t, 0f, 1f);
        int k = (int)MathF.Round(type);
        const float pi = MathF.PI, c1 = 1.70158f, c2 = c1 * 1.525f, c3 = c1 + 1f;
        const float c4 = (2f * pi) / 3f, c5 = (2f * pi) / 4.5f;
        static float OutBounce(float v)
        {
            const float n1 = 7.5625f, d1 = 2.75f;
            if (v < 1f / d1) return n1 * v * v;
            if (v < 2f / d1) { v -= 1.5f / d1; return n1 * v * v + 0.75f; }
            if (v < 2.5f / d1) { v -= 2.25f / d1; return n1 * v * v + 0.9375f; }
            v -= 2.625f / d1; return n1 * v * v + 0.984375f;
        }
        return k switch
        {
            1 => 1f - GpuShaderMath.Cos((x * pi) / 2f),
            2 => GpuShaderMath.Sin((x * pi) / 2f),
            3 => -(GpuShaderMath.Cos(pi * x) - 1f) / 2f,
            4 => x * x,
            5 => 1f - (1f - x) * (1f - x),
            6 => x < 0.5f ? 2f * x * x : 1f - GpuShaderMath.Pow(-2f * x + 2f, 2f) / 2f,
            7 => x * x * x,
            8 => 1f - GpuShaderMath.Pow(1f - x, 3f),
            9 => x < 0.5f ? 4f * x * x * x : 1f - GpuShaderMath.Pow(-2f * x + 2f, 3f) / 2f,
            10 => x * x * x * x,
            11 => 1f - GpuShaderMath.Pow(1f - x, 4f),
            12 => x < 0.5f ? 8f * x * x * x * x : 1f - GpuShaderMath.Pow(-2f * x + 2f, 4f) / 2f,
            13 => x * x * x * x * x,
            14 => 1f - GpuShaderMath.Pow(1f - x, 5f),
            15 => x < 0.5f ? 16f * x * x * x * x * x : 1f - GpuShaderMath.Pow(-2f * x + 2f, 5f) / 2f,
            16 => x == 0f ? 0f : GpuShaderMath.Pow(2f, 10f * x - 10f),
            17 => x == 1f ? 1f : 1f - GpuShaderMath.Pow(2f, -10f * x),
            18 => x == 0f ? 0f : x == 1f ? 1f : x < 0.5f ? GpuShaderMath.Pow(2f, 20f * x - 10f) / 2f : (2f - GpuShaderMath.Pow(2f, -20f * x + 10f)) / 2f,
            19 => 1f - MathF.Sqrt(MathF.Max(0f, 1f - x * x)),
            20 => MathF.Sqrt(MathF.Max(0f, 1f - GpuShaderMath.Pow(x - 1f, 2f))),
            21 => x < 0.5f ? (1f - MathF.Sqrt(MathF.Max(0f, 1f - GpuShaderMath.Pow(2f * x, 2f)))) / 2f : (MathF.Sqrt(MathF.Max(0f, 1f - GpuShaderMath.Pow(-2f * x + 2f, 2f))) + 1f) / 2f,
            22 => c3 * x * x * x - c1 * x * x,
            23 => 1f + c3 * GpuShaderMath.Pow(x - 1f, 3f) + c1 * GpuShaderMath.Pow(x - 1f, 2f),
            24 => x < 0.5f ? (GpuShaderMath.Pow(2f * x, 2f) * ((c2 + 1f) * 2f * x - c2)) / 2f : (GpuShaderMath.Pow(2f * x - 2f, 2f) * ((c2 + 1f) * (x * 2f - 2f) + c2) + 2f) / 2f,
            25 => x == 0f ? 0f : x == 1f ? 1f : -GpuShaderMath.Pow(2f, 10f * x - 10f) * GpuShaderMath.Sin((x * 10f - 10.75f) * c4),
            26 => x == 0f ? 0f : x == 1f ? 1f : GpuShaderMath.Pow(2f, -10f * x) * GpuShaderMath.Sin((x * 10f - 0.75f) * c4) + 1f,
            27 => x == 0f ? 0f : x == 1f ? 1f : x < 0.5f ? -(GpuShaderMath.Pow(2f, 20f * x - 10f) * GpuShaderMath.Sin((20f * x - 11.125f) * c5)) / 2f : (GpuShaderMath.Pow(2f, -20f * x + 10f) * GpuShaderMath.Sin((20f * x - 11.125f) * c5)) / 2f + 1f,
            28 => 1f - OutBounce(1f - x),
            29 => OutBounce(x),
            30 => x < 0.5f ? (1f - OutBounce(1f - 2f * x)) / 2f : (1f + OutBounce(2f * x - 1f)) / 2f,
            _ => x
        };
    }
    public static float Remap(float a, Vector2 sourceRange, Vector2 targetRange)
    {
        if (!float.IsFinite(a) || !float.IsFinite(sourceRange.X) || !float.IsFinite(sourceRange.Y) ||
            !float.IsFinite(targetRange.X) || !float.IsFinite(targetRange.Y) || sourceRange.X == sourceRange.Y) return 0;
        return Finite(targetRange.X + (a - sourceRange.X) / (sourceRange.Y - sourceRange.X) * (targetRange.Y - targetRange.X));
    }
    public static float Dot(Vector3 a, Vector3 b) => Finite(a) && Finite(b) ? Finite(Vector3.Dot(a, b)) : 0;
    public static float Dot(Vector2 a, Vector2 b) => Finite(a) && Finite(b) ? Finite(Vector2.Dot(a, b)) : 0;
    public static float Dot(Vector4 a, Vector4 b) => Finite(a) && Finite(b) ? Finite(Vector4.Dot(a, b)) : 0;
    public static Vector3 Cross(Vector3 a, Vector3 b)
    {
        if (!Finite(a) || !Finite(b)) return Vector3.Zero;
        var value = Vector3.Cross(a, b); return Finite(value) ? value : Vector3.Zero;
    }
    public static float Distance(Vector3 a, Vector3 b) => Finite(a) && Finite(b) ? Finite(Vector3.Distance(a, b)) : 0;
    public static float Distance(Vector2 a, Vector2 b) => Finite(a) && Finite(b) ? Finite(Vector2.Distance(a, b)) : 0;
    public static float Distance(Vector4 a, Vector4 b) => Finite(a) && Finite(b) ? Finite(Vector4.Distance(a, b)) : 0;
    public static float Distance(float a, float b) => float.IsFinite(a) && float.IsFinite(b) ? Finite(MathF.Abs(a - b)) : 0;
}
