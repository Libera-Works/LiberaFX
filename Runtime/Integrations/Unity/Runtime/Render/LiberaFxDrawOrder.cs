using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>A renderer entry's "bounds" (docs/design/bounds.md §4): metres in the scope owner's effect space.</summary>
    [Serializable] internal sealed class LiberaFxBoundsPayload
    {
        public string mode;
        public double padding;
        public double[] center;
        public double[] extent;
    }

    /// <summary>One of a scope's Sort Groups ("sortGroups" of the render configuration, sort-order.md §3).</summary>
    [Serializable] internal sealed class LiberaFxSortGroupPayload
    {
        public string name;
        public int globalOrder;
    }

    // Camera (#128): the authored box centred on the effect's Game view position, effect axes, refreshed every frame.
    internal enum LiberaFxBoundsMode { Engine, Auto, Fixed, Camera }

    /// <summary>
    /// A renderer's draw order and bounds (docs/design/sort-order.md §2 Unity row, bounds.md §3). Unity sorts
    /// translucent draws by render queue, then by the distance of the centre of the world bounds it was given. Every
    /// Framebuffer draw of a scope therefore gets bounds centred on the scope owner's position (the anchor) shifted
    /// order x epsilon toward the camera, computed per camera, with extents that still contain the renderer's true box
    /// (culling stays correct, only looser); its Sort Group's Global Order becomes the render queue 3000 + Global Order
    /// on a per-group copy of the material. Opaque draws ignore the order; their bounds are the true box.
    /// Immutable and shared by every instance of a prepared scope.
    /// </summary>
    internal sealed class LiberaFxDrawSort
    {
        internal const float Epsilon = 0.001f; // metres, one Draw Stack position
        internal const int MinimumGlobalOrder = -128, MaximumGlobalOrder = 127;
        static readonly HashSet<string> ReportedRenderViews = new HashSet<string>(StringComparer.Ordinal);

        /// <summary>
        /// #127/#128: the Render View a scope draws into ("renderView", absent = Game; an invalid name draws into Game
        /// and is logged once). Cameras draw it when they carry the name (LiberaFxRenderViews).
        /// </summary>
        internal static string ReadRenderView(string name)
        {
            if (string.IsNullOrEmpty(name)) return LiberaFxRenderViewFilter.Game;
            if (LiberaFxRenderViewFilter.Valid(name)) return name;
            lock (ReportedRenderViews)
                if (ReportedRenderViews.Add(name))
                    Debug.LogWarning($"LiberaFX: Render View '{name}' is not a valid name; the scope draws into Game.");
            return LiberaFxRenderViewFilter.Game;
        }

        /// <summary>#128: the Render View of the scope this renderer belongs to (set after Read).</summary>
        internal string renderView = LiberaFxRenderViewFilter.Game;

        /// <summary>This sort with the scope's Render View.</summary>
        internal LiberaFxDrawSort InView(string view)
        {
            if (!ReferenceEquals(this, None)) renderView = LiberaFxRenderViewFilter.Effective(view);
            return this;
        }
        private const int MaximumOrder = 1 << 20;

        // A renderer without a package entry (standalone GPU runtime, older paths): today's bounds, no order.
        internal static readonly LiberaFxDrawSort None = new LiberaFxDrawSort(false, 0, 0, 0, LiberaFxBoundsMode.Engine, 0,
            Vector3.zero, Vector3.zero);

        internal readonly bool framebuffer;
        internal readonly int order, group, globalOrder;
        internal readonly LiberaFxBoundsMode mode;
        internal readonly float padding;
        internal readonly Vector3 center, extent;
        // A Render Texture target: its slot, and the renderer's blend override (#129) or null for the slot's blend.
        // Slot draws use order within the slot (LiberaFxRenderTargetDraw), not the distance sort.
        internal readonly string slot;
        internal readonly LiberaFxRenderTargetBlend? slotBlend;

        internal LiberaFxDrawSort(bool framebuffer, int order, int group, int globalOrder, LiberaFxBoundsMode mode, float padding,
            Vector3 center, Vector3 extent, string slot = null, LiberaFxRenderTargetBlend? slotBlend = null)
        {
            this.slot = slot;
            this.slotBlend = slotBlend;
            this.framebuffer = framebuffer;
            this.order = order;
            this.group = group;
            this.globalOrder = globalOrder;
            this.mode = mode;
            this.padding = padding;
            this.center = center;
            this.extent = extent;
        }

        /// <summary>Each Sort Group's Global Order, clamped to -128..127; empty when the scope lists none.</summary>
        internal static int[] ReadGroups(LiberaFxSortGroupPayload[] groups)
        {
            if (groups == null) return Array.Empty<int>();
            var result = new int[Math.Min(groups.Length, 256)];
            for (var index = 0; index < result.Length; ++index)
                result[index] = Math.Max(MinimumGlobalOrder, Math.Min(MaximumGlobalOrder, groups[index]?.globalOrder ?? 0));
            return result;
        }

        /// <summary>
        /// A renderer entry's target.order / target.group / target.slot / target.blend and bounds. Absent keys read as
        /// order 0, group 0, the slot's blend and the engine's own bounds (older packages); a malformed bounds object or
        /// an unknown blend is an error.
        /// </summary>
        internal static LiberaFxDrawSort Read(LiberaFxRenderTargetPayload target, LiberaFxBoundsPayload bounds, int[] groups,
            string label)
        {
            var framebuffer = target == null || string.IsNullOrEmpty(target.kind) || target.kind == "framebuffer";
            var order = Math.Max(0, Math.Min(MaximumOrder, target?.order ?? 0));
            var group = framebuffer ? Math.Max(0, Math.Min(255, target?.group ?? 0)) : 0;
            var globalOrder = framebuffer && groups != null && group < groups.Length ? groups[group] : 0;
            LiberaFxRenderTargetBlend? slotBlend = null;
            if (!framebuffer && !string.IsNullOrEmpty(target.blend))
            {
                if (!LiberaFxRenderTargetSlots.TryParseBlend(target.blend, out var parsed))
                    throw new InvalidOperationException(label + " overrides its slot blend with '" + target.blend + "' (Add, Max, Alpha or Multiply).");
                slotBlend = parsed;
            }
            var mode = LiberaFxBoundsMode.Engine;
            float padding = 0;
            Vector3 center = Vector3.zero, extent = Vector3.zero;
            if (bounds != null && !string.IsNullOrEmpty(bounds.mode))
            {
                if (bounds.mode == "auto") mode = LiberaFxBoundsMode.Auto;
                else if (bounds.mode == "fixed") mode = LiberaFxBoundsMode.Fixed;
                else if (bounds.mode == "camera") mode = LiberaFxBoundsMode.Camera;
                else throw new InvalidOperationException(label + " has an unknown bounds mode '" + bounds.mode + "'.");
                if (!Finite(bounds.padding) || bounds.padding < 0)
                    throw new InvalidOperationException(label + " bounds padding must be finite and not negative.");
                padding = (float)bounds.padding;
                if (mode == LiberaFxBoundsMode.Fixed || mode == LiberaFxBoundsMode.Camera)
                {
                    center = Vector(bounds.center, label + " bounds center");
                    extent = Vector(bounds.extent, label + " bounds half size");
                    if (extent.x <= 0 || extent.y <= 0 || extent.z <= 0)
                        throw new InvalidOperationException(label + " bounds half size must be above 0.");
                }
            }
            return new LiberaFxDrawSort(framebuffer, order, group, globalOrder, mode, padding, center, extent,
                framebuffer ? null : target.slot, slotBlend);
        }

        private static bool Finite(double value) => !double.IsNaN(value) && !double.IsInfinity(value) && Math.Abs(value) < 1e9;

        private static Vector3 Vector(double[] lanes, string label)
        {
            if (lanes == null || lanes.Length != 3 || !Finite(lanes[0]) || !Finite(lanes[1]) || !Finite(lanes[2]))
                throw new InvalidOperationException(label + " must be three finite numbers.");
            return new Vector3((float)lanes[0], (float)lanes[1], (float)lanes[2]);
        }

        /// <summary>
        /// The scope owner's space (bounds.md §1) in Unity world: the owner's transform over the coordinate basis
        /// (axes and units of the effect space), so a Fixed box centred at 0 sits at the owner.
        /// </summary>
        internal static Matrix4x4 OwnerSpace(Transform owner, Matrix4x4 effectToWorld)
        {
            var linear = effectToWorld;
            linear.SetColumn(3, new Vector4(0, 0, 0, 1));
            return owner ? owner.localToWorldMatrix * linear : effectToWorld;
        }

        /// <summary>
        /// The camera box's space (#128, bounds.md): effect axes and units (the linear part of effectToWorld, no owner
        /// rotation) with the origin at the view's world position, so a Camera box centred at 0 sits at the camera.
        /// </summary>
        internal static Matrix4x4 CameraSpace(Vector3 viewPosition, Matrix4x4 effectToWorld)
        {
            var linear = effectToWorld;
            linear.SetColumn(3, new Vector4(0, 0, 0, 1));
            return Matrix4x4.Translate(viewPosition) * linear;
        }

        /// <summary>
        /// The view a Camera box follows, in Unity world: the Game view camera the effect publishes (the camera its
        /// Camera Wrap draws around), else the drawing camera, else Camera.main, else the owner. A scope in another
        /// Render View (#128) follows the camera that draws that view.
        /// </summary>
        internal static Vector3 ViewPosition(Transform owner, Camera drawing, string renderView = LiberaFxRenderViewFilter.Game)
        {
            if (LiberaFxRenderViewFilter.Effective(renderView) != LiberaFxRenderViewFilter.Game)
            {
                var viewCamera = LiberaFxRenderViewFilter.CameraFor(renderView, null);
                if (viewCamera) return viewCamera.transform.position;
            }
            var effect = owner ? owner.GetComponentInParent<LiberaFxSpawnableComponent>(true) : null;
            if (effect && effect.TryGetGameViewPosition(out var position)) return position;
            var camera = drawing ? drawing : Camera.main;
            return camera ? camera.transform.position : owner ? owner.position : Vector3.zero;
        }

        /// <summary>
        /// The renderer's true world box for owner (the scope owner) drawn by drawing: the Camera box needs the view
        /// position, looked up only in that mode.
        /// </summary>
        internal Bounds TrueBounds(Bounds measured, Transform owner, Matrix4x4 effectToWorld, Camera drawing) =>
            TrueBounds(measured, OwnerSpace(owner, effectToWorld), mode == LiberaFxBoundsMode.Camera
                ? CameraSpace(ViewPosition(owner, drawing, renderView), effectToWorld) : Matrix4x4.identity);

        /// <summary>
        /// The renderer's true world box: the engine's own box (Engine), the measured box grown by the padding (Auto),
        /// the Fixed box grown by the padding, or the Camera box grown by the padding. ownerSpace maps the scope
        /// owner's space to Unity world (OwnerSpace); cameraSpace maps the camera box's space (CameraSpace).
        /// </summary>
        internal Bounds TrueBounds(Bounds measured, Matrix4x4 ownerSpace, Matrix4x4 cameraSpace)
        {
            switch (mode)
            {
                case LiberaFxBoundsMode.Auto:
                    if (padding > 0) measured.extents += Spread(ownerSpace, new Vector3(padding, padding, padding));
                    return measured;
                case LiberaFxBoundsMode.Fixed:
                case LiberaFxBoundsMode.Camera:
                    var space = mode == LiberaFxBoundsMode.Camera ? cameraSpace : ownerSpace;
                    var half = extent + new Vector3(padding, padding, padding);
                    return new Bounds(space.MultiplyPoint3x4(center), 2 * Spread(space, half));
                default:
                    return measured;
            }
        }

        /// <summary>Whether this draw sorts from its anchor: a Framebuffer draw with a translucent material.</summary>
        internal bool Sorts(Material material) =>
            framebuffer && material && material.renderQueue > (int)RenderQueue.GeometryLast;

        /// <summary>
        /// The bounds to give Unity for camera: the true box, or for a sorted draw the smallest box centred on
        /// anchor + order x epsilon toward the camera that contains it.
        /// </summary>
        internal Bounds DrawBounds(Bounds trueBox, Vector3 anchor, Camera camera, Material material)
        {
            if (!Sorts(material) || !camera) return trueBox;
            var center = anchor + Toward(camera, anchor) * (order * Epsilon);
            var extents = Vector3.Max(Abs(trueBox.max - center), Abs(trueBox.min - center));
            return new Bounds(center, extents * 2);
        }

        /// <summary>The direction from anchor toward the camera (orthographic: against its forward).</summary>
        internal static Vector3 Toward(Camera camera, Vector3 anchor)
        {
            var back = -camera.transform.forward;
            if (camera.orthographic) return back;
            var toward = camera.transform.position - anchor;
            return toward.sqrMagnitude > 1e-12f ? toward.normalized : back;
        }

        /// <summary>
        /// The material to draw with: material itself, or for a non-zero Global Order on a translucent material a
        /// per-group copy with render queue 3000 + Global Order (shared Engine Materials are never changed).
        /// </summary>
        internal Material Prioritized(Material material) =>
            globalOrder == 0 || !Sorts(material) ? material : LiberaFxDrawOrderMaterials.Get(material, globalOrder);

        private static Vector3 Spread(Matrix4x4 matrix, Vector3 half) =>
            Abs(matrix.MultiplyVector(new Vector3(half.x, 0, 0))) + Abs(matrix.MultiplyVector(new Vector3(0, half.y, 0))) +
            Abs(matrix.MultiplyVector(new Vector3(0, 0, half.z)));

        private static Vector3 Abs(Vector3 value) => new Vector3(Mathf.Abs(value.x), Mathf.Abs(value.y), Mathf.Abs(value.z));
    }

    /// <summary>Per-group material copies for Global Order (render queue 3000 + Global Order), kept in step with their source.</summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal static class LiberaFxDrawOrderMaterials
    {
        private sealed class Copy
        {
            internal Material source, material;
            internal int synced = -1;
        }

        private static readonly Dictionary<(int, int), Copy> copies = new Dictionary<(int, int), Copy>();
        private static readonly List<(int, int)> dead = new List<(int, int)>();

        internal static int Count => copies.Count;

        internal static Material Get(Material source, int globalOrder)
        {
            var key = (source.GetInstanceID(), globalOrder);
            if (!copies.TryGetValue(key, out var copy) || !copy.material)
            {
                if (copies.Count >= 64) Purge();
                copy = new Copy
                {
                    source = source,
                    material = new Material(source)
                    {
                        name = source.name + " (Global Order " + globalOrder + ")",
                        hideFlags = HideFlags.DontSave
                    }
                };
                copies[key] = copy;
            }
            // Renderers change their own materials in place (textures, procedural values): follow once per frame.
            var frame = Time.frameCount;
            if (copy.synced != frame || !Application.isPlaying)
            {
                if (copy.material.shader != source.shader) copy.material.shader = source.shader;
                copy.material.CopyPropertiesFromMaterial(source);
                copy.material.shaderKeywords = source.shaderKeywords;
                copy.synced = frame;
            }
            copy.material.renderQueue = (int)RenderQueue.Transparent + globalOrder;
            return copy.material;
        }

        // Drops the copies whose source material is gone.
        private static void Purge()
        {
            foreach (var pair in copies)
                if (!pair.Value.source || !pair.Value.material) dead.Add(pair.Key);
            foreach (var key in dead)
            {
                var material = copies[key].material;
                copies.Remove(key);
                if (!material) continue;
                if (Application.isPlaying) UnityEngine.Object.Destroy(material);
                else UnityEngine.Object.DestroyImmediate(material);
            }
            dead.Clear();
        }
    }
}
