using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #290 (docs/design/game-api.md §11): what the game gave the Input Properties. The values belong to the object, not to one play:
    // they wait for Play, and stay until ClearProperty.
    public sealed partial class LiberaFxEffect
    {
        private sealed class GameValue
        {
            public double[] values;
            public SpatialValueKind? kind; // in Unity's world: converted when it is given to a play
            public LiberaFxEffectAsset toldOf; // the package that cannot take it, once the console says so
        }
        private readonly Dictionary<LiberaFxName, GameValue> gameValues = new Dictionary<LiberaFxName, GameValue>();

        private bool TakesProperties => host != null && !rootFinished && !effectForced;

        private static NativeResult GiveProperty(NativeSpawnableHost target, LiberaFxName name, double[] values, SpatialValueKind? kind) =>
            kind.HasValue ? target.SetGameSpatialProperty(name, kind.Value, values) : target.SetGameProperty(name, values);

        private static LiberaFxGameIoPort? InputProperty(IReadOnlyList<LiberaFxGameIoPort> ports, string name)
        {
            foreach (var port in ports)
                if (port.Kind == LiberaFxGameIoPortKind.InputProperty && port.Name == name) return port;
            return null;
        }

        // Often called in every frame: the same property keeps its array.
        private void KeepGameValue(LiberaFxName name, double[] values, SpatialValueKind? kind)
        {
            if (!gameValues.TryGetValue(name, out var own)) gameValues.Add(name, own = new GameValue());
            if (own.values == null || own.values.Length != values.Length) own.values = new double[values.Length];
            Array.Copy(values, own.values, values.Length);
            own.kind = kind;
            own.toldOf = null;
        }

        // Without a package the value waits for one.
        private NativeResult CheckGameValue(LiberaFxName name, double[] values, SpatialValueKind? kind, out string problem)
        {
            problem = "A property needs a name and 1, 2, 3, 4 or 16 finite numbers.";
            if (name == default || values == null || (values.Length != 16 && (values.Length < 1 || values.Length > 4)))
                return NativeResult.InvalidArgument;
            foreach (var value in values)
                if (double.IsNaN(value) || double.IsInfinity(value)) return NativeResult.InvalidArgument;
            problem = kind + " takes another number of values than " + values.Length + ".";
            var fits = kind switch
            {
                null => true,
                SpatialValueKind.Transform => values.Length == 16,
                SpatialValueKind.Rotation => values.Length == 4,
                SpatialValueKind.Length => values.Length <= 4,
                _ => values.Length == 3
            };
            if (!fits) return NativeResult.InvalidArgument;
            var ports = GetGameIoPorts();
            return ports.Count == 0 ? NativeResult.Ok : Fits(ports, name, values, out problem);
        }

        private static NativeResult Fits(IReadOnlyList<LiberaFxGameIoPort> ports, LiberaFxName name, double[] values, out string problem)
        {
            problem = "The effect has no Input Property " + name + ".";
            if (!(InputProperty(ports, name.Text) is { } port)) return NativeResult.NodeNotFound;
            problem = "The Input Property " + name + " is a " + TypeName(port.Width, port.IsBool, port.IsColor) + ", and the value is a " +
                TypeName(values.Length, false, false) + ".";
            return port.Width == values.Length ? NativeResult.Ok : NativeResult.InvalidValueType;
        }

        private static string TypeName(int width, bool isBool, bool isColor) =>
            isBool ? "Bool" : isColor ? "Color" : width == 1 ? "Float" : width == 16 ? "Matrix" : "Vector" + width;

        // Before the first step, so what is born at time 0 has them.
        private void ApplyGameValues(NativeSpawnableHost target)
        {
            if (gameValues.Count == 0) return;
            var ports = GetGameIoPorts();
            foreach (var item in gameValues)
            {
                if (Fits(ports, item.Key, item.Value.values, out var problem) == NativeResult.Ok)
                {
                    var result = GiveProperty(target, item.Key, item.Value.values, item.Value.kind);
                    if (result == NativeResult.Ok) continue;
                    problem = "Setting the property " + item.Key + " failed: " + result + ".";
                }
                if (item.Value.toldOf == package) continue;
                item.Value.toldOf = package;
                Debug.LogWarning("LiberaFx: " + problem + " The value waits for a package that takes it.", this);
            }
        }
    }
}
