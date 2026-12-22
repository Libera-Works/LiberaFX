using System;
using System.Collections.Generic;
using System.Globalization;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Game-facing control: Finish, termination, signals, properties, owner matrix, instance targets, values and payloads.
    public sealed partial class LiberaFxSpawnableComponent
    {
        /// <summary>
        /// The soft end: emission stops, Owner Destroy reaches the live instances, and once everything has ended On
        /// Destroy fires and the effect is finished. Stop is another operation: at once, without either.
        /// </summary>
        public NativeResult Finish() => Finish(-1f);

        /// <summary>Finish that ends at the latest <paramref name="seconds"/> of effect time from now; 0 = now, negative = no limit.</summary>
        public NativeResult Finish(float seconds)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            if (debugging) return SubmitDebug(3, time: seconds);
            var result = current.Finish(seconds);
            DrainEvents(current);
            return host != current ? NativeResult.Ok :
                result == NativeResult.Ok ? result : Report(result, "Finish failed: " + result + ".");
        }

        // Whole effect, including root GPU and all generated children. This
        // component is the public owner; no extra author-added component needed.
        public NativeResult ForceTerminate() => ForceTerminateScope(null, 0);

        public NativeResult ForceTerminateChild(byte[] containerId, ulong instanceId)
        {
            if (containerId == null || containerId.Length != 16 || instanceId == 0)
                return NativeResult.InvalidArgument;
            return ForceTerminateScope(containerId, instanceId);
        }

        private NativeResult ForceTerminateScope(byte[] containerId, ulong instanceId)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            if (debugPending) return NativeResult.Busy;
            if (ownerThreadId != System.Threading.Thread.CurrentThread.ManagedThreadId) return NativeResult.Busy;
            var wholeEffect = containerId == null;
            var result = NativeResult.QueueRejected;
            for (var attempt = 0; attempt < 16; ++attempt)
            {
                result = wholeEffect ? current.ForceTerminate() :
                    current.ForceTerminateChild(containerId, instanceId);
                if (result == NativeResult.Ok)
                {
                    if (wholeEffect)
                    {
                        effectForced = rootFinished = true;
                        ReleaseAllScopes();
                    }
                    else
                    {
                        cancelledBatchScopes.Add(ScopeKey(containerId, instanceId));
                        ReleaseChildScope(ScopeKey(containerId, instanceId));
                    }
                }
                if (host != current) return NativeResult.Ok;
                DrainEvents(current); // handles cleanup before forwarding kind 5
                if (host != current) return NativeResult.Ok;
                if (result != NativeResult.QueueRejected) break;
            }
            return result == NativeResult.Ok ? result : Report(result, "Force termination failed: " + result + ".");
        }

        // nodeGuid names user logic, not a fixed End mode or natural Destroy.
        public NativeResult NotifyEndRequest(string nodeGuid)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            if (debugging) return SubmitDebug(4, node: nodeGuid);
            if (ownerThreadId != System.Threading.Thread.CurrentThread.ManagedThreadId) return NativeResult.Busy;
            var result = current.NotifyEndRequest(nodeGuid);
            DrainEvents(current);
            return host != current || result == NativeResult.Ok ? NativeResult.Ok :
                Report(result, "End request notification failed: " + result + ".");
        }

        public NativeResult NotifyChildEndRequest(byte[] containerId, ulong instanceId, string nodeGuid)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            if (debugging) return SubmitDebug(4, node: nodeGuid, container: containerId, instance: instanceId);
            if (ownerThreadId != System.Threading.Thread.CurrentThread.ManagedThreadId) return NativeResult.Busy;
            var result = current.NotifyChildEndRequest(containerId, instanceId, nodeGuid);
            DrainEvents(current);
            return host != current || result == NativeResult.Ok ? NativeResult.Ok :
                Report(result, "Child End request notification failed: " + result + ".");
        }

        public NativeResult DispatchSignal(string nodeGuid)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            if (debugging) return SubmitDebug(1, node: nodeGuid);
            var result = current.DispatchSignal(nodeGuid);
            DrainEvents(current);
            return host != current ? NativeResult.Ok :
                result == NativeResult.Ok ? result : Report(result, "Signal dispatch failed: " + result + ".");
        }

        public NativeResult SetNodeParameter(string containerGuid, string nodeGuid,
            uint inputSlot, uint component, bool isInt32, int intValue, double floatValue)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            return current.SetNodeParameter(containerGuid, nodeGuid, inputSlot, component, isInt32, intValue, floatValue);
        }

        public NativeResult ApplyParameterDelta(byte[] jsonUtf8)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            return current.ApplyParameterDelta(jsonUtf8);
        }

        public NativeResult FireGameSignal(string name)
        {
            if (scriptActionDepth != 0)
            {
                return NativeResult.Busy;
            }
            var current = host;
            if (current == null) return NativeResult.NotReady;
            if (debugging) return SubmitDebug(2, name: name);
            var result = current.FireGameSignal(name);
            DrainEvents(current);
            return host != current ? NativeResult.Ok :
                result == NativeResult.Ok ? result : Report(result, "Game signal failed: " + result + ".");
        }

        /// <summary>#196 fires an Input Signal that carries a value: 1, 2, 3, 4 or 16 values as they are (effect
        /// space, colours, scalars). Two firings in one frame each keep their own value.</summary>
        public NativeResult FireGameSignal(string name, double[] values) => FireGameSignalValue(name, values, null);

        public NativeResult FireGameSignal(string name, float value) => FireGameSignal(name, new double[] { value });

        public NativeResult FireGameSignal(string name, Color color) =>
            FireGameSignal(name, new double[] { color.r, color.g, color.b, color.a });

        /// <summary>#196 fires a Vector3 or World Position signal with a Unity world position, converted once with the
        /// effect's coordinate basis.</summary>
        public NativeResult FireGameSignalAt(string name, Vector3 worldPosition) =>
            FireGameSpatialSignal(name, SpatialValueKind.Position,
                new double[] { worldPosition.x, worldPosition.y, worldPosition.z });

        /// <summary>#196 fires a signal with a spatial value in Unity coordinates (3 values for Position, Vector and
        /// Direction; 16 row-major for Transform), converted like SetGameSpatialProperty.</summary>
        public NativeResult FireGameSpatialSignal(string name, SpatialValueKind kind, double[] values) =>
            FireGameSignalValue(name, values, kind);

        private NativeResult FireGameSignalValue(string name, double[] values, SpatialValueKind? kind)
        {
            if (scriptActionDepth != 0) return NativeResult.Busy;
            var current = host;
            if (current == null) return NativeResult.NotReady;
            if (debugging) return NativeResult.Busy;
            var result = current.FireGameSignal(name, values, kind);
            DrainEvents(current);
            return host != current ? NativeResult.Ok :
                result == NativeResult.Ok ? result : Report(result, "Game signal failed: " + result + ".");
        }

        public NativeResult SetGameProperty(string name, bool value) =>
            SetGameProperty(name, new double[] { value ? 1 : 0 });

        public NativeResult SetGameProperty(string name, double[] values)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            var result = current.SetGameProperty(name, values);
            return result == NativeResult.Ok ? result : Report(result, "Game property update failed: " + result + ".");
        }

        /// <summary>#162 a spatial Input Property in Unity coordinates, converted with the effect's coordinate basis
        /// (like the Owner Matrix). 3 values for Position, Vector and Direction; 16 (row-major) for Transform.</summary>
        public NativeResult SetGameSpatialProperty(string name, SpatialValueKind kind, double[] values)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            var result = current.SetGameSpatialProperty(name, kind, values);
            return result == NativeResult.Ok ? result : Report(result, "Game property update failed: " + result + ".");
        }

        // #162 the other way: a value the effect hands out (Output Property values, root values) is effect space
        // (metres, Y up, relative to the effect's origin O). This gives it in Unity world coordinates with this
        // component's basis: Position and Transform also get O back; Vector and Direction only turn (Vector scales).
        // 3 values (16 row-major for Transform). Before the effect plays O is the world origin.
        public NativeResult ConvertEffectToWorld(SpatialValueKind kind, double[] effectValues, out double[] worldValues)
        {
            worldValues = null;
            var width = kind == SpatialValueKind.Transform || kind == SpatialValueKind.CanonicalDrawTransform ? 16 : 3;
            if (effectValues == null || effectValues.Length != width) return NativeResult.InvalidArgument;
            var current = host;
            var basis = current != null ? current.CoordinateBasis : coordinateBasis;
            double[] converted;
            try { converted = basis.Convert(kind, true, effectValues); }
            catch (ArgumentException) { return NativeResult.InvalidArgument; }
            var origin = new double[3];
            if (current != null && current.GetHostOrigin(origin, out _) != NativeResult.Ok) origin = new double[3];
            if (kind == SpatialValueKind.Position)
                for (var axis = 0; axis < 3; ++axis) converted[axis] += origin[axis];
            else if (width == 16)
                for (var axis = 0; axis < 3; ++axis) converted[axis * 4 + 3] += origin[axis];
            worldValues = converted;
            return NativeResult.Ok;
        }

        // #162 an effect-space position (metres, Y up, relative to the effect's origin) as a Unity world position.
        public Vector3 EffectPositionToWorld(Vector3 effectPosition)
        {
            ConvertEffectToWorld(SpatialValueKind.Position,
                new double[] { effectPosition.x, effectPosition.y, effectPosition.z }, out var world);
            return new Vector3((float)world[0], (float)world[1], (float)world[2]);
        }

        public NativeResult SetOwnerMatrix(double[] values)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            var result = current.SetOwnerMatrix(values);
            return result == NativeResult.Ok ? result : Report(result, "Owner matrix update failed: " + result + ".");
        }


        // #144 stage 5: the effect's origin O (world position) for the next start instead of the owner's position.
        // Call it before Play; it applies to effects that read Owner Matrix (others keep O at the world origin) and
        // stays until ClearEffectOrigin. Inside the effect positions are relative to O.
        private Vector3d? effectOriginOverride;

        public void SetEffectOrigin(double x, double y, double z) => effectOriginOverride = new Vector3d(x, y, z);

        public void SetEffectOrigin(Vector3 worldPosition) =>
            SetEffectOrigin(worldPosition.x, worldPosition.y, worldPosition.z);

        public void ClearEffectOrigin() => effectOriginOverride = null;

        private readonly struct Vector3d
        {
            public readonly double x, y, z;
            public Vector3d(double x, double y, double z) { this.x = x; this.y = y; this.z = z; }
        }

        public NativeResult SetOwnerMatrix(Matrix4x4 matrix)
        {
            var values = new double[16];
            for (var row = 0; row < 4; row++)
                for (var column = 0; column < 4; column++) values[row * 4 + column] = matrix[row, column];
            return SetOwnerMatrix(values);
        }

        // Writes this GameObject's transform into the Owner Matrix now. Playback already does this before
        // every advance; call it after moving the object when the new transform is needed sooner.
        public NativeResult SynchronizeOwnerTransform()
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            frameInputs ??= new NativeFrameInputs();
            var result = SampleOwner();
            return result != NativeResult.Ok ? result : frameInputs.Publish(current);
        }

        private NativeSpawnableHost ownerPortHost;
        private bool ownerPortPresent;

        // Which owner ports the package has (#112 Post Process registration); Core writes the Owner Matrix itself.
        private NativeResult ScanOwnerPorts(NativeSpawnableHost current)
        {
            if (!ReferenceEquals(ownerPortHost, current))
            {
                ownerPortPresent = false;
                postProcessPresent = false;
                for (var index = 0u; index < 256; index++)
                {
                    var result = current.GetGameIoPortName(index, out var name);
                    if (result == NativeResult.InvalidArgument)
                    {
                        break;
                    }
                    if (result != NativeResult.Ok)
                    {
                        return result;
                    }
                    if (name == "OwnerMatrix")
                    {
                        ownerPortPresent = true;
                    }
                    else if (name != null && name.StartsWith(PostProcessPortPrefix, StringComparison.Ordinal))
                    {
                        postProcessPresent = true;
                    }
                }
                ownerPortHost = current;
                UpdatePostProcessRegistration();
            }
            return NativeResult.Ok;
        }


        public NativeResult GetInstanceTarget(byte[] container, ulong instance, out ulong generation)
        {
            generation = 0;
            return host == null ? NativeResult.NotReady : host.GetInstanceTarget(container, instance, out generation);
        }

        public NativeResult SetInstanceProperty(ulong generation, byte[] container, ulong instance,
            string name, double[] values) => host == null ? NativeResult.NotReady :
            host.SetInstanceProperty(generation, container, instance, name, values);

        public NativeResult GetInstanceProperty(ulong generation, byte[] container, ulong instance,
            string name, out double[] values)
        {
            values = null;
            return host == null ? NativeResult.NotReady :
                host.GetInstanceProperty(generation, container, instance, name, out values);
        }

        public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, string name)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            if (debugging) return NativeResult.Busy;
            var result = current.FireInstanceSignal(generation, container, instance, name);
            DrainEvents(current);
            return host != current ? NativeResult.Ok : result;
        }

        /// <summary>#196 an Instance Input Signal with a value; kind null keeps the values as they are, otherwise they
        /// are Unity coordinates converted like FireGameSpatialSignal.</summary>
        public NativeResult FireInstanceSignal(ulong generation, byte[] container, ulong instance, string name,
            double[] values, SpatialValueKind? kind = null)
        {
            var current = host;
            if (current == null) return NativeResult.NotReady;
            if (debugging) return NativeResult.Busy;
            var result = current.FireInstanceSignal(generation, container, instance, name, values, kind);
            DrainEvents(current);
            return host != current ? NativeResult.Ok : result;
        }

        public NativeResult PopCpuParticleEvent(out CpuParticleEvent particleEvent, out bool hasEvent)
        {
            return PopScopedCpuParticleEvent(null, 0, out particleEvent, out hasEvent);
        }

        public NativeResult PopScopedCpuParticleEvent(byte[] containerId, ulong instanceId,
            out CpuParticleEvent particleEvent, out bool hasEvent)
        {
            particleEvent = default;
            hasEvent = false;
            var current = host;
            if (current == null) return NativeResult.NotReady;
            if (debugPending || ownerThreadId != System.Threading.Thread.CurrentThread.ManagedThreadId)
                return NativeResult.Busy;
            return current.PopCpuParticleEvent(containerId, instanceId, out particleEvent, out hasEvent);
        }

        public NativeResult ReadRootValue(string nodeGuid, out NativeValue value)
        {
            if (host == null) { value = default; return NativeResult.NotReady; }
            return host.ReadRootValue(nodeGuid, out value);
        }

        public NativeResult ReadChildValue(byte[] containerId, ulong instanceId,
            string nodeGuid, out NativeValue value)
        {
            if (host == null) { value = default; return NativeResult.NotReady; }
            return host.ReadChildValue(containerId, instanceId, nodeGuid, out value);
        }

        public NativeResult GetTemplateCount(out ulong count)
        {
            if (host == null) { count = 0; return NativeResult.NotReady; }
            return host.GetTemplateCount(out count);
        }

        public NativeResult GetTemplateId(ulong index, out byte[] containerId)
        {
            if (host == null) { containerId = null; return NativeResult.NotReady; }
            return host.GetTemplateId(index, out containerId);
        }

        public NativeResult GetTemplatePayload(byte[] containerId,
            SpawnableTemplatePayloadKind kind, out byte[] payload)
        {
            if (host == null) { payload = null; return NativeResult.NotReady; }
            return host.GetTemplatePayload(containerId, kind, out payload);
        }

        public NativeResult GetRootPayload(SpawnableTemplatePayloadKind kind, out byte[] payload)
        {
            if (host == null) { payload = null; return NativeResult.NotReady; }
            return host.GetRootPayload(kind, out payload);
        }
    }
}
