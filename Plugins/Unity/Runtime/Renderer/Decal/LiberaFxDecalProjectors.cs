using System;
using System.Collections.Generic;
using System.Reflection;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #171 / #175 the engine decals of one Decal Renderer, CPU or GPU (docs/site/decal-renderer.md): one URP
    // DecalProjector per decal box. The Libera box projects along its -Y; a DecalProjector projects along its local +Z
    // over size (width, height, depth) around its pivot, so its forward is the box's -Y, its up the box's Z, size is
    // (X, Z, Y) and the pivot is 0. Color alpha is the projector's fade factor; Color RGB tints the decal through a
    // copy of its material that all decals of that colour share (#300, LiberaFxDecalColors; a white decal draws with the
    // material itself), in its _LiberaDecalColor property: the plain decal of LIBERA FX (Resources/LiberaDecal.shadergraph) has one,
    // an Engine Material may (engine-differences.md).
    // #647: a projector has no sort order of its own either, so a card that is not at 0 draws with copies that carry its order. Max angle is its angle fade. URP is reached by reflection: the package does not reference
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
        // #428: a copy of the Engine Material with the card's textures, values and Fluid 2D textures. A projector has no
        // property block to take them; null when the card sets none, and the material itself draws.
        private Material valued;
        private int valuedState;
        internal static int MaterialUpdates { get; private set; } // tests: how often a copy was written again
        // Without an Engine Material: the shared material with the plain decal's graph, whose Angle Fade is on.
        private Material defaultMaterial;
        private LiberaFxDecalColors colors; // null: every decal draws with the material itself
        private readonly List<Component> projectors = new List<Component>();
        // What a frame writes, per projector: a delegate allocates nothing, PropertyInfo.SetValue does at each call (#388).
        private readonly List<(Action<Vector3> size, Action<float> fade)> setters = new List<(Action<Vector3>, Action<float>)>();
        private readonly List<bool> mirrored = new List<bool>(); // per projector: it shows its picture mirrored
        // Per projector: the copy it draws with (null: the material itself), its colour, and whether the copy is that colour
        // or the nearest one (LiberaFxDecalColors.Limit).
        private readonly List<LiberaFxDecalColors.Entry> tinted = new List<LiberaFxDecalColors.Entry>();
        private readonly List<Color?> tints = new List<Color?>();
        private readonly List<bool> nearest = new List<bool>();
        private readonly PropertyInfo materialProperty, sizeProperty, pivotProperty, fadeProperty, startAngleProperty, endAngleProperty, uvScaleProperty, uvBiasProperty;
        private NativeDecalBox[] boxes = Array.Empty<NativeDecalBox>();
        private int shown;
        private bool disposed;

        // material: the card's Engine Material (owned and disposed by these projectors), or null for the plain decal.
        internal LiberaFxDecalProjectors(Transform parent, string nodeId, LiberaFxMetaballMaterialInstance material, double maxAngle, int order)
        {
            this.parent = parent;
            this.nodeId = nodeId;
            this.material = material;
            this.maxAngle = (float)maxAngle;
            if (material == null && ProjectorType != null)
            {
                var shader = Resources.Load<Shader>("LiberaDecal");
                if (shader && shader.isSupported) defaultMaterial = LiberaFxSharedMaterials.Of(shader, "Libera FX Default Decal", null);
                else Debug.LogWarning("LIBERA FX: " + nodeId + " has no decal material, and the plain decal needs URP as the pipeline of the project: it draws nothing.");
            }
            if (ProjectorType != null && material != null && material.HasValues)
            {
                valued = new Material(material.material)
                    { name = material.material.name + " (Libera FX decal)", hideFlags = HideFlags.DontSave | HideFlags.NotEditable };
                material.Apply(valued);
                valuedState = material.material.ComputeCRC();
            }
            if (ProjectorType != null)
            {
                materialProperty = ProjectorType.GetProperty("material");
                sizeProperty = ProjectorType.GetProperty("size");
                pivotProperty = ProjectorType.GetProperty("pivot");
                fadeProperty = ProjectorType.GetProperty("fadeFactor");
                startAngleProperty = ProjectorType.GetProperty("startAngleFade");
                endAngleProperty = ProjectorType.GetProperty("endAngleFade");
                uvScaleProperty = ProjectorType.GetProperty("uvScale");
                uvBiasProperty = ProjectorType.GetProperty("uvBias");
                colors = LiberaFxDecalColors.Open(SourceMaterial, order);
            }
            else if (!warned)
            {
                warned = true;
                Debug.LogWarning("LIBERA FX: Decal Renderers need the Universal Render Pipeline (URP DecalProjector); " +
                    "they draw nothing in this project.");
            }
            LiberaFxDecalColors.Renderers.Add(this);
        }

        internal static bool Available => ProjectorType != null;
        internal int ActiveDecals { get; private set; }

        internal void Begin()
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFxDecalProjectors));
            shown = 0;
            FollowMaterial();
            colors?.Follow();
        }

        // The copy takes the values of a material that the game has changed, and keeps the card's own.
        private void FollowMaterial()
        {
            if (!valued || !material.material) return;
            var now = material.material.ComputeCRC();
            if (now == valuedState) return; // the usual frame: one checksum, nothing written
            valuedState = now;
            ++MaterialUpdates;
            valued.shader = material.material.shader;
            valued.CopyPropertiesFromMaterial(material.material);
            material.Apply(valued);
        }

        // One decal box in Unity world space: its centre and its X (width), Y (projection depth) and Z (length) edges.
        // A box without depth or length, or not finite, places nothing.
        internal void Add(Vector3 center, Vector3 width, Vector3 depth, Vector3 length, float alpha) =>
            Add(center, width, depth, length, new Color(1, 1, 1, alpha));

        internal void Add(Vector3 center, Vector3 width, Vector3 depth, Vector3 length, Color color)
        {
            var alpha = color.a;
            if (ProjectorType == null || !SourceMaterial) return; // a projector without a material shows the colour of a missing shader
            if (depth.sqrMagnitude < 1e-12f || length.sqrMagnitude < 1e-12f || !float.IsFinite(center.x) ||
                !float.IsFinite(center.y) || !float.IsFinite(center.z) || !float.IsFinite(alpha))
                return;
            var projector = Projector(shown);
            projector.transform.SetPositionAndRotation(center, Quaternion.LookRotation(-depth, length));
            // #647: the picture's right is the width's direction, also where the box is mirrored; a projector only turns.
            var mirror = Vector3.Dot(Vector3.Cross(depth, length), width) < 0;
            if (mirrored[shown] != mirror)
            {
                mirrored[shown] = mirror;
                uvScaleProperty?.SetValue(projector, new Vector2(mirror ? -1 : 1, 1));
                uvBiasProperty?.SetValue(projector, new Vector2(mirror ? 1 : 0, 0));
            }
            var (size, fade) = setters[shown];
            size?.Invoke(new Vector3(width.magnitude, length.magnitude, depth.magnitude));
            fade?.Invoke(Mathf.Clamp01(alpha));
            Tint(shown, projector, colors?.Of(color));
            projector.gameObject.layer = parent.gameObject.layer; // the effect may have another one now
            projector.gameObject.SetActive(true);
            ++shown;
        }

        // Tests: the world centre and size of active decal index.
        internal Vector3 DecalPosition(int index) => projectors[index].transform.position;
        internal Vector3 DecalSize(int index) => (Vector3)sizeProperty.GetValue(projectors[index]);

        internal void End()
        {
            for (var index = shown; index < projectors.Count; ++index)
            {
                if (projectors[index] && projectors[index].gameObject.activeSelf) projectors[index].gameObject.SetActive(false);
                Tint(index, projectors[index], null); // its colour is free for another decal
            }
            ActiveDecals = shown;
            NearestColors = 0;
            for (var index = 0; index < shown; ++index) if (nearest[index]) ++NearestColors;
        }

        /// <summary>#300: the decals now drawn in the nearest colour because too many colours are in use.</summary>
        internal int NearestColors { get; private set; }

        /// <summary>The statistics' lines of an effect whose decals are past the colour limit.</summary>
        internal static void AddUnmerged(LiberaFxEffect effect, List<string> lines)
        {
            foreach (var renderer in LiberaFxDecalColors.Renderers)
            {
                if (renderer.NearestColors == 0 || !renderer.parent ||
                    renderer.parent.GetComponentInParent<LiberaFxEffect>(true) != effect) continue;
                var line = renderer.SourceMaterial.name + ": more than " + LiberaFxDecalColors.Limit +
                    " decal colours at a time: the decals past them take the nearest colour in use";
                if (!lines.Contains(line)) lines.Add(line);
            }
        }

        // The boxes of a renderer's Render Graph rows (Core makes them), effect world to Unity. slots: the offsets of position, xAxis, yAxis,
        // zAxis, size and color.
        internal unsafe void AddRows(double[] rows, int count, int stride, int[] slots, Matrix4x4 effectToWorld)
        {
            fixed (double* values = rows) AddRows(values, null, count, stride, slots, effectToWorld);
        }

        internal unsafe void AddRows(float[] rows, int count, int stride, int[] slots, Matrix4x4 effectToWorld)
        {
            fixed (float* values = rows) AddRows(null, values, count, stride, slots, effectToWorld);
        }

        private unsafe void AddRows(double* rows64, float* rows32, int count, int stride, int[] slots, Matrix4x4 effectToWorld)
        {
            if (count <= 0) return;
            LiberaFxReusedArrays.Grow(ref boxes, count);
            var input = new NativeDecalRows { structSize = (uint)sizeof(NativeDecalRows), count = (uint)count, stride = (uint)stride,
                rows64 = rows64, rows32 = rows32, plain = material == null ? 1u : 0u };
            for (var slot = 0; slot < 6; ++slot) input.slots[slot] = slots[slot];
            uint made;
            NativeResult result;
            fixed (NativeDecalBox* to = boxes) result = LiberaNative.libera_decal_boxes(&input, to, out made);
            if (result != NativeResult.Ok) throw new InvalidOperationException("Could not make the decal boxes of " + nodeId + ": " + result);
            for (var index = 0; index < made; ++index)
                fixed (NativeDecalBox* box = &boxes[index])
                    Add(effectToWorld.MultiplyPoint3x4(Column(box->box, 3)), effectToWorld.MultiplyVector(Column(box->box, 0)),
                        effectToWorld.MultiplyVector(Column(box->box, 1)), effectToWorld.MultiplyVector(Column(box->box, 2)),
                        new Color(box->color[0], box->color[1], box->color[2], box->color[3]));
        }

        private static unsafe Vector3 Column(double* box, int column) =>
            new Vector3((float)box[column], (float)box[4 + column], (float)box[8 + column]);

        private Material SourceMaterial => valued ? valued : material != null ? material.material : defaultMaterial;

        // color: of the copy, null for the material itself.
        private void Tint(int index, Component projector, Color? color)
        {
            if (tints[index] == color && !nearest[index]) return; // one in the nearest colour asks again each frame
            tints[index] = color;
            if (colors == null || materialProperty == null) return;
            var before = tinted[index];
            var exact = true;
            // Released first, so that a colour only this decal had is free for its next one.
            colors.Release(before);
            tinted[index] = color.HasValue ? colors.Acquire(color.Value, out exact) : null;
            nearest[index] = !exact;
            if (tinted[index] == before || !projector) return;
            materialProperty.SetValue(projector, color.HasValue ? tinted[index].material : SourceMaterial);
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
                var decalMaterial = SourceMaterial;
                if (decalMaterial) materialProperty?.SetValue(projector, decalMaterial);
                // Angle fade: none at 180 degrees, else fading over the last tenth before Max angle.
                if (maxAngle < 180)
                {
                    startAngleProperty?.SetValue(projector, ProjectorAngle(maxAngle * 0.9f));
                    endAngleProperty?.SetValue(projector, ProjectorAngle(maxAngle));
                }
                projectors.Add(projector);
                setters.Add((Setter<Vector3>(sizeProperty, projector), Setter<float>(fadeProperty, projector)));
                tinted.Add(null);
                tints.Add(null);
                nearest.Add(false);
                mirrored.Add(false);
            }
            return projectors[index];
        }

        // #647: URP's decal shader takes 45 * (1 - cosine) squared for the angle in degrees between a surface and the decal
        // (ShaderPassDecal.hlsl), so a projector told 45 ends at 90. This is what to tell it for a true angle.
        private static float ProjectorAngle(float degrees)
        {
            var part = 1 - Mathf.Cos(degrees * Mathf.Deg2Rad);
            return 45 * part * part;
        }

        private static Action<T> Setter<T>(PropertyInfo property, Component projector) =>
            property == null ? null : (Action<T>)property.GetSetMethod().CreateDelegate(typeof(Action<T>), projector);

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
            setters.Clear();
            foreach (var entry in tinted) colors?.Release(entry);
            colors?.Close();
            colors = null;
            tinted.Clear();
            tints.Clear();
            nearest.Clear();
            LiberaFxDecalColors.Renderers.Remove(this);
            NearestColors = 0;
            if (valued && Application.isPlaying) UnityEngine.Object.Destroy(valued);
            else if (valued) UnityEngine.Object.DestroyImmediate(valued);
            valued = null;
            material?.Dispose();
            LiberaFxSharedMaterials.Release(defaultMaterial);
            defaultMaterial = null;
        }
    }
}
