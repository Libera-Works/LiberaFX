using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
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
        private readonly LiberaFxSharedNameList tagNames = new LiberaFxSharedNameList();

        private void Awake() => body = GetComponent<Rigidbody>();

        // The published Fields at any position (what the last Libera frame published).
        public unsafe LiberaFieldSample QueryAt(Vector3 position)
        {
            if (!LiberaFxSharedSimulation.QueryFields(tagNames.ReadTags(tags), (uint)match, (uint)combine, position, out var result)) return default;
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
