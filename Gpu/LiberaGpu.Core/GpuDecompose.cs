using System.Numerics;

namespace LiberaGpu.Core;

/// <summary>A matrix split into position, rotation (degrees and quaternion) and scale; all zero (quaternion identity) when not valid.</summary>
public readonly record struct GpuDecomposed(Vector3 Position, Vector3 RotationDegrees, Vector4 Quaternion, Vector3 Scale, bool Valid)
{
    public static GpuDecomposed Failure { get; } = new(Vector3.Zero, Vector3.Zero, new(0, 0, 0, 1), Vector3.Zero, false);

    /// <summary>The output a Decompose Transform selector (0 position, 1 rotation, 2 scale, 3 valid, 4 quaternion) reads, as four lanes.</summary>
    public Vector4 Output(int selector) => selector switch
    {
        0 => new(Position, 0),
        1 => new(RotationDegrees, 0),
        2 => new(Scale, 0),
        3 => new(Valid ? 1 : 0, 0, 0, 0),
        4 => Quaternion,
        _ => throw new ArgumentOutOfRangeException(nameof(selector))
    };
}

/// <summary>
/// #182 reference for Decompose Transform on the GPU (interpreter opcode 66, GpuInterpreterCore.lsl) and on the CPU
/// (Runtime/Core/LbTypedRotation.cpp decompose, then quaternionFromEuler for the quaternion). Same steps in float: the
/// rows are scaled by a power of two, every column must be longer than 2^-20 of the longest, the axes must be
/// orthogonal within 2^-12 and the determinant ±1, a reflection goes onto the X scale, and the rebuilt matrix must
/// match. Rotation degrees are X roll, Y pitch, Z yaw (Rz(yaw) Ry(-pitch) Rx(-roll)); the quaternion is (x, y, z, w).
/// The engines and the CPU agree with it within float rounding (sines and arctangents are not bit-identical).
/// </summary>
public static class GpuDecompose
{
    private const float DecomposeTolerance = 1f / (1 << 20);
    private const float ShearTolerance = 1f / (1 << 12);
    private const float GimbalTolerance = 1f / (1 << 12);
    private const double DegreesPerRadian = 57.29577951308232087680;

    /// <summary>Rows 0..3 of a row-major matrix (column vectors, translation in w).</summary>
    public static GpuDecomposed Decompose(Vector4 row0, Vector4 row1, Vector4 row2, Vector4 row3)
    {
        float[] rows = [row0.X, row0.Y, row0.Z, row0.W, row1.X, row1.Y, row1.Z, row1.W, row2.X, row2.Y, row2.Z, row2.W, row3.X, row3.Y, row3.Z, row3.W];
        if (rows.Any(value => !float.IsFinite(value)) || row3 != new Vector4(0, 0, 0, 1)) return GpuDecomposed.Failure;
        float[] linear = [rows[0], rows[1], rows[2], rows[4], rows[5], rows[6], rows[8], rows[9], rows[10]];
        var largest = linear.Max(MathF.Abs);
        if (largest == 0) return GpuDecomposed.Failure;
        var exponent = Exponent(largest);
        var scaled = linear.Select(value => value * MathF.ScaleB(1, -exponent)).ToArray();
        var magnitudes = new float[3];
        var longest = 0f;
        for (var column = 0; column < 3; column++)
        {
            float x = scaled[column], y = scaled[3 + column], z = scaled[6 + column];
            magnitudes[column] = MathF.Sqrt((x * x + y * y) + z * z);
            longest = MathF.Max(longest, magnitudes[column]);
        }
        if (magnitudes.Any(magnitude => !(magnitude > DecomposeTolerance * longest))) return GpuDecomposed.Failure;
        var axes = new float[9];
        for (var row = 0; row < 3; row++)
            for (var column = 0; column < 3; column++)
                axes[row * 3 + column] = scaled[row * 3 + column] / magnitudes[column];
        float Dot(int first, int second) => (axes[first] * axes[second] + axes[3 + first] * axes[3 + second]) + axes[6 + first] * axes[6 + second];
        if (MathF.Abs(Dot(0, 1)) > ShearTolerance || MathF.Abs(Dot(0, 2)) > ShearTolerance || MathF.Abs(Dot(1, 2)) > ShearTolerance)
            return GpuDecomposed.Failure;
        var determinant = (axes[0] * (axes[4] * axes[8] - axes[5] * axes[7]) - axes[1] * (axes[3] * axes[8] - axes[5] * axes[6])) +
            axes[2] * (axes[3] * axes[7] - axes[4] * axes[6]);
        if (MathF.Abs(MathF.Abs(determinant) - 1) > 4 * ShearTolerance) return GpuDecomposed.Failure;
        if (determinant < 0)
        {
            magnitudes[0] = -magnitudes[0];
            for (var row = 0; row < 3; row++) axes[row * 3] = -axes[row * 3];
        }
        var unscale = MathF.ScaleB(1, exponent);
        var position = new Vector3(rows[3], rows[7], rows[11]);
        var rotation = Euler(axes);
        var scale = new Vector3(magnitudes[0] * unscale, magnitudes[1] * unscale, magnitudes[2] * unscale);
        if (!float.IsFinite(scale.X) || !float.IsFinite(scale.Y) || !float.IsFinite(scale.Z)) return GpuDecomposed.Failure;
        // The angles must rebuild the matrix (catches anything the checks above let through).
        var rebuilt = Rotation(rotation);
        for (var row = 0; row < 3; row++)
            for (var column = 0; column < 3; column++)
            {
                var difference = MathF.Abs(rebuilt[row * 3 + column] * scale[column] - rows[row * 4 + column]);
                if (!(difference <= ShearTolerance * MathF.Abs(scale[column]))) return GpuDecomposed.Failure;
            }
        return new(position, rotation, QuaternionFromEuler(rotation), scale, true);
    }

    /// <summary>Rz(yaw) Ry(-pitch) Rx(-roll), row-major (LbTypedRotation.cpp rotationMatrix).</summary>
    public static float[] Rotation(Vector3 degrees)
    {
        var (sr, cr) = SinCos(degrees.X);
        var (sp, cp) = SinCos(degrees.Y);
        var (sy, cy) = SinCos(degrees.Z);
        return [cy * cp, (cy * sp) * sr - sy * cr, (-cy * sp) * cr - sy * sr,
            sy * cp, (sy * sp) * sr + cy * cr, (-sy * sp) * cr + cy * sr,
            sp, -cp * sr, cp * cr];
    }

    /// <summary>The quaternion (x, y, z, w) of Euler degrees (LbTypedRotation.cpp quaternionFromEuler).</summary>
    public static Vector4 QuaternionFromEuler(Vector3 degrees)
    {
        var (sx, cx) = SinCos(-degrees.X * 0.5f);
        var (sy, cy) = SinCos(-degrees.Y * 0.5f);
        var (sz, cz) = SinCos(degrees.Z * 0.5f);
        return Multiply(new(0, 0, sz, cz), Multiply(new(0, sy, 0, cy), new(sx, 0, 0, cx)));
    }

    private static Vector4 Multiply(Vector4 a, Vector4 b) => new(
        ((a.W * b.X + a.X * b.W) + a.Y * b.Z) - a.Z * b.Y,
        ((a.W * b.Y - a.X * b.Z) + a.Y * b.W) + a.Z * b.X,
        ((a.W * b.Z + a.X * b.Y) - a.Y * b.X) + a.Z * b.W,
        ((a.W * b.W - a.X * b.X) - a.Y * b.Y) - a.Z * b.Z);

    private static Vector3 Euler(float[] r)
    {
        var sinPitch = Math.Clamp(r[6], -1f, 1f);
        var cosPitch = MathF.Sqrt(r[0] * r[0] + r[3] * r[3]);
        var pitch = (float)(Math.Atan2(sinPitch, cosPitch) * DegreesPerRadian);
        if (cosPitch <= GimbalTolerance)
            return new(0, sinPitch < 0 ? -90 : 90, Wrap(Math.Atan2(-r[1], r[4])));
        return new(Wrap(Math.Atan2(-r[7], r[8])), pitch, Wrap(Math.Atan2(r[3], r[0])));
    }

    private static float Wrap(double radians)
    {
        var degrees = radians * DegreesPerRadian;
        if (degrees >= 180) degrees -= 360;
        return (float)degrees;
    }

    // Exact at multiples of 90 degrees, as LbDeterministicMath sinCosDegrees.
    private static (float Sine, float Cosine) SinCos(float degrees)
    {
        var reduced = Math.IEEERemainder(degrees, 360.0);
        var quarter = Math.Round(reduced / 90.0);
        var rest = (reduced - quarter * 90.0) * Math.PI / 180.0;
        double s = Math.Sin(rest), c = Math.Cos(rest);
        (s, c) = ((int)quarter & 3) switch { 0 => (s, c), 1 => (c, -s), 2 => (-s, -c), _ => (-c, s) };
        return ((float)s, (float)c);
    }

    private static int Exponent(float value)
    {
        // frexp: value = m * 2^e with m in [0.5, 1).
        var exponent = (int)MathF.Floor(MathF.Log2(value)) + 1;
        if (MathF.ScaleB(1, exponent - 1) > value) exponent--;
        else if (MathF.ScaleB(1, exponent) <= value) exponent++;
        return exponent;
    }
}
