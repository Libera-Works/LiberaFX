using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    [StructLayout(LayoutKind.Sequential)]
    public struct EffectTimeSnapshot
    {
        public double realTime, effectTime, realDelta, effectDelta, timeScale;
    }

    /// <summary>#147: the fixed-step clock of the last advance (stepSeconds 0: the effect steps once per advance).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct FixedStepInfo
    {
        public double stepSeconds, alpha, droppedSeconds;
        public uint stepsLastAdvance, maxSteps;
    }
    public enum SpatialValueKind : uint
    {
        Position, Vector, Direction, Normal, AngularVector, Transform, CanonicalDrawTransform,
        /// <summary>#375 a quaternion's x, y, z, w.</summary>
        Rotation,
        /// <summary>#375 1 to 4 distances.</summary>
        Length
    }
    [Serializable, StructLayout(LayoutKind.Sequential)]
    public partial struct CoordinateBasis
    {
        public int axisX;
        public int axisY;
        public int axisZ;
        public double unitsPerMetre;
        public static CoordinateBasis Unity => new CoordinateBasis { axisX = 1, axisY = 2, axisZ = 3, unitsPerMetre = 1 };
        public static CoordinateBasis Unreal => new CoordinateBasis { axisX = 2, axisY = 3, axisZ = 1, unitsPerMetre = 100 };
        public static CoordinateBasis Godot => new CoordinateBasis { axisX = 1, axisY = 2, axisZ = -3, unitsPerMetre = 1 };
        // #204: each axis 1, 2 or 3 (signed) once and units per metre 1e-9 to 1e9: what Core accepts.
        public bool IsValid
        {
            get
            {
                int x = Math.Abs(axisX), y = Math.Abs(axisY), z = Math.Abs(axisZ);
                return x >= 1 && x <= 3 && y >= 1 && y <= 3 && z >= 1 && z <= 3 && x != y && y != z && x != z &&
                    unitsPerMetre >= 1e-9 && unitsPerMetre <= 1e9;
            }
        }

        public double[] Convert(SpatialValueKind kind, bool toHost, double[] values)
        {
            if (values == null) throw new ArgumentNullException(nameof(values));
            var destination = new double[values.Length];
            var result = Native.libera_coordinate_convert(ref this, (uint)kind, toHost ? 1u : 0u, values, (uint)values.Length, destination);
            if (result != NativeResult.Ok) throw new ArgumentException("Invalid coordinate conversion: " + result);
            return destination;
        }
    }
}
