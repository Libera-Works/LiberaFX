using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Runs after ordinary LateUpdate has copied camera/pose inputs. One executor
    // for all components, never Task.Run or a native worker pool per component.
    [DefaultExecutionOrder(32000)]
    internal sealed unsafe class LiberaFxSharedSimulation : MonoBehaviour
    {
        private const int MaximumEffects = 1024;
        // #109: the platform profile's maxEffects (at the profile's default tier), capped at the reserved 1024.
        private static uint ProfiledMaximumEffects => (uint)Math.Min((ulong)MaximumEffects, LiberaFxRuntimeProfile.Limit(
            LiberaFxRuntimeProfile.MaxEffects, LiberaFxRuntimeProfile.Tier(default), (ulong)MaximumEffects));
        private struct Pending
        {
            internal LiberaFxSpawnableComponent component;
            internal NativeSpawnableHost host;
            internal double time, delta;
        }
        private sealed class Prepared
        {
            internal byte[] bytes;
            internal PreparedHostOptions options;
            internal NativePreparedHostPool pool;
            internal NativeResult result;
        }
        private static LiberaFxSharedSimulation instance;
        private readonly List<Prepared> prepared = new List<Prepared>();
        private readonly Pending[] pending = new Pending[MaximumEffects], ready = new Pending[MaximumEffects];
        private readonly SharedEffectFrame[] frames = new SharedEffectFrame[MaximumEffects];
        private int count;
        private ulong world;
        private bool running;
        // World Field glue: the effects' host coordinates (taken from the hosts that advance).
        private CoordinateBasis basis = CoordinateBasis.Unity;
        private readonly FieldPhysicsEvent[] physics = new FieldPhysicsEvent[256];
        private readonly List<Collider> overlapped = new List<Collider>();
        private readonly HashSet<Rigidbody> pushed = new HashSet<Rigidbody>();
        private static readonly Collider[] overlapBuffer = new Collider[256];
        internal static int LastPhysicsEventCount { get; private set; }
        private void Awake()
        {
            NativeInstance.Check(PreparedNative.libera_effect_world_create(ProfiledMaximumEffects, 4, out world));
        }
        private static bool SameBytes(byte[] left, byte[] right)
        {
            if (left == null || right == null || left.Length != right.Length) return false;
            for (var i = 0; i < left.Length; ++i) if (left[i] != right[i]) return false;
            return true;
        }
        private static LiberaFxSharedSimulation Ensure()
        {
            if (instance) return instance;
            var owner = new GameObject("LIBERA FX Shared Simulation") { hideFlags = HideFlags.HideAndDontSave };
            DontDestroyOnLoad(owner);
            instance = owner.AddComponent<LiberaFxSharedSimulation>();
            return instance;
        }
        internal static NativeResult Prewarm(byte[] bytes, PreparedHostOptions options)
        {
            var owner = Ensure();
            foreach (var entry in owner.prepared)
                if (SameBytes(entry.bytes, bytes) && entry.options.capacity == options.capacity &&
                    entry.options.preparationWorkers == options.preparationWorkers &&
                    entry.options.eventCapacity == options.eventCapacity && entry.options.instructionBudget == options.instructionBudget)
                    return entry.result;
            if (owner.prepared.Count >= 64) return NativeResult.InsufficientWork;
            var next = new Prepared { bytes = (byte[])bytes.Clone(), options = options };
            next.result = NativePreparedHostPool.Create(bytes, options, out next.pool);
            if (next.result != NativeResult.Ok && next.result != NativeResult.UnsupportedBinary) return next.result;
            owner.prepared.Add(next);
            return next.result;
        }
        internal static NativeResult Acquire(byte[] bytes, PreparedHostOptions options, out NativeSpawnableHost host)
        {
            host = null;
            if (!instance) return NativeResult.NotReady;
            foreach (var entry in instance.prepared)
                if (SameBytes(entry.bytes, bytes) && entry.options.capacity == options.capacity &&
                    entry.options.preparationWorkers == options.preparationWorkers &&
                    entry.options.eventCapacity == options.eventCapacity && entry.options.instructionBudget == options.instructionBudget)
                    return entry.pool == null ? entry.result : entry.pool.Acquire(out host);
            return NativeResult.NotReady;
        }
        internal static bool Queue(LiberaFxSpawnableComponent component, NativeSpawnableHost host, double time, double delta)
        {
            var owner = Ensure();
            if (owner.running || owner.count == MaximumEffects) return false;
            if (owner.world == 0)
                NativeInstance.Check(PreparedNative.libera_effect_world_create(ProfiledMaximumEffects, 4, out owner.world));
            for (var i = 0; i < owner.count; ++i)
                if (ReferenceEquals(owner.pending[i].host, host)) return false;
            owner.pending[owner.count++] = new Pending { component = component, host = host, time = time, delta = delta };
            return true;
        }
        private void LateUpdate()
        {
            if (count == 0) return;
            var valid = 0;
            for (var i = 0; i < count; ++i)
            {
                var next = pending[i]; pending[i] = default;
                if (!next.component || !next.component.SharedFrameIsCurrent(next.host)) continue;
                if (valid == 0) basis = next.host.CoordinateBasis;
                ready[valid] = next;
                frames[valid++] = new SharedEffectFrame { host = next.host.RuntimeHandle, time = next.time, delta = next.delta };
            }
            count = 0;
            running = true;
            try
            {
                NativeResult status;
                fixed (SharedEffectFrame* data = frames)
                    status = PreparedNative.libera_effect_world_advance(world, data, (uint)valid);
                LastPhysicsEventCount = 0;
                if (status == NativeResult.Ok) ApplyPhysicsEvents();
                // Preflight errors execute nothing; fall back per instance on the
                // owner thread. A failed instance never suppresses other effects.
                for (var i = 0; i < valid; ++i)
                {
                    var next = ready[i]; ready[i] = default;
                    if (!next.component || !next.component.SharedFrameIsCurrent(next.host)) continue;
                    next.component.CompleteSharedFrame(next.host, next.time, next.delta,
                        status == NativeResult.Ok ? frames[i].result : next.host.Advance(next.time, next.delta), valid);
                }
            }
            finally { running = false; }
        }
        // Published Fields with "Also push engine physics" push the rigid bodies in reach (§8 part 3):
        // a burst is one velocity change, otherwise an acceleration this frame.
        private void ApplyPhysicsEvents()
        {
            uint total;
            fixed (FieldPhysicsEvent* data = physics)
                if (PreparedNative.libera_effect_world_physics_events(world, ref basis, data, (uint)physics.Length, out total) != NativeResult.Ok) return;
            var count = (int)Math.Min(total, (uint)physics.Length);
            LastPhysicsEventCount = count;
            for (var i = 0; i < count; ++i)
            {
                var e = physics[i];
                if (!(e.radius > 0) || e.strength == 0) continue;
                var center = new Vector3((float)e.position[0], (float)e.position[1], (float)e.position[2]);
                var axis = new Vector3((float)e.direction[0], (float)e.direction[1], (float)e.direction[2]);
                var hits = Physics.OverlapSphereNonAlloc(center, (float)e.radius, overlapBuffer, ~0, QueryTriggerInteraction.Ignore);
                pushed.Clear();
                for (var h = 0; h < hits; ++h)
                {
                    var body = overlapBuffer[h].attachedRigidbody;
                    if (!body || body.isKinematic || !pushed.Add(body)) continue;
                    var offset = body.worldCenterOfMass - center;
                    var weight = Mathf.Clamp01(1f - offset.magnitude / (float)e.radius);
                    var direction = e.forceMode == 1 ? axis : e.forceMode == 2 ? Vector3.Cross(axis, offset).normalized : -offset.normalized;
                    var push = direction * (float)e.strength * weight;
                    body.AddForce(push, e.impulse != 0 ? ForceMode.VelocityChange : ForceMode.Acceleration);
                }
            }
        }
        // Tags as UTF-8 C strings (at most 64), freed after the call.
        private static NativeResult WithTags(IReadOnlyList<string> tags, Func<IntPtr[], int, NativeResult> call)
        {
            var pointers = new IntPtr[Math.Max(1, Math.Min(64, tags?.Count ?? 0))];
            var used = 0;
            try
            {
                if (tags != null)
                    foreach (var tag in tags)
                    {
                        if (string.IsNullOrEmpty(tag) || used == 64) continue;
                        var bytes = Encoding.UTF8.GetBytes(tag);
                        var memory = Marshal.AllocHGlobal(bytes.Length + 1);
                        Marshal.Copy(bytes, 0, memory, bytes.Length);
                        Marshal.WriteByte(memory, bytes.Length, 0);
                        pointers[used++] = memory;
                    }
                return call(pointers, used);
            }
            finally { for (var i = 0; i < used; ++i) Marshal.FreeHGlobal(pointers[i]); }
        }
        // W7a (Libera Field Source): a shape stays registered until removed.
        internal static bool SetExternalShape(ulong id, IReadOnlyList<string> tags, ExternalFieldShape shape)
        {
            var owner = Ensure();
            if (owner.world == 0) return false;
            return WithTags(tags, (pointers, used) =>
            {
                fixed (IntPtr* data = pointers)
                    return PreparedNative.libera_effect_world_set_external_shape(owner.world, id, data, (uint)used, ref shape, ref owner.basis);
            }) == NativeResult.Ok;
        }
        internal static void RemoveExternalShape(ulong id)
        {
            if (instance && instance.world != 0) PreparedNative.libera_effect_world_remove_external_shape(instance.world, id);
        }
        // W7b (Libera Field Receiver): the published Fields of the last Libera frame.
        internal static bool QueryFields(IReadOnlyList<string> tags, uint mode, uint combine, Vector3 position, out FieldQueryResult result)
        {
            result = default;
            if (!instance || instance.world == 0) return false;
            var owner = instance;
            var found = default(FieldQueryResult);
            var status = WithTags(tags, (pointers, used) =>
            {
                double* p = stackalloc double[3];
                p[0] = position.x; p[1] = position.y; p[2] = position.z;
                fixed (IntPtr* data = pointers)
                    return PreparedNative.libera_effect_world_query_fields(owner.world, data, (uint)used, mode, combine, p, ref owner.basis, out found);
            });
            result = found;
            return status == NativeResult.Ok;
        }
        private void OnDestroy()
        {
            if (world != 0) { PreparedNative.libera_effect_world_release(world); world = 0; }
            foreach (var entry in prepared) entry.pool?.CloseWhenIdle();
            prepared.Clear();
            if (instance == this) instance = null;
        }
    }
}
