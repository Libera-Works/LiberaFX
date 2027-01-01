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

        // What Core says to a call of the game: CheckCall before a play; Refused returns why, and the log says what the call got wrong, each
        // mistake once per play.
        private NativeResult CheckCall(uint kind, LiberaFxName name, double[] values, SpatialValueKind? space) =>
            NativePlayer.CheckCall(kind, name, values, space, PlayedBytes);

        private NativeResult Refused(uint kind, LiberaFxName name, double[] values, SpatialValueKind? space, NativeResult why)
        {
            if (Application.isPlaying && !manualPreviewTime) HavePlayer(); // it knows what the log has said
            var problem = NativePlayer.Refused(player, kind, name, values, space, PlayedBytes, why);
            if (problem.Length != 0) Debug.LogWarning("LIBERA FX " + ShownName + ": " + problem, this);
            return why;
        }

        private string ShownName => package && package.name.Length != 0 ? name + " (" + package.name + ")" : name;
        private byte[] PlayedBytes => package ? LiberaFxDevelopment.PlayedPackage(package.PackageBytes) : null;

        // Often called in every frame: the same property keeps its array.
        private void KeepGameValue(LiberaFxName name, double[] values, SpatialValueKind? kind)
        {
            if (!gameValues.TryGetValue(name, out var own)) gameValues.Add(name, own = new GameValue());
            if (own.values == null || own.values.Length != values.Length) own.values = new double[values.Length];
            Array.Copy(values, own.values, values.Length);
            own.kind = kind;
            own.toldOf = null;
        }

        // Before the first step, so what is born at time 0 has them.
        private void ApplyGameValues(NativeSpawnableHost target)
        {
            if (gameValues.Count == 0) return;
            foreach (var item in gameValues)
            {
                var result = GiveProperty(target, item.Key, item.Value.values, item.Value.kind);
                if (result == NativeResult.Ok || item.Value.toldOf == package) continue;
                item.Value.toldOf = package;
                Debug.LogWarning("LIBERA FX " + ShownName + ": " + NativePlayer.Refused(0, LiberaNative.LIBERA_GAME_CALL_SET_PROPERTY, item.Key, item.Value.values,
                    item.Value.kind, PlayedBytes, result) + " The value waits for a package that takes it.", this);
            }
        }
    }
}
