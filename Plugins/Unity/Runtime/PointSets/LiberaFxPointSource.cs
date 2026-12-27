using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Shared Point Sets for Unity (docs/design/shared-point-sets.md §8). A Libera Point Source publishes points (and
    // per-point attributes) under a shared name; every Libera effect whose External Points reads that name (From =
    // Shared name) gets the points of all its publishers. Several objects may publish under one name: one effect then
    // lights the candles of every chandelier. The source follows moves every frame and leaves the name when it is
    // disabled or destroyed (the points then read Alive 0 for a short grace). Loading follows Unity's: the points exist
    // while the object that carries the source is active.

    // One per-point attribute a publisher sends (Float..Float4 on the shared name; unused lanes are ignored).
    [Serializable]
    public sealed class LiberaPointAttribute
    {
        [Tooltip("The attribute's name on the shared name (Alive is reserved). Normal, Velocity, Rotation and Radius are converted from Unity's axes and units; any other name arrives as sent.")]
        public string name = "";
        [Tooltip("One value a point, in the order of the points; missing values are 0.")]
        public List<Vector4> values = new List<Vector4>();
    }

    // What effects read of a shared name at the last Libera frame.
    public struct LiberaSharedPointStats
    {
        public long publishers, points, rejectedPublishers, droppedPoints, missingAttributes, readers;
    }

    [DefaultExecutionOrder(31000)]
    [AddComponentMenu("LIBERA FX/Libera Point Source")]
    public sealed class LiberaFxPointSource : MonoBehaviour
    {
        [Tooltip("The shared name, rooted at the asset that owns the points (for example SM_Chandelier/Candles). Several sources may publish under one name.")]
        public string sharedName = "";
        [Tooltip("Transforms to place one point each (for example the candle sockets of a chandelier), every frame. An empty entry keeps its place in the list with Alive 0.")]
        public List<Transform> points = new List<Transform>();
        [Tooltip("Points relative to this transform (moved, turned and scaled with it).")]
        public List<Vector3> localPoints = new List<Vector3>();
        [Tooltip("Also one point at every direct child of this transform (place an empty per candle).")]
        public bool includeChildren;
        [Tooltip("Per-point attributes, in the order of the points (transforms, local points, children, world points).")]
        public List<LiberaPointAttribute> attributes = new List<LiberaPointAttribute>();
        private readonly List<Vector3> worldPoints = new List<Vector3>();
        private readonly List<Vector3> gathered = new List<Vector3>();
        private readonly List<string> names = new List<string>();
        private bool published;
        private string readName;
        private ulong nameNumber, publishedName; // sharedName as a shared name (#593)
        private readonly LiberaFxSharedNameList attributeNames = new LiberaFxSharedNameList();
        private readonly HashSet<int> warnedPoints = new HashSet<int>();

        private static ulong nextId = 0x4c50000000000000ul;
        private ulong id;
        // The id this source publishes under (stable while it exists).
        public ulong PublisherId => id != 0 ? id : (id = ++nextId);

        // Replaces the world-space points (script-driven sources), placed after the transforms, local points and children.
        public void SetWorldPoints(IEnumerable<Vector3> positions)
        {
            worldPoints.Clear();
            if (positions != null) worldPoints.AddRange(positions);
        }

        // Replaces one attribute's values (adds it when missing). LIBERA FX converts Normal, Velocity, Rotation (a
        // quaternion x, y, z, w) and Radius from Unity's axes and units (#367); any other name arrives as sent.
        public void SetPointAttribute(string attribute, IEnumerable<Vector4> values)
        {
            var found = attributes.Find(item => item != null && item.name == attribute);
            if (found == null) attributes.Add(found = new LiberaPointAttribute { name = attribute });
            found.values = new List<Vector4>(values ?? Array.Empty<Vector4>());
        }

        // The points this source publishes, in world space and its order; an empty entry's place is at this transform.
        public List<Vector3> GetPublishedPoints()
        {
            var result = new List<Vector3>();
            foreach (var point in points) result.Add(point ? point.position : transform.position);
            foreach (var local in localPoints) result.Add(transform.TransformPoint(local));
            if (includeChildren) foreach (Transform child in transform) result.Add(child.position);
            result.AddRange(worldPoints);
            return result;
        }

        // Publishes now instead of at this frame's LateUpdate. False when Libera refuses the points (an invalid name,
        // too many points or attributes).
        public bool Publish()
        {
            if (!isActiveAndEnabled || string.IsNullOrEmpty(sharedName))
            {
                Unpublish();
                return false;
            }
            if (readName != sharedName)
            {
                nameNumber = LiberaFxSharedNameList.Number(sharedName);
                readName = sharedName;
            }
            if (published && publishedName != nameNumber) Unpublish(); // a renamed source leaves its old name
            gathered.Clear();
            gathered.AddRange(GetPublishedPoints());
            names.Clear();
            foreach (var attribute in attributes) if (attribute != null && !string.IsNullOrEmpty(attribute.name)) names.Add(attribute.name);
            if (names.Contains("Alive")) return false; // reserved
            // #374: an empty (or destroyed) entry keeps its place in the list with Alive 0, so the points after it do not move up.
            var missing = false;
            for (var index = 0; index < points.Count; ++index)
            {
                if (points[index]) continue;
                missing = true;
                if (warnedPoints.Add(index))
                    Debug.LogWarning($"LIBERA FX: {name}: Libera Point Source '{sharedName}' has no Transform at points[{index}] (empty or destroyed). Its point keeps its place with Alive 0.", this);
            }
            if (missing) names.Add("Alive");
            var values = new float[gathered.Count * names.Count * 4];
            var column = 0;
            foreach (var attribute in attributes)
            {
                if (attribute == null || string.IsNullOrEmpty(attribute.name)) continue;
                for (var index = 0; index < gathered.Count && index < attribute.values.Count; ++index)
                    for (var lane = 0; lane < 4; ++lane) values[(index * names.Count + column) * 4 + lane] = attribute.values[index][lane];
                ++column;
            }
            if (missing)
                for (var index = 0; index < gathered.Count; ++index)
                    values[(index * names.Count + column) * 4] = index >= points.Count || points[index] ? 1 : 0;
            var ok = LiberaFxSharedSimulation.SetSharedPoints(PublisherId, nameNumber, gathered, attributeNames.Read(names), values);
            published = ok && gathered.Count > 0;
            publishedName = nameNumber;
            return ok;
        }

        // Leaves the shared name now (the points fade with Alive 0); the next frame publishes again while enabled.
        public void Unpublish()
        {
            if (!published) return;
            published = false;
            LiberaFxSharedSimulation.RemoveSharedPointPublisher(PublisherId);
        }

        // The shared name's publishers, points and readers at the last Libera frame.
        public static bool GetSharedPointStats(string name, out LiberaSharedPointStats stats) =>
            LiberaFxSharedSimulation.SharedPointStats(name, out stats);

        // Shared names effects read at the last Libera frame that nothing publishes (dangling reads, #203).
        public static List<string> GetUnpublishedSharedPointNames() => LiberaFxSharedSimulation.DanglingSharedReads();

        // Every frame, before the shared simulation: the points follow the object.
        private void LateUpdate() => Publish();
        private void OnDisable() => Unpublish();
        private void OnDestroy() => Unpublish();
    }
}
