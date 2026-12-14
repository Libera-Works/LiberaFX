using System;
using System.Collections.Generic;
using System.Reflection;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #171 / #175 the engine decals of one Decal Renderer, CPU or GPU (docs/site/decal-renderer.md): one URP
    // DecalProjector per decal box. The Libera box projects along its -Y; a DecalProjector projects along its local +Z
    // over size (width, height, depth) around its pivot, so its forward is the box's -Y, its up the box's Z, size is
    // (X, Z, Y) and the pivot is 0. Color alpha is the projector's fade factor (the RGB tint needs the material, see
    // engine-differences.md); Max angle is its angle fade. URP is reached by reflection: the package does not reference
    // it, and without URP (the built-in pipeline) decals draw nothing and log once.
    internal sealed class LiberaFxDecalProjectors : IDisposable
    {
        private static readonly Type ProjectorType =
            Type.GetType("UnityEngine.Rendering.Universal.DecalProjector, Unity.RenderPipelines.Universal.Runtime");
        private static bool warned;

        private readonly Transform parent;
        private readonly string nodeId;
        private readonly float maxAngle;
        private readonly LiberaFxMetaballMaterialInstance material;
        // Without an Engine Material: a material with URP's Shader Graphs/Decal shader, owned by these projectors.
        private Material defaultMaterial;
        private readonly List<Component> projectors = new List<Component>();
        private readonly PropertyInfo materialProperty, sizeProperty, pivotProperty, fadeProperty, startAngleProperty, endAngleProperty;
        private int shown;
        private bool disposed;

        // material: the card's Engine Material (owned and disposed by these projectors), or null for URP's default decal.
        internal LiberaFxDecalProjectors(Transform parent, string nodeId, LiberaFxMetaballMaterialInstance material, double maxAngle)
        {
            this.parent = parent;
            this.nodeId = nodeId;
            this.material = material;
            this.maxAngle = (float)maxAngle;
            if (material == null && ProjectorType != null)
            {
                var shader = Shader.Find("Shader Graphs/Decal");
                if (shader && shader.isSupported)
                    defaultMaterial = new Material(shader) { name = "Libera FX Default Decal", hideFlags = HideFlags.DontSave };
                else
                    Debug.LogWarning("LIBERA FX: " + nodeId + " has no decal material and URP's Shader Graphs/Decal " +
                        "shader is not in the build; connect an Engine Material with a URP decal shader.");
            }
            if (ProjectorType != null)
            {
                materialProperty = ProjectorType.GetProperty("material");
                sizeProperty = ProjectorType.GetProperty("size");
                pivotProperty = ProjectorType.GetProperty("pivot");
                fadeProperty = ProjectorType.GetProperty("fadeFactor");
                startAngleProperty = ProjectorType.GetProperty("startAngleFade");
                endAngleProperty = ProjectorType.GetProperty("endAngleFade");
            }
            else if (!warned)
            {
                warned = true;
                Debug.LogWarning("LIBERA FX: Decal Renderers need the Universal Render Pipeline (URP DecalProjector); " +
                    "they draw nothing in this project.");
            }
        }

        internal static bool Available => ProjectorType != null;
        internal int ActiveDecals { get; private set; }

        internal void Begin()
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFxDecalProjectors));
            shown = 0;
            material?.Refresh();
        }

        // One decal box in Unity world space: its centre and its X (width), Y (projection depth) and Z (length) edges.
        // A box without depth or length, or not finite, places nothing.
        internal void Add(Vector3 center, Vector3 width, Vector3 depth, Vector3 length, float alpha)
        {
            if (ProjectorType == null) return;
            if (depth.sqrMagnitude < 1e-12f || length.sqrMagnitude < 1e-12f || !float.IsFinite(center.x) ||
                !float.IsFinite(center.y) || !float.IsFinite(center.z) || !float.IsFinite(alpha))
                return;
            var projector = Projector(shown);
            projector.transform.SetPositionAndRotation(center, Quaternion.LookRotation(-depth, length));
            sizeProperty?.SetValue(projector, new Vector3(width.magnitude, length.magnitude, depth.magnitude));
            fadeProperty?.SetValue(projector, Mathf.Clamp01(alpha));
            // Angle fade: none at 180 degrees, else fading over the last tenth before Max angle.
            if (maxAngle < 180)
            {
                startAngleProperty?.SetValue(projector, maxAngle * 0.9f);
                endAngleProperty?.SetValue(projector, maxAngle);
            }
            projector.gameObject.SetActive(true);
            ++shown;
        }

        // Tests: the world centre and size of active decal index.
        internal Vector3 DecalPosition(int index) => projectors[index].transform.position;
        internal Vector3 DecalSize(int index) => (Vector3)sizeProperty.GetValue(projectors[index]);

        internal void End()
        {
            for (var index = shown; index < projectors.Count; ++index)
                if (projectors[index] && projectors[index].gameObject.activeSelf) projectors[index].gameObject.SetActive(false);
            ActiveDecals = shown;
        }

        // The box of one Render Graph row (offsets of position, xAxis, yAxis, zAxis, size and color), effect world to Unity.
        internal void AddRow(Func<int, float> value, int positionSlot, int xSlot, int ySlot, int zSlot, int sizeSlot, int colorSlot,
            Matrix4x4 effectToWorld)
        {
            Vector3 Read(int slot) => new Vector3(value(slot), value(slot + 1), value(slot + 2));
            var size = Read(sizeSlot);
            Add(effectToWorld.MultiplyPoint3x4(Read(positionSlot)), effectToWorld.MultiplyVector(Read(xSlot) * size.x),
                effectToWorld.MultiplyVector(Read(ySlot) * size.y), effectToWorld.MultiplyVector(Read(zSlot) * size.z),
                value(colorSlot + 3));
        }

        internal static HideFlags ProjectorHideFlags(bool playing) =>
            playing ? HideFlags.DontSaveInBuild | HideFlags.NotEditable : HideFlags.DontSave | HideFlags.NotEditable;

        private Component Projector(int index)
        {
            while (projectors.Count <= index)
            {
                // Not DontSaveInEditor while playing: URP skips projectors whose GameObject carries it in the Editor
                // (the decal is placed but never drawn; #175 visual check). Play-mode objects are not saved anyway.
                var gameObject = new GameObject("Libera FX decal " + nodeId)
                    { hideFlags = ProjectorHideFlags(Application.isPlaying), layer = parent.gameObject.layer };
                gameObject.transform.SetParent(parent, false);
                var projector = gameObject.AddComponent(ProjectorType);
                pivotProperty?.SetValue(projector, Vector3.zero);
                var decalMaterial = material != null ? material.material : defaultMaterial;
                if (decalMaterial) materialProperty?.SetValue(projector, decalMaterial);
                projectors.Add(projector);
            }
            return projectors[index];
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            foreach (var projector in projectors)
            {
                if (!projector) continue;
                if (Application.isPlaying) UnityEngine.Object.Destroy(projector.gameObject);
                else UnityEngine.Object.DestroyImmediate(projector.gameObject);
            }
            projectors.Clear();
            material?.Dispose();
            if (defaultMaterial)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(defaultMaterial);
                else UnityEngine.Object.DestroyImmediate(defaultMaterial);
            }
            defaultMaterial = null;
        }
    }
}
