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
    public partial struct CoordinateBasis : IEquatable<CoordinateBasis>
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

        // Without these a comparison puts both values on the heap, once for each effect and frame (#388).
        public bool Equals(CoordinateBasis other) => axisX == other.axisX && axisY == other.axisY && axisZ == other.axisZ &&
            unitsPerMetre.Equals(other.unitsPerMetre);
        public override bool Equals(object other) => other is CoordinateBasis basis && Equals(basis);
        public override int GetHashCode() => ((axisX * 31 + axisY) * 31 + axisZ) * 31 + unitsPerMetre.GetHashCode();

        public unsafe double[] Convert(SpatialValueKind kind, bool toHost, double[] values)
        {
            if (values == null) throw new ArgumentNullException(nameof(values));
            var destination = new double[values.Length];
            fixed (double* source = values, target = destination) Convert(kind, toHost, source, (uint)values.Length, target);
            return destination;
        }

        internal unsafe void Convert(SpatialValueKind kind, bool toHost, double* source, uint count, double* target)
        {
            NativeResult result;
            fixed (CoordinateBasis* basis = &this)
                result = LiberaNative.libera_coordinate_convert((NativeCoordinateBasis*)basis, (uint)kind, toHost ? 1u : 0u, source, count, target);
            if (result != NativeResult.Ok) throw new ArgumentException("Invalid coordinate conversion: " + result);
        }
    }
}
