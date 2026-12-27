using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    public enum LiberaFxGameIoPortKind : byte { InputProperty, InputSignal, OutputProperty, OutputSignal, OwnerMatrix }

    /// <summary>A Game I/O port of an effect: the name its Signals and properties are called by, and what it takes.</summary>
    public readonly struct LiberaFxGameIoPort
    {
        public string Name { get; }
        public LiberaFxGameIoPortKind Kind { get; }
        /// <summary>How many numbers its value has: 1, 2, 3, 4 or 16; 0 for a Signal without a value.</summary>
        public int Width { get; }
        public bool IsColor { get; }
        /// <summary>One number that is 0 or 1.</summary>
        public bool IsBool { get; }
        /// <summary>#424: what the package starts an Input Property with. Null: not an Input Property that a placed effect can
        /// give a value of its own (<see cref="LiberaFxEffect.SetInitialProperty"/>).</summary>
        public IReadOnlyList<double> InitialValue { get; }
        internal bool IsSignal => Kind == LiberaFxGameIoPortKind.InputSignal || Kind == LiberaFxGameIoPortKind.OutputSignal;
        internal LiberaFxGameIoPort(string name, LiberaFxGameIoPortKind kind, int width, bool isColor, bool isBool, double[] initial) =>
            (Name, Kind, Width, IsColor, IsBool, InitialValue) = (name, kind, width, isColor, isBool, initial);
    }

    // Signals and properties by name (docs/design/game-api.md §3.3). Each call takes a LiberaFxName, or a text that becomes one (#593). A Vector3 is a position and a Matrix4x4 a transform in
    // Unity's world, converted once with the effect's coordinate basis; plain numbers are effect space (metres, Y up).
    public sealed partial class LiberaFxEffect
    {
        /// <summary>The Signals and properties of the package, also when nothing plays.</summary>
        public IReadOnlyList<LiberaFxGameIoPort> GetGameIoPorts() =>
            WrongThread(nameof(GetGameIoPorts)) || !package || package.PackageBytes == null || package.PackageBytes.Length == 0
                ? new List<LiberaFxGameIoPort>() : LiberaFxPackage.ReadGameIoPorts(LiberaFxAssetOverride.PlayedPackage(package.PackageBytes));

        // ---- Signals to the effect ----

        public NativeResult SendSignal(string name) => SendSignal(new LiberaFxName(name));

        public NativeResult SendSignal(LiberaFxName name)
        {
            if (RefuseSignal(out var refused)) return refused;
            var current = host;
            if (debugging) return SubmitDebug(2, name: name.Text);
            return SignalSent(current, current.FireGameSignal(name));
        }

        /// <summary>#196 a Signal that carries a value: 1, 2, 3, 4 or 16 numbers as they are (effect space, colours, scalars).
        /// Two Signals in one frame each keep their own value.</summary>
        public NativeResult SendSignal(string name, double[] values) => SendSignal(new LiberaFxName(name), values);

        public NativeResult SendSignal(LiberaFxName name, double[] values) => SendSignalValue(name, values, null);

        public NativeResult SendSignal(string name, float value) => SendSignal(new LiberaFxName(name), value);

        public NativeResult SendSignal(LiberaFxName name, float value) => SendSignal(name, Numbers(value));

        public NativeResult SendSignal(string name, Color color) => SendSignal(new LiberaFxName(name), color);

        public NativeResult SendSignal(LiberaFxName name, Color color) => SendSignal(name, Numbers(color));

        public NativeResult SendSignal(string name, Vector3 worldPosition) => SendSignal(new LiberaFxName(name), worldPosition);

        public NativeResult SendSignal(LiberaFxName name, Vector3 worldPosition) =>
            SendSignalSpatial(name, SpatialValueKind.Position, Numbers(worldPosition));

        public NativeResult SendSignal(string name, Matrix4x4 worldTransform) => SendSignal(new LiberaFxName(name), worldTransform);

        public NativeResult SendSignal(LiberaFxName name, Matrix4x4 worldTransform) =>
            SendSignalSpatial(name, SpatialValueKind.Transform, Numbers(worldTransform));

        /// <summary>#196 a Signal with a spatial value of this kind in Unity coordinates: 3 numbers for Position, Vector and
        /// Direction, 16 (row-major) for Transform, 4 for Rotation, 1 to 4 for Length.</summary>
        public NativeResult SendSignalSpatial(string name, SpatialValueKind kind, double[] values) => SendSignalSpatial(new LiberaFxName(name), kind, values);

        public NativeResult SendSignalSpatial(LiberaFxName name, SpatialValueKind kind, double[] values) =>
            SendSignalValue(name, values, kind);

        private NativeResult SendSignalValue(LiberaFxName name, double[] values, SpatialValueKind? kind)
        {
            if (RefuseSignal(out var refused)) return refused;
            if (debugging) return NativeResult.Busy;
            var current = host;
            return SignalSent(current, current.FireGameSignal(name, values, kind));
        }

        private bool RefuseSignal(out NativeResult result)
        {
            result = WrongThread(nameof(SendSignal)) || scriptActionDepth != 0 ? NativeResult.Busy :
                host == null || rootFinished || effectForced ? NativeResult.NotReady : NativeResult.Ok;
            return result != NativeResult.Ok;
        }

        private NativeResult SignalSent(NativeSpawnableHost current, NativeResult result)
        {
            DrainEvents(current);
            return host != current || result == NativeResult.Ok ? NativeResult.Ok : Report(result, "Signal failed: " + result + ".");
        }

        // ---- Properties ----

        /// <summary>Sets an Input Property to 1, 2, 3, 4 or 16 numbers as they are. The playing effect reads it in its next step; one
        /// that does not play yet starts with it. The value stays over Stop, Restart and Play until <see cref="ClearProperty"/>;
        /// it is not saved with the object.</summary>
        public NativeResult SetProperty(string name, double[] values) => SetProperty(new LiberaFxName(name), values);

        public NativeResult SetProperty(LiberaFxName name, double[] values) => SetPropertyValue(name, values, null);

        public NativeResult SetProperty(string name, bool value) => SetProperty(new LiberaFxName(name), value);

        public NativeResult SetProperty(LiberaFxName name, bool value) => SetProperty(name, Numbers(value ? 1 : 0));

        public NativeResult SetProperty(string name, float value) => SetProperty(new LiberaFxName(name), value);

        public NativeResult SetProperty(LiberaFxName name, float value) => SetProperty(name, Numbers(value));

        public NativeResult SetProperty(string name, Color color) => SetProperty(new LiberaFxName(name), color);

        public NativeResult SetProperty(LiberaFxName name, Color color) => SetProperty(name, Numbers(color));

        public NativeResult SetProperty(string name, Vector3 worldPosition) => SetProperty(new LiberaFxName(name), worldPosition);

        public NativeResult SetProperty(LiberaFxName name, Vector3 worldPosition) =>
            SetPropertySpatial(name, SpatialValueKind.Position, Numbers(worldPosition));

        public NativeResult SetProperty(string name, Matrix4x4 worldTransform) => SetProperty(new LiberaFxName(name), worldTransform);

        public NativeResult SetProperty(LiberaFxName name, Matrix4x4 worldTransform) =>
            SetPropertySpatial(name, SpatialValueKind.Transform, Numbers(worldTransform));

        /// <summary>#162 an Input Property with a spatial value of this kind in Unity coordinates (like the Owner Matrix): 3
        /// numbers for Position, Vector and Direction, 16 (row-major) for Transform, 4 for Rotation, 1 to 4 for Length.</summary>
        public NativeResult SetPropertySpatial(string name, SpatialValueKind kind, double[] values) => SetPropertySpatial(new LiberaFxName(name), kind, values);

        public NativeResult SetPropertySpatial(LiberaFxName name, SpatialValueKind kind, double[] values) =>
            SetPropertyValue(name, values, kind);

        private NativeResult SetPropertyValue(LiberaFxName name, double[] values, SpatialValueKind? kind)
        {
            if (WrongThread(nameof(SetProperty))) return NativeResult.Busy;
            var problem = string.Empty;
            var result = TakesProperties ? GiveProperty(host, name, values, kind) : CheckGameValue(name, values, kind, out problem);
            if (result != NativeResult.Ok)
            {
                if (problem.Length == 0 && CheckGameValue(name, values, kind, out problem) == NativeResult.Ok)
                    problem = "Setting the property " + name + " failed: " + result + ".";
                return Report(result, problem);
            }
            KeepGameValue(name, values, kind);
            return result;
        }

        // LiberaFxEffect.GameValues.cs has the rest of them.

        // ---- What this effect gives its Input Properties to start with (#424) ----

        [Serializable]
        private struct InitialProperty
        {
            public string name;
            public double[] values;
        }
        // The Inspector shows them with the type of the property (LiberaFxEffectEditor).
        [SerializeField, HideInInspector] private List<InitialProperty> initialProperties = new List<InitialProperty>();

        /// <summary>#424: what this effect gives an Input Property to start with, in place of the package's Initial value: 1 to 4
        /// numbers as they are. It is saved with the object. The value of SetProperty goes before it, and
        /// ClearProperty goes back to it. A World Position and a Matrix have none.</summary>
        public NativeResult SetInitialProperty(string name, double[] values)
        {
            if (WrongThread(nameof(SetInitialProperty))) return NativeResult.Busy;
            if (string.IsNullOrEmpty(name) || values == null || values.Length == 0 || values.Length > 4) return NativeResult.InvalidArgument;
            // Without a package the value waits for one.
            var ports = GetGameIoPorts();
            if (ports.Count != 0)
            {
                var width = 0;
                foreach (var port in ports) if (port.Name == name && port.InitialValue != null) width = port.Width;
                if (width != values.Length) return width == 0 ? NativeResult.NodeNotFound : NativeResult.InvalidValueType;
            }
            var result = host == null ? NativeResult.Ok : host.SetStartGameProperty(name, values);
            if (result != NativeResult.Ok) return result;
            var own = new InitialProperty { name = name, values = (double[])values.Clone() };
            var at = initialProperties.FindIndex(item => item.name == name);
            if (at < 0) initialProperties.Add(own);
            else initialProperties[at] = own;
            return result;
        }

        public NativeResult SetInitialProperty(string name, bool value) => SetInitialProperty(name, Numbers(value ? 1 : 0));

        public NativeResult SetInitialProperty(string name, float value) => SetInitialProperty(name, Numbers(value));

        public NativeResult SetInitialProperty(string name, Color color) => SetInitialProperty(name, Numbers(color));

        /// <summary>#424: the Input Property starts with the package's Initial value again.</summary>
        public NativeResult ClearInitialProperty(string name)
        {
            if (WrongThread(nameof(ClearInitialProperty))) return NativeResult.Busy;
            if (initialProperties.RemoveAll(item => item.name == name) != 0) host?.SetStartGameProperty(name, null);
            return NativeResult.Ok;
        }

        // A value for a property that this package does not have, or has with another type, waits for a package that does.
        private void ApplyInitialProperties(NativeSpawnableHost target)
        {
            foreach (var item in initialProperties)
                if (item.values != null && item.values.Length != 0) target.SetStartGameProperty(item.name, item.values);
        }

        /// <summary>The Inspector changed the list: the playing effect follows.</summary>
        internal void RefreshInitialProperties()
        {
            if (host == null) return;
            foreach (var port in GetGameIoPorts())
                if (port.InitialValue != null) host.SetStartGameProperty(port.Name, initialProperties.Find(item => item.name == port.Name).values);
        }

        /// <summary>Drops the value of <see cref="SetProperty(string, double[])"/>. The Input Property is back to what the object gives it (<see cref="SetInitialProperty(string, double[])"/>, else the
        /// package's Initial value); the next step reads it.</summary>
        public NativeResult ClearProperty(string name) => ClearProperty(new LiberaFxName(name));

        public NativeResult ClearProperty(LiberaFxName name)
        {
            if (WrongThread(nameof(ClearProperty))) return NativeResult.Busy;
            if (gameValues.Remove(name) && !TakesProperties) return NativeResult.Ok;
            if (TakesProperties) return host.ClearGameProperty(name);
            var ports = GetGameIoPorts();
            return ports.Count == 0 || InputProperty(ports, name.Text).HasValue ? NativeResult.Ok : NativeResult.NodeNotFound;
        }

        /// <summary>Drops every value of <see cref="SetProperty(string, double[])"/>, for example when an object goes back to a pool
        /// of the game.</summary>
        public NativeResult ClearProperties()
        {
            if (WrongThread(nameof(ClearProperties))) return NativeResult.Busy;
            if (TakesProperties)
                foreach (var name in gameValues.Keys) host.ClearGameProperty(name);
            gameValues.Clear();
            return NativeResult.Ok;
        }

        /// <summary>Reads a property as the numbers the effect has. An Output Property gives the last completed step, an Input
        /// Property the value that holds now. False: no such property, another width, or nothing plays. A Vector3 or Matrix4x4
        /// comes back as SetProperty takes it, in Unity's world: the effect's origin is not added.</summary>
        public bool TryGetProperty(string name, out double[] values) => TryGetProperty(new LiberaFxName(name), out values);

        public bool TryGetProperty(LiberaFxName name, out double[] values)
        {
            values = null;
            return !WrongThread(nameof(TryGetProperty)) && host != null && host.GetGameProperty(name, out values) == NativeResult.Ok;
        }

        public bool TryGetProperty(string name, out bool value) => TryGetProperty(new LiberaFxName(name), out value);

        public bool TryGetProperty(LiberaFxName name, out bool value)
        {
            var found = TryGetNumbers(name, 1, out var values);
            value = found && values[0] != 0;
            return found;
        }

        public bool TryGetProperty(string name, out float value) => TryGetProperty(new LiberaFxName(name), out value);

        public bool TryGetProperty(LiberaFxName name, out float value)
        {
            var found = TryGetNumbers(name, 1, out var values);
            value = found ? (float)values[0] : 0;
            return found;
        }

        public bool TryGetProperty(string name, out Color color) => TryGetProperty(new LiberaFxName(name), out color);

        public bool TryGetProperty(LiberaFxName name, out Color color)
        {
            var found = TryGetNumbers(name, 4, out var values);
            color = found ? new Color((float)values[0], (float)values[1], (float)values[2], (float)values[3]) : default;
            return found;
        }

        public bool TryGetProperty(string name, out Vector3 worldPosition) => TryGetProperty(new LiberaFxName(name), out worldPosition);

        public bool TryGetProperty(LiberaFxName name, out Vector3 worldPosition)
        {
            worldPosition = default;
            if (!TryGetNumbers(name, 3, out var values) ||
                !PropertyToWorld(SpatialValueKind.Position, values, out var world)) return false;
            worldPosition = new Vector3((float)world[0], (float)world[1], (float)world[2]);
            return true;
        }

        public bool TryGetProperty(string name, out Matrix4x4 worldTransform) => TryGetProperty(new LiberaFxName(name), out worldTransform);

        public bool TryGetProperty(LiberaFxName name, out Matrix4x4 worldTransform)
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

        private bool TryGetNumbers(LiberaFxName name, int width, out double[] values) =>
            TryGetProperty(name, out values) && values.Length == width;

        // #593: the numbers of one call, so that a call in every frame allocates nothing. Whoever keeps them copies them.
        [ThreadStatic] private static double[] one, three, four, sixteen;

        private static double[] Numbers(double value)
        {
            var values = one ??= new double[1];
            values[0] = value;
            return values;
        }

        private static double[] Numbers(Color color)
        {
            var values = four ??= new double[4];
            (values[0], values[1], values[2], values[3]) = (color.r, color.g, color.b, color.a);
            return values;
        }

        private static double[] Numbers(Vector3 vector)
        {
            var values = three ??= new double[3];
            (values[0], values[1], values[2]) = (vector.x, vector.y, vector.z);
            return values;
        }

        private static double[] Numbers(Matrix4x4 matrix)
        {
            var values = sixteen ??= new double[16];
            for (var index = 0; index < 16; ++index) values[index] = matrix[index / 4, index % 4];
            return values;
        }
    }
}
