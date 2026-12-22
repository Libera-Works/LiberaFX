using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>A Game I/O port of an effect: the name its Signals and properties are called by.</summary>
    public readonly struct LiberaFxGameIoPort
    {
        public string Name { get; }
        internal LiberaFxGameIoPort(string name) => Name = name;
    }

    // Signals and properties by name (docs/design/game-api.md §3.3). A Vector3 is a position and a Matrix4x4 a transform in
    // Unity's world, converted once with the effect's coordinate basis; plain numbers are effect space (metres, Y up).
    public sealed partial class LiberaFxEffect
    {
        /// <summary>The root's Game I/O ports; empty while nothing plays.</summary>
        public IReadOnlyList<LiberaFxGameIoPort> GetGameIoPorts()
        {
            var ports = new List<LiberaFxGameIoPort>();
            if (WrongThread(nameof(GetGameIoPorts)) || host == null) return ports;
            for (var index = 0u; host.GetGameIoPortName(index, out var name) == NativeResult.Ok; ++index)
                ports.Add(new LiberaFxGameIoPort(name));
            return ports;
        }

        // ---- Signals to the effect ----

        public NativeResult SendSignal(string name)
        {
            if (RefuseSignal(out var refused)) return refused;
            var current = host;
            if (debugging) return SubmitDebug(2, name: name);
            return SignalSent(current, current.FireGameSignal(name));
        }

        /// <summary>#196 a Signal that carries a value: 1, 2, 3, 4 or 16 numbers as they are (effect space, colours, scalars).
        /// Two Signals in one frame each keep their own value.</summary>
        public NativeResult SendSignal(string name, double[] values) => SendSignalValue(name, values, null);

        public NativeResult SendSignal(string name, float value) => SendSignal(name, new double[] { value });

        public NativeResult SendSignal(string name, Color color) => SendSignal(name, Numbers(color));

        public NativeResult SendSignal(string name, Vector3 worldPosition) =>
            SendSignalSpatial(name, SpatialValueKind.Position, Numbers(worldPosition));

        public NativeResult SendSignal(string name, Matrix4x4 worldTransform) =>
            SendSignalSpatial(name, SpatialValueKind.Transform, Numbers(worldTransform));

        /// <summary>#196 a Signal with a spatial value of this kind in Unity coordinates: 3 numbers for Position, Vector and
        /// Direction, 16 (row-major) for Transform, 4 for Rotation, 1 to 4 for Length.</summary>
        public NativeResult SendSignalSpatial(string name, SpatialValueKind kind, double[] values) =>
            SendSignalValue(name, values, kind);

        private NativeResult SendSignalValue(string name, double[] values, SpatialValueKind? kind)
        {
            if (RefuseSignal(out var refused)) return refused;
            if (debugging) return NativeResult.Busy;
            var current = host;
            return SignalSent(current, current.FireGameSignal(name, values, kind));
        }

        private bool RefuseSignal(out NativeResult result)
        {
            result = WrongThread(nameof(SendSignal)) || scriptActionDepth != 0 ? NativeResult.Busy :
                host == null || rootFinished || effectForced || sourceInitialAdvancePending ? NativeResult.NotReady : NativeResult.Ok;
            return result != NativeResult.Ok;
        }

        private NativeResult SignalSent(NativeSpawnableHost current, NativeResult result)
        {
            DrainEvents(current);
            return host != current || result == NativeResult.Ok ? NativeResult.Ok : Report(result, "Signal failed: " + result + ".");
        }

        // ---- Properties ----

        /// <summary>Sets an Input Property to 1, 2, 3, 4 or 16 numbers as they are; the next step reads it.</summary>
        public NativeResult SetProperty(string name, double[] values) => SetPropertyValue(name, values, null);

        public NativeResult SetProperty(string name, bool value) => SetProperty(name, new double[] { value ? 1 : 0 });

        public NativeResult SetProperty(string name, float value) => SetProperty(name, new double[] { value });

        public NativeResult SetProperty(string name, Color color) => SetProperty(name, Numbers(color));

        public NativeResult SetProperty(string name, Vector3 worldPosition) =>
            SetPropertySpatial(name, SpatialValueKind.Position, Numbers(worldPosition));

        public NativeResult SetProperty(string name, Matrix4x4 worldTransform) =>
            SetPropertySpatial(name, SpatialValueKind.Transform, Numbers(worldTransform));

        /// <summary>#162 an Input Property with a spatial value of this kind in Unity coordinates (like the Owner Matrix): 3
        /// numbers for Position, Vector and Direction, 16 (row-major) for Transform, 4 for Rotation, 1 to 4 for Length.</summary>
        public NativeResult SetPropertySpatial(string name, SpatialValueKind kind, double[] values) =>
            SetPropertyValue(name, values, kind);

        private NativeResult SetPropertyValue(string name, double[] values, SpatialValueKind? kind)
        {
            if (WrongThread(nameof(SetProperty))) return NativeResult.Busy;
            if (host == null) return NativeResult.NotReady;
            var result = kind.HasValue ? host.SetGameSpatialProperty(name, kind.Value, values) : host.SetGameProperty(name, values);
            return result == NativeResult.Ok ? result : Report(result, "Setting the property failed: " + result + ".");
        }

        /// <summary>Puts an Input Property back to the package's value; the next step reads it.</summary>
        public NativeResult ClearProperty(string name)
        {
            if (WrongThread(nameof(ClearProperty))) return NativeResult.Busy;
            return host == null ? NativeResult.NotReady : host.ClearGameProperty(name);
        }

        /// <summary>Reads a property as the numbers the effect has. An Output Property gives the last completed step, an Input
        /// Property the value that holds now. False: no such property, another width, or nothing plays. A Vector3 or Matrix4x4
        /// comes back as SetProperty takes it, in Unity's world: the effect's origin is not added.</summary>
        public bool TryGetProperty(string name, out double[] values)
        {
            values = null;
            return !WrongThread(nameof(TryGetProperty)) && host != null && host.GetGameProperty(name, out values) == NativeResult.Ok;
        }

        public bool TryGetProperty(string name, out bool value)
        {
            var found = TryGetNumbers(name, 1, out var values);
            value = found && values[0] != 0;
            return found;
        }

        public bool TryGetProperty(string name, out float value)
        {
            var found = TryGetNumbers(name, 1, out var values);
            value = found ? (float)values[0] : 0;
            return found;
        }

        public bool TryGetProperty(string name, out Color color)
        {
            var found = TryGetNumbers(name, 4, out var values);
            color = found ? new Color((float)values[0], (float)values[1], (float)values[2], (float)values[3]) : default;
            return found;
        }

        public bool TryGetProperty(string name, out Vector3 worldPosition)
        {
            worldPosition = default;
            if (!TryGetNumbers(name, 3, out var values) ||
                !PropertyToWorld(SpatialValueKind.Position, values, out var world)) return false;
            worldPosition = new Vector3((float)world[0], (float)world[1], (float)world[2]);
            return true;
        }

        public bool TryGetProperty(string name, out Matrix4x4 worldTransform)
        {
            worldTransform = default;
            if (!TryGetNumbers(name, 16, out var values) ||
                !PropertyToWorld(SpatialValueKind.Transform, values, out var world)) return false;
            for (var index = 0; index < 16; ++index) worldTransform[index / 4, index % 4] = (float)world[index];
            return true;
        }

        // The axes and units only, as when it is set: a World Position is already absolute here, and what the game sets in
        // another property goes in without the effect's origin, so it comes out without it.
        private bool PropertyToWorld(SpatialValueKind kind, double[] values, out double[] world)
        {
            try { world = host.CoordinateBasis.Convert(kind, true, values); }
            catch (ArgumentException) { world = null; }
            return world != null;
        }

        private bool TryGetNumbers(string name, int width, out double[] values) =>
            TryGetProperty(name, out values) && values.Length == width;

        private static double[] Numbers(Color color) => new double[] { color.r, color.g, color.b, color.a };

        private static double[] Numbers(Vector3 vector) => new double[] { vector.x, vector.y, vector.z };

        private static double[] Numbers(Matrix4x4 matrix)
        {
            var values = new double[16];
            for (var index = 0; index < 16; ++index) values[index] = matrix[index / 4, index % 4];
            return values;
        }
    }
}
