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
        // Acceleration (m/s²) the Fields push with.
        public Vector3 force;
    }

    // Registers this transform's shape with Libera every frame (W7a), before the shared simulation.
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
        private Vector3 lastPosition;
        private bool hasLast, registered;

        private static ulong nextId = 0x4c46530000000000ul;
        private ulong id;
        private ulong Id => id != 0 ? id : (id = ++nextId);

        private unsafe void LateUpdate()
        {
            var t = transform;
            var position = t.position;
            var velocity = hasLast && Time.deltaTime > 0 ? (position - lastPosition) / Time.deltaTime : Vector3.zero;
            lastPosition = position;
            hasLast = true;
            var scale = t.lossyScale;
            var native = new ExternalFieldShape();
            // Unity's capsule runs along local Y; the core's along the third axis.
            var axes = shape == LiberaFieldSourceShape.Capsule
                ? new[] { t.right, t.forward, t.up }
                : new[] { t.right, t.up, t.forward };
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
                    native.extent[1] = Mathf.Abs(boxSize.y * scale.y) * 0.5f;
                    native.extent[2] = Mathf.Abs(boxSize.z * scale.z) * 0.5f;
                    break;
                default:
                    native.type = 0;
                    native.extent[0] = radius * Mathf.Max(Mathf.Abs(scale.x), Mathf.Max(Mathf.Abs(scale.y), Mathf.Abs(scale.z)));
                    break;
            }
            registered = LiberaFxSharedSimulation.SetExternalShape(Id, tags, native);
        }

        private void OnDisable()
        {
            if (registered) LiberaFxSharedSimulation.RemoveExternalShape(Id);
            registered = false;
            hasLast = false;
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
