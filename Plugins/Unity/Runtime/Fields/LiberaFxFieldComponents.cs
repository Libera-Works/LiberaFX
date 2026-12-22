using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // World Field glue for Unity (world-layers.md §8). Libera effects see a Field Source as a
    // tagged shape (Collect External Shapes); a Field Receiver reads the published Fields
    // (Primitive Field) and pushes its Rigidbody.
    public enum LiberaFieldSourceShape { Sphere, Capsule, Box }
    public enum LiberaFieldMatch { AnyTag, AllTags, NoneOfTheTags }
    public enum LiberaFieldCombine { Add, Strongest, Weakest }

    // Published Fields read at a position, in Unity units and axes.
    public struct LiberaFieldSample
    {
        public float influence;
        public bool inside;
        public float distance;
        public int count;
        public Vector3 direction, nearest;
        // Acceleration the Fields push with, in Unity units/s² (the effect basis' units per metre: m/s² at the default
        // basis, #162).
        public Vector3 force;
    }

    // Registers this transform's shape with Libera every frame (W7a), before the shared simulation.
    // Actor Field (#100, docs/design/actor-field.md): one shape per listed bone, a strength multiplier,
    // four Channels effects read, and effects that ignore it. Disabling the component removes its shapes.
    [DefaultExecutionOrder(31000)]
    [AddComponentMenu("LIBERA FX/Libera Field Source")]
    public sealed class LiberaFxFieldSource : MonoBehaviour
    {
        [Tooltip("Libera tags (hierarchical, such as Libera.Hand.Left).")]
        public List<string> tags = new List<string>();
        public LiberaFieldSourceShape shape = LiberaFieldSourceShape.Sphere;
        [Min(0)] public float radius = 0.5f;
        [Tooltip("Capsule height including the caps, along local Y (like a CapsuleCollider).")]
        [Min(0)] public float height = 2f;
        public Vector3 boxSize = Vector3.one;
        [Tooltip("Multiplies the Strength of every Collect External Shapes that reads this source (0 still answers Distance and Channels).")]
        public float strength = 1;
        [Tooltip("Four values effects read as the Channels output of the World Field node (from the nearest shape).")]
        public Vector4 channels = Vector4.zero;
        [Tooltip("Bones (or any transforms) to place one shape each, every frame. Empty: one shape at this transform.")]
        public List<Transform> bones = new List<Transform>();
        [Tooltip("Effects that do not see this source (for example the player's own aura).")]
        public List<LiberaFxSpawnableComponent> ignoredEffects = new List<LiberaFxSpawnableComponent>();
        private readonly List<Vector3> lastPositions = new List<Vector3>();
        private readonly List<bool> hasLast = new List<bool>();
        private readonly ulong[] ignored = new ulong[64];
        private int registeredCount;

        private static ulong nextId = 0x4c46530000000000ul;
        private ulong id;
        // Entry i uses Id + i; sources are 2^20 ids apart.
        private ulong Id => id != 0 ? id : (id = (nextId += 1ul << 20));

        private unsafe void LateUpdate()
        {
            // Effects this source ignores, resolved to their current native instance every frame (a replayed effect is new).
            var ignoredCount = 0;
            foreach (var effect in ignoredEffects)
            {
                var handle = effect ? effect.NativeHostForFields : 0;
                if (handle != 0 && ignoredCount < ignored.Length && System.Array.IndexOf(ignored, handle, 0, ignoredCount) < 0)
                    ignored[ignoredCount++] = handle;
            }
            var entries = Mathf.Max(1, bones.Count);
            while (lastPositions.Count < entries) { lastPositions.Add(Vector3.zero); hasLast.Add(false); }
            for (var entry = 0; entry < entries; ++entry)
            {
                var t = bones.Count > 0 ? bones[entry] : transform;
                if (!t)
                {
                    // A missing bone registers nothing and removes its earlier shape.
                    LiberaFxSharedSimulation.RemoveExternalShape(Id + (ulong)entry);
                    hasLast[entry] = false;
                    continue;
                }
                var position = t.position;
                var velocity = hasLast[entry] && Time.deltaTime > 0 ? (position - lastPositions[entry]) / Time.deltaTime : Vector3.zero;
                lastPositions[entry] = position;
                hasLast[entry] = true;
                var scale = t.lossyScale;
                var native = new ExternalFieldShape();
                // The third axis is the up axis (local Y) for every shape: capsules run along it and Push Around turns around it.
                var axes = new[] { t.right, t.forward, t.up };
                for (var k = 0; k < 3; ++k)
                {
                    native.center[k] = position[k];
                    native.velocity[k] = velocity[k];
                    for (var axis = 0; axis < 3; ++axis) native.axes[axis * 3 + k] = axes[axis][k];
                }
                switch (shape)
                {
                    case LiberaFieldSourceShape.Capsule:
                        native.type = 1;
                        var r = radius * Mathf.Max(Mathf.Abs(scale.x), Mathf.Abs(scale.z));
                        native.extent[0] = r;
                        native.extent[2] = Mathf.Max(0, height * 0.5f * Mathf.Abs(scale.y) - r);
                        break;
                    case LiberaFieldSourceShape.Box:
                        native.type = 2;
                        native.extent[0] = Mathf.Abs(boxSize.x * scale.x) * 0.5f;
                        native.extent[1] = Mathf.Abs(boxSize.z * scale.z) * 0.5f;
                        native.extent[2] = Mathf.Abs(boxSize.y * scale.y) * 0.5f;
                        break;
                    default:
                        native.type = 0;
                        native.extent[0] = radius * Mathf.Max(Mathf.Abs(scale.x), Mathf.Max(Mathf.Abs(scale.y), Mathf.Abs(scale.z)));
                        break;
                }
                native.strength = strength;
                for (var k = 0; k < 4; ++k) native.channels[k] = channels[k];
                LiberaFxSharedSimulation.SetExternalShape(Id + (ulong)entry, tags, native, ignored, ignoredCount);
            }
            RemoveShapes(entries);
            registeredCount = entries;
        }

        private void RemoveShapes(int keep)
        {
            for (var entry = keep; entry < registeredCount; ++entry) LiberaFxSharedSimulation.RemoveExternalShape(Id + (ulong)entry);
            registeredCount = Mathf.Min(registeredCount, keep);
            if (lastPositions.Count > keep)
            {
                lastPositions.RemoveRange(keep, lastPositions.Count - keep);
                hasLast.RemoveRange(keep, hasLast.Count - keep);
            }
        }

        private void OnDisable()
        {
            RemoveShapes(0);
            for (var i = 0; i < hasLast.Count; ++i) hasLast[i] = false;
        }
    }

    // Reads the published Fields matching its tags where it stands (W7b) and, with a non-kinematic
    // Rigidbody, pushes it by Force × Force Scale every physics step.
    [AddComponentMenu("LIBERA FX/Libera Field Receiver")]
    public sealed class LiberaFxFieldReceiver : MonoBehaviour
    {
        public List<string> tags = new List<string>();
        public LiberaFieldMatch match = LiberaFieldMatch.AnyTag;
        public LiberaFieldCombine combine = LiberaFieldCombine.Add;
        [Tooltip("0 only reads the Field (Last Sample) without pushing.")]
        public float forceScale = 1;
        public LiberaFieldSample LastSample { get; private set; }
        private Rigidbody body;

        private void Awake() => body = GetComponent<Rigidbody>();

        // The published Fields at any position (what the last Libera frame published).
        public unsafe LiberaFieldSample QueryAt(Vector3 position)
        {
            if (!LiberaFxSharedSimulation.QueryFields(tags, (uint)match, (uint)combine, position, out var result)) return default;
            return new LiberaFieldSample
            {
                influence = (float)result.influence, inside = result.inside != 0, distance = (float)result.distance, count = (int)result.count,
                direction = new Vector3((float)result.direction[0], (float)result.direction[1], (float)result.direction[2]),
                nearest = new Vector3((float)result.nearest[0], (float)result.nearest[1], (float)result.nearest[2]),
                force = new Vector3((float)result.force[0], (float)result.force[1], (float)result.force[2])
            };
        }

        private void FixedUpdate()
        {
            LastSample = QueryAt(body ? body.worldCenterOfMass : transform.position);
            if (forceScale != 0 && body && !body.isKinematic && LastSample.force != Vector3.zero)
                body.AddForce(LastSample.force * forceScale, ForceMode.Acceleration);
        }
    }
}
