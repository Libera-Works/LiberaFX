using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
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
        internal const float Epsilon = 0.001f; // metres (Core's kLbSortStackMetres), one Draw Stack position
        const float FloatStep = 1f / (1 << 21); // of a coordinate: two to four steps of a float
        static readonly HashSet<string> ReportedRenderViews = new HashSet<string>(StringComparer.Ordinal);

        /// <summary>
        /// #127/#128: the Render View a scope draws into (Core checks the name; "Game" unless the scope names another).
        /// Cameras draw it when they carry the name (LiberaFxRenderViews); a name Unity cannot draw falls back to Game
        /// and is logged once. playView (#580): what the game chose for the play in place of Game.
        /// </summary>
        internal static LiberaFxName ReadRenderView(string name, string playView)
        {
            if (!string.IsNullOrEmpty(playView) && NativeRenderViews.OfPlay(name, playView)) name = playView;
            if (string.IsNullOrEmpty(name)) return LiberaFxRenderViewFilter.Game;
            if (LiberaFxRenderViewFilter.Valid(name)) return LiberaFxSharedNameList.Name(name);
            lock (ReportedRenderViews)
                if (ReportedRenderViews.Add(name))
                    Debug.LogWarning($"LiberaFX: Render View '{name}' is not a valid name; the scope draws into Game.");
            return LiberaFxRenderViewFilter.Game;
        }

        /// <summary>#128: the Render View of the scope this renderer belongs to (set after Read).</summary>
        internal LiberaFxName renderView = LiberaFxRenderViewFilter.Game;

        /// <summary>#146/#185: the scope's quality / LOD table and this renderer's entry in it (-1 = every tier and band).</summary>
        internal LiberaFxLodLevels lod;
        internal int lodEntry = -1;

        /// <summary>This sort with the scope's LOD table and the renderer's entry.</summary>
        internal LiberaFxDrawSort WithLevels(LiberaFxLodLevels levels, int entry)
        {
            if (!ReferenceEquals(this, None) && levels != null && entry >= 0)
            {
                lod = levels;
                lodEntry = entry;
            }
            return this;
        }

        /// <summary>This sort with the scope's Render View.</summary>
        internal LiberaFxDrawSort InView(LiberaFxName view)
        {
            if (!ReferenceEquals(this, None)) renderView = LiberaFxRenderViewFilter.Effective(view);
            return this;
        }

        // A renderer without a package entry (standalone GPU runtime, older paths): today's bounds, no order.
        internal static readonly LiberaFxDrawSort None = new LiberaFxDrawSort(false, 0, 0, 0, LiberaFxBoundsMode.Engine, 0,
            Vector3.zero, Vector3.zero);

        internal readonly bool framebuffer;
        internal readonly int order, group, globalOrder;
        /// <summary>#647: the sort order of a decal, Core's rule; the higher one covers the other.</summary>
        internal int DecalOrder => LiberaNative.libera_decal_sort_order(globalOrder, (uint)order);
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

        /// <summary>
        /// A renderer's target, draw order and bounds as Core resolved them (docs/design/custom-engine-core.md): the
        /// Global Order comes from the Sort Group its framebuffer target names; a render texture names its slot and an
        /// optional blend override (LIBERA_DRAW_SLOT_BLEND_*); bounds are absent only for GPU renderers without any
        /// (the engine's own bounds then). A slot the project does not define is an error.
        /// </summary>
        internal static LiberaFxDrawSort FromCore(uint targetKind, uint slotBlend, uint sortGroup, int globalOrder, uint order,
            string slot, bool hasBounds, uint boundsMode, double padding, double[] center, double[] extent)
        {
            var framebuffer = targetKind == LiberaNative.LIBERA_DRAW_TARGET_FRAMEBUFFER;
            if (!framebuffer && LiberaFxRenderTargetSlots.Find(slot) == null)
                throw new InvalidOperationException("This project has no render target slot '" + slot +
                    "' : define it in the editor's project settings, and have their project.lfxsettings in a Resources folder (or LiberaFxRenderTargetSlots.SetSlotDefinitions).");
            LiberaFxRenderTargetBlend? blend = framebuffer || slotBlend == 0 ? null : (LiberaFxRenderTargetBlend)(slotBlend - 1);
            var mode = !hasBounds ? LiberaFxBoundsMode.Engine : boundsMode == LiberaNative.LIBERA_DRAW_BOUNDS_FIXED ? LiberaFxBoundsMode.Fixed
                : boundsMode == LiberaNative.LIBERA_DRAW_BOUNDS_CAMERA ? LiberaFxBoundsMode.Camera : LiberaFxBoundsMode.Auto;
            var c = mode == LiberaFxBoundsMode.Fixed || mode == LiberaFxBoundsMode.Camera
                ? new Vector3((float)center[0], (float)center[1], (float)center[2]) : Vector3.zero;
            var e = mode == LiberaFxBoundsMode.Fixed || mode == LiberaFxBoundsMode.Camera
                ? new Vector3((float)extent[0], (float)extent[1], (float)extent[2]) : Vector3.zero;
            return new LiberaFxDrawSort(framebuffer, (int)order, framebuffer ? (int)sortGroup : 0, framebuffer ? globalOrder : 0, mode,
                hasBounds ? (float)padding : 0, c, e, framebuffer ? null : slot, blend);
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
        /// The view a Camera box follows, in Unity world: the camera that draws, as the draw's Camera Wrap does (#647: of two far from
        /// each other each has its own), else the Game view camera the effect publishes, else Camera.main, else the owner. A scope in
        /// another Render View (#128) follows the camera that draws that view.
        /// </summary>
        internal static Vector3 ViewPosition(Transform owner, Camera drawing, LiberaFxName renderView = default)
        {
            if (LiberaFxRenderViewFilter.Effective(renderView) != LiberaFxRenderViewFilter.Game)
            {
                var viewCamera = LiberaFxRenderViewFilter.CameraFor(renderView, null);
                if (viewCamera) return viewCamera.transform.position;
            }
            if (drawing) return drawing.transform.position;
            var effect = owner ? owner.GetComponentInParent<LiberaFxEffect>(true) : null;
            if (effect && effect.TryGetGameViewPosition(out var position)) return position;
            var camera = Camera.main;
            return camera ? camera.transform.position : owner ? owner.position : Vector3.zero;
        }

        /// <summary>
        /// The renderer's true world box for owner (the scope owner) drawn by drawing: the Camera box needs the view
        /// position, looked up only in that mode.
        /// </summary>
        internal Bounds TrueBounds(Bounds measured, Transform owner, Matrix4x4 effectToWorld, Camera drawing) =>
            mode == LiberaFxBoundsMode.Engine ? measured : TrueBounds(measured, owner ? owner.localToWorldMatrix
                : Matrix4x4.Translate(effectToWorld.GetColumn(3)), effectToWorld,
                mode == LiberaFxBoundsMode.Camera ? ViewPosition(owner, drawing, renderView) : Vector3.zero);

        /// <summary>#162 the basis' units per metre: the length of effectToWorld's first column (no owner).</summary>
        internal static float UnitsPerMetre(Matrix4x4 effectToWorld)
        {
            var units = ((Vector3)effectToWorld.GetColumn(0)).magnitude;
            return units > 0 && !float.IsInfinity(units) ? units : 1f;
        }

        /// <summary>
        /// The renderer's true world box: the engine's own box (Engine), the measured box grown by the padding (Auto), or the authored
        /// box and padding at the owner (Fixed) or at the camera (Camera). The authored box is Core's resolveBounds (#162). Auto only adds
        /// the same padding here: a native call for each draw and camera would cost more than it saves.
        /// </summary>
        internal unsafe Bounds TrueBounds(Bounds measured, Matrix4x4 owner, Matrix4x4 effectToWorld, Vector3 camera)
        {
            if (mode == LiberaFxBoundsMode.Engine) return measured;
            if (mode == LiberaFxBoundsMode.Auto)
            {
                measured.Expand(2 * padding * UnitsPerMetre(effectToWorld));
                return measured;
            }
            double* axes = stackalloc double[16], world = stackalloc double[16], instance = stackalloc double[16], box = stackalloc double[6];
            effectToWorld.SetColumn(3, new Vector4(0, 0, 0, 1));
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column)
                {
                    axes[row * 4 + column] = effectToWorld[row, column];
                    world[row * 4 + column] = owner[row, column];
                    instance[row * 4 + column] = row == column ? 1 : 0;
                }
            var from = stackalloc double[] { center.x, center.y, center.z };
            var half = stackalloc double[] { extent.x, extent.y, extent.z };
            var place = stackalloc double[] { camera.x, camera.y, camera.z };
            var kind = (uint)(mode == LiberaFxBoundsMode.Camera ? LiberaNative.LIBERA_DRAW_BOUNDS_CAMERA : LiberaNative.LIBERA_DRAW_BOUNDS_FIXED);
            if (LiberaNative.libera_draw_bounds_resolve(kind, padding, from, half, axes, world, place, 1, instance, null, box) != NativeResult.Ok) return measured;
            var result = new Bounds();
            result.SetMinMax(new Vector3((float)box[0], (float)box[1], (float)box[2]), new Vector3((float)box[3], (float)box[4], (float)box[5]));
            return result;
        }

        /// <summary>Whether this draw sorts from its anchor: a Framebuffer draw with a translucent material.</summary>
        internal bool Sorts(Material material) =>
            framebuffer && material && material.renderQueue > (int)RenderQueue.GeometryLast;

        /// <summary>
        /// The bounds to give Unity for camera: the true box, or for a sorted draw the smallest box centred on
        /// anchor + order x epsilon toward the camera that contains it.
        /// </summary>
        internal Bounds DrawBounds(Bounds trueBox, Vector3 anchor, Camera camera, Material material, float unitsPerMetre = 1f)
        {
            if (!Sorts(material) || !camera) return trueBox;
            // #162: one stack position is 1 mm in the basis' units (Core's sortOffset).
            // Far from the world's origin a float holds larger steps than that: at 20 km 2 mm, and the shift would be lost.
            var farthest = Mathf.Max(Mathf.Max(Mathf.Abs(anchor.x), Mathf.Abs(anchor.y)), Mathf.Abs(anchor.z)); // with three values Max makes an array
            var center = anchor + Toward(camera, anchor) * (order * Mathf.Max(Epsilon * unitsPerMetre, farthest * FloatStep));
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
            // GetHashCode is the object identity on every Unity version; GetInstanceID is an error on Unity 7.0.
            var key = (source.GetHashCode(), globalOrder);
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
