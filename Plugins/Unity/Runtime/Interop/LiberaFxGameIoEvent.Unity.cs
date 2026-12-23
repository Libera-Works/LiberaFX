using System;

namespace LiberaFx.Unity
{
    // #290: who sent the event, and the Output Properties that came with it.
    public sealed partial class LiberaFxGameIoEvent
    {
        /// <summary>#290: the effect that sent it. Null for a global Signal whose effect is gone or plays again since.</summary>
        public LiberaFxEffect Effect { get; internal set; }

        /// <summary>#290: which global Signal it is; not valid for an effect's own events.</summary>
        public LiberaFxGlobalId GlobalId { get; internal set; }

        /// <summary>#352: one play of an effect. It is never used again while the game runs, also when the same component plays
        /// again. As in <see cref="LiberaFxGlobals.StateSignal"/>.</summary>
        public ulong EffectId { get; internal set; }

        /// <summary>#352: the instance of a Spawnable Group that sent an Output Signal, counted over all groups of the effect; 0 for
        /// the effect itself.</summary>
        public ulong InstanceNumber { get; internal set; }

        internal NativeGlobalSignal Global; // of a global Signal, and
        internal ulong FromGlobals;         // its store while the handlers of this event run
        internal NativeInstance.NativeSpawnableHostBase Reader; // while the handlers of this event run

        /// <summary>#290: an Output Property of the effect as it was in the step that sent this Signal, as the numbers the effect
        /// has. For a Signal from inside a Spawnable Group: of the instance that sent it. Only inside the handler, also after
        /// Stop there; false after it, after a Restart, for the event of a property, for an unknown name and another type.</summary>
        public bool TryGetProperty(string name, out double[] values)
        {
            values = null;
            if (FromGlobals != 0)
                return UnityInstanceSession.OnMainThread && LiberaFxGlobals.GetEventProperty(FromGlobals, Global, name, out values) == NativeResult.Ok;
            return Reader != null && Reader.HandleOrZero != 0 && UnityInstanceSession.OnMainThread &&
                Reader.GetEventProperty(Native, name, out values) == NativeResult.Ok;
        }

        public bool TryGetProperty(string name, out float value)
        {
            var found = TryGetNumbers(name, 1, out var values);
            value = found ? (float)values[0] : 0;
            return found;
        }

        public bool TryGetProperty(string name, out bool value)
        {
            var found = TryGetNumbers(name, 1, out var values);
            value = found && values[0] != 0;
            return found;
        }

        public bool TryGetProperty(string name, out UnityEngine.Color color)
        {
            var found = TryGetNumbers(name, 4, out var values);
            color = found ? new UnityEngine.Color((float)values[0], (float)values[1], (float)values[2], (float)values[3]) : default;
            return found;
        }

        /// <summary>A place in Unity's world, as LiberaFxEffect.TryGetProperty gives it.</summary>
        public bool TryGetProperty(string name, out UnityEngine.Vector3 worldPosition)
        {
            var found = TryGetWorld(name, SpatialValueKind.Position, 3, out var world);
            worldPosition = found ? new UnityEngine.Vector3((float)world[0], (float)world[1], (float)world[2]) : default;
            return found;
        }

        public bool TryGetProperty(string name, out UnityEngine.Matrix4x4 worldTransform)
        {
            worldTransform = default;
            if (!TryGetWorld(name, SpatialValueKind.Transform, 16, out var world)) return false;
            for (var index = 0; index < 16; ++index) worldTransform[index / 4, index % 4] = (float)world[index];
            return true;
        }

        private bool TryGetNumbers(string name, int width, out double[] values) =>
            TryGetProperty(name, out values) && values.Length == width;

        private bool TryGetWorld(string name, SpatialValueKind kind, int width, out double[] world)
        {
            world = null;
            if (!TryGetNumbers(name, width, out var values)) return false;
            try { world = (FromGlobals != 0 ? LiberaFxGlobals.Basis : Reader.CoordinateBasis).Convert(kind, true, values); }
            catch (ArgumentException) { return false; }
            return true;
        }
    }
}
