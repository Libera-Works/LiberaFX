using System;
using System.Collections.Generic;
using UnityEngine;
#if LIBERA_UNITY_SPLINES
using Unity.Mathematics;
using UnityEngine.Splines;
#endif

namespace LiberaFx.Unity
{
    // #105 Engine Spline Point Sets (docs/design/spline-point-sets.md): before every step each Engine Spline slot the
    // package names gets its splines from Spline Containers (com.unity.splines): the slot's bound containers, else
    // the ones on this object, every spline of each in order. Knots go in this object's space (the effect places
    // them with the Owner Matrix), 16 floats each: position, arrive and leave Bezier offsets (TangentIn / TangentOut
    // rotated by the knot), up, roll 0, scale 1. A spline is resent only when it changes; Core converts the axes.
    // External Points: SetPointSetPoints gives a slot any list of world positions.
    public sealed partial class LiberaFxEffect
    {
        [Serializable]
        public sealed class PointSetSplineSlot
        {
            public string slot = "Spline";
            [Tooltip("Spline Containers (com.unity.splines); every spline of each, in order.")]
            public Component[] splines = Array.Empty<Component>();
        }

        [SerializeField] private List<PointSetSplineSlot> splineSlots = new List<PointSetSplineSlot>();
        public List<PointSetSplineSlot> SplineSlots => splineSlots;

        private const int PointSetFloatsPerKnot = 16;
        private readonly Dictionary<(ulong slot, uint index), float[]> sentSplineKnots = new Dictionary<(ulong slot, uint index), float[]>();
        // By the number of the slot, a shared name (#593).
        private readonly Dictionary<ulong, float[]> pointSetPoints = new Dictionary<ulong, float[]>();
        private readonly HashSet<ulong> dirtyPointSetPoints = new HashSet<ulong>();
        private readonly LiberaFxSharedNameList curveSlotNames = new LiberaFxSharedNameList();
        private string[] curveSlots = Array.Empty<string>();
        private uint[] curveSlotMaxima = Array.Empty<uint>();

        // External Points: world positions (and optional colors, one a point) for a slot.
        public void SetPointSetPoints(string slot, IReadOnlyList<Vector3> positions, IReadOnlyList<Color> colors = null)
        {
            if (slot == null || positions == null) throw new ArgumentNullException(slot == null ? nameof(slot) : nameof(positions));
            var vertices = new float[positions.Count * PointSetFloatsPerVertex];
            var toLocal = transform.worldToLocalMatrix;
            for (var index = 0; index < positions.Count; ++index)
            {
                var position = toLocal.MultiplyPoint3x4(positions[index]);
                var color = colors != null && index < colors.Count ? colors[index] : Color.white;
                var offset = index * PointSetFloatsPerVertex;
                vertices[offset] = position.x; vertices[offset + 1] = position.y; vertices[offset + 2] = position.z;
                vertices[offset + 4] = 1;  // normal +Y
                vertices[offset + 6] = 1;  // tangent +X
                vertices[offset + 9] = 1;  // sign
                vertices[offset + 14] = color.r; vertices[offset + 15] = color.g; vertices[offset + 16] = color.b; vertices[offset + 17] = color.a;
            }
            var name = LiberaFxSharedNameList.Number(slot);
            pointSetPoints[name] = vertices;
            dirtyPointSetPoints.Add(name);
        }

        private void ResetPointSetCurves()
        {
            sentSplineKnots.Clear();
            foreach (var slot in pointSetPoints.Keys) dirtyPointSetPoints.Add(slot);
        }

        private NativeResult PublishPointSetCurves(NativeInstance.NativeSpawnableHostBase current)
        {
            // Listed every step, as on Unreal: a template's CPU world (and its slots) exists only once it has spawned.
            var listed = current.GetPointSetCurveSlots(out curveSlots, out curveSlotMaxima);
            if (listed != NativeResult.Ok) return listed;
            var numbers = curveSlotNames.Read(curveSlots, all: true).Numbers;
            for (var slot = 0; slot < curveSlots.Length; ++slot)
            {
                var splines = SlotSplines(curveSlots[slot]);
                for (var index = 0u; index < curveSlotMaxima[slot]; ++index)
                {
                    var closed = false;
                    var knots = index < splines.Count ? splines[(int)index](out closed) : Array.Empty<float>();
                    var key = (numbers[slot], index);
                    if (sentSplineKnots.TryGetValue(key, out var sent) && sent.Length == knots.Length + 1 &&
                        sent[0] == (closed ? 1 : 0) && sent.AsSpan(1).SequenceEqual(knots))
                        continue;
                    var result = current.SetPointSetCurve(numbers[slot], index, closed, knots.Length >= 2 * PointSetFloatsPerKnot ? knots : null);
                    if (result != NativeResult.Ok) return result;
                    var stored = new float[knots.Length + 1];
                    stored[0] = closed ? 1 : 0;
                    knots.CopyTo(stored, 1);
                    sentSplineKnots[key] = stored;
                }
            }
            if (dirtyPointSetPoints.Count > 0)
            {
                foreach (var slot in dirtyPointSetPoints)
                {
                    var result = current.SetPointSetPoints(slot, pointSetPoints[slot]);
                    if (result != NativeResult.Ok) return result;
                }
                dirtyPointSetPoints.Clear();
            }
            return NativeResult.Ok;
        }

        private delegate float[] SplineReader(out bool closed);

        private List<SplineReader> SlotSplines(string slot)
        {
            var readers = new List<SplineReader>();
#if LIBERA_UNITY_SPLINES
            var bound = splineSlots.Find(item => item != null && item.slot == slot);
            var containers = new List<SplineContainer>();
            if (bound != null)
            {
                foreach (var component in bound.splines)
                    if (component is SplineContainer container) containers.Add(container);
            }
            else GetComponents(containers);
            var toOwner = transform.worldToLocalMatrix;
            foreach (var container in containers)
            {
                if (container == null) continue;
                var toLocal = toOwner * container.transform.localToWorldMatrix;
                foreach (var spline in container.Splines)
                {
                    var captured = spline;
                    readers.Add((out bool closed) => ReadSpline(captured, toLocal, out closed));
                }
            }
#endif
            return readers;
        }

#if LIBERA_UNITY_SPLINES
        private static float[] ReadSpline(Spline spline, Matrix4x4 toLocal, out bool closed)
        {
            closed = spline.Closed;
            var knots = new float[spline.Count * PointSetFloatsPerKnot];
            for (var index = 0; index < spline.Count; ++index)
            {
                var knot = spline[index];
                var rotation = (Quaternion)knot.Rotation;
                var position = (Vector3)knot.Position;
                Put(knots, index * PointSetFloatsPerKnot, toLocal.MultiplyPoint3x4(position));
                Put(knots, index * PointSetFloatsPerKnot + 3, toLocal.MultiplyVector(rotation * (Vector3)knot.TangentIn));
                Put(knots, index * PointSetFloatsPerKnot + 6, toLocal.MultiplyVector(rotation * (Vector3)knot.TangentOut));
                Put(knots, index * PointSetFloatsPerKnot + 9, toLocal.MultiplyVector(rotation * Vector3.up).normalized);
                Put(knots, index * PointSetFloatsPerKnot + 13, Vector3.one);
            }
            return knots;
        }

        private static void Put(float[] knots, int offset, Vector3 value)
        {
            knots[offset] = value.x; knots[offset + 1] = value.y; knots[offset + 2] = value.z;
        }
#endif
    }
}
