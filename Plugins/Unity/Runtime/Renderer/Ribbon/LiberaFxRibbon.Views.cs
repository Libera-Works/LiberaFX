using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    internal static unsafe class NativeRibbonViews
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        internal const int MaxFurtherViews = 15; // LIBERA_RIBBON_MAX_FURTHER_VIEWS
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_build_view(IntPtr adapter, uint slot, ref NativeRibbonCamera camera,
            out SpriteVertex* vertices, out uint* indices, out LiberaFxRibbonCounts counts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_set_build_mesh(IntPtr adapter, byte build);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_build_pending(IntPtr adapter, ulong host, ref NativeAdapterScope scope,
            ref NativeRibbonCamera camera);
    }

    // #285 per-camera evaluation of CPU ribbons (docs/design/camera-views.md, "Per-view evaluation") and #254. A ribbon that
    // faces the camera, or whose Render Graph reads it, gets one mesh per camera that draws it: the adapter's update builds
    // the first camera's, libera_ribbon_adapter_build_view each further one from the same points (Trail history and the
    // topology run once), and each mesh's submission shows only to its camera. A ribbon no camera draws keeps its Trail
    // history and topology but builds no strip.
    internal sealed unsafe partial class LiberaFxRibbonRenderer
    {
        private readonly List<(Mesh mesh, LiberaFxRenderSubmission submission)> furtherViews =
            new List<(Mesh, LiberaFxRenderSubmission)>();
        private bool notedViewLimit;
        /// <summary>#254: whether the last update built the strip (false: no camera drew it; Trail and topology ran).</summary>
        internal bool BuildsMesh { get; private set; } = true;
        internal string NodeId => definition.nodeId;
        internal byte[] NodeIdBytes => definition.nodeIdBytes;

        /// <summary>Whether the strip is built this frame; returns the cameras that get one of their own (at least 1).</summary>
        private int BeginViews()
        {
            var sort = definition.sort;
            var slot = !string.IsNullOrEmpty(sort.slot); // a slot is one texture for every camera: it follows LOD itself
            if (!slot) LiberaFxLodFade.Mark(submission?.material, sort); // the material reads LOD Fade
            // #254: asked of the rendering cameras (Builds), not of the cameras that checked a submission lately
            // (DrawnAnywhere): a ribbon with no strip submits nothing, so it would never be seen again.
            var builds = slot || LiberaFxLodViews.Builds(sort, parent);
            BuildsMesh = builds;
            NativeInstance.Check(NativeRibbonViews.libera_ribbon_adapter_set_build_mesh(adapter, builds ? (byte)1 : (byte)0));
            if (!builds || slot || definition.description.viewDependent == 0) return 1;
            var views = LiberaFxLodViews.CameraGroups(sort, parent);
            if (views <= NativeRibbonViews.MaxFurtherViews + 1) return views;
            if (!notedViewLimit)
                Debug.LogWarning("LIBERA FX Ribbon renderer: more than " + (NativeRibbonViews.MaxFurtherViews + 1) +
                    " cameras draw a ribbon that depends on the camera; the further ones do not show it.", parent);
            notedViewLimit = true;
            return NativeRibbonViews.MaxFurtherViews + 1;
        }

        /// <summary>The camera that view (an index below BeginViews' result) is built for.</summary>
        private Camera ViewCamera(int view, int views)
        {
            if (definition.description.viewDependent != 0)
                using (LiberaFxLodViews.BuildGroup(views > 1 ? view : -1))
                {
                    var own = LiberaFxLodViews.BuildCamera(definition.sort, parent);
                    if (own) return own;
                }
            // #128: a scope in another Render View faces the camera that draws that view.
            return LiberaFxRenderViewFilter.CameraFor(definition.sort.renderView, definition.camera ? definition.camera : AnyCamera());
        }

        /// <summary>
        /// The camera a ribbon starts with: Camera.main, else any enabled camera (split screen without the MainCamera tag). Each
        /// camera that draws the ribbon then gets its own strip.
        /// </summary>
        internal static Camera AnyCamera()
        {
            if (Camera.main || Camera.allCamerasCount == 0) return Camera.main;
            return Camera.allCameras[0];
        }

        /// <summary>After the first camera's strip: one mesh per further camera, each shown only to its own.</summary>
        private void EndViews(int views, Matrix4x4 effectToWorld)
        {
            submission.viewGroup = views > 1 ? 0 : -1;
            while (furtherViews.Count > Math.Max(0, views - 1))
            {
                var last = furtherViews[furtherViews.Count - 1];
                last.submission.Dispose();
                DestroyOwned(last.mesh);
                furtherViews.RemoveAt(furtherViews.Count - 1);
            }
            for (var view = 1; view < views; ++view)
            {
                if (furtherViews.Count < view)
                {
                    var viewMesh = new Mesh { name = mesh.name + " view " + view, indexFormat = UnityEngine.Rendering.IndexFormat.UInt32 };
                    viewMesh.MarkDynamic();
                    var viewSubmission = new LiberaFxRenderSubmission(propertyState, statistics) { owner = parent, sort = definition.sort };
                    viewSubmission.Configure(viewMesh, submission.material, 0, parent.gameObject.layer, statistics);
                    furtherViews.Add((viewMesh, viewSubmission));
                }
                var (target, shown) = furtherViews[view - 1];
                var camera = RibbonCamera(ViewCamera(view, views), effectToWorld);
                var built = NativeRibbonViews.libera_ribbon_adapter_build_view(adapter, (uint)(view - 1), ref camera,
                    out var nativeVertices, out var nativeIndices, out var counts);
                if (built != NativeResult.Ok || counts.vertices == 0 || counts.indices == 0)
                {
                    shown.enabled = false;
                    continue;
                }
                Fill(target, nativeVertices, nativeIndices, counts, (uint)(view - 1));
                shown.layer = parent.gameObject.layer;
                shown.SetMatrix(effectToWorld);
                shown.effectToWorld = effectToWorld;
                shown.viewGroup = view;
                shown.enabled = true;
                statistics?.GeometryUpload((int)counts.vertices);
            }
        }

        // #487: what an update that no camera saw would have built the strip from. The first camera that sees the ribbon builds it
        // before it draws (LiberaFxRenderSubmission.DrawForCamera), also while the effect is paused.
        private NativeInstance.NativeSpawnableHostBase postponedHost;
        private bool postponedRoot;
        private byte[] postponedContainer;
        private ulong postponedInstance;

        /// <summary>Whether a camera saw the ribbon since the last call. One that shows nothing has no box to be seen by: it counts as seen.</summary>
        private bool TakeSeen()
        {
            if (!string.IsNullOrEmpty(definition.sort.slot) || !submission.enabled) return true;
            var any = submission.seen;
            submission.seen = false;
            foreach (var (_, shown) in furtherViews)
            {
                any |= shown.enabled && shown.seen;
                shown.seen = false;
            }
            return any;
        }

        private void MoveUnseen(Matrix4x4 effectToWorld)
        {
            void Move(LiberaFxRenderSubmission item)
            {
                item.SetMatrix(effectToWorld);
                item.effectToWorld = effectToWorld;
            }
            Move(submission);
            foreach (var (_, shown) in furtherViews) Move(shown);
        }

        private void Postpone(NativeInstance.NativeSpawnableHostBase host, bool root, byte[] container, ulong instance)
        {
            (postponedHost, postponedRoot, postponedContainer, postponedInstance) = (host, root, container, instance);
            lateViews.Clear();
            MarkPostponed(this);
        }

        private void MarkPostponed(LiberaFxRibbonRenderer card)
        {
            submission.postponed = card;
            foreach (var (_, shown) in furtherViews) shown.postponed = card;
        }

        private void ForgetPostponed()
        {
            if (postponedHost == null) return;
            (postponedHost, postponedContainer) = (null, null);
            lateViews.Clear();
            MarkPostponed(null);
        }

        private readonly LiberaFxLateViews lateViews = new LiberaFxLateViews();

        public bool NeedsBuild(Camera camera) =>
            !lateViews.Built || lateViews.IsOther(camera, LiberaFxLodViews.IsBuiltFor(camera, definition.sort, parent));

        public void BuildPostponed(Camera camera)
        {
            var again = lateViews.Built;
            var (host, root, container, instance) = (postponedHost, postponedRoot, postponedContainer, postponedInstance);
            ForgetPostponed();
            if (host == null || disposed || !parent || host.HandleOrZero == 0) return;
            var effectToWorld = host.EffectToHostMatrix();
            var views = BeginViews();
            var viewCamera = ViewCamera(0, views);
            if (!BuildsMesh || (definition.description.facing == 1 && !viewCamera)) return;
            var from = RibbonCamera(viewCamera, effectToWorld);
            if (again)
            {
                // The strip is there; this view gets it as a further camera does (libera_ribbon_adapter_build_view).
                const uint slot = NativeRibbonViews.MaxFurtherViews - 1;
                NativeInstance.Check(NativeRibbonViews.libera_ribbon_adapter_build_view(adapter, slot, ref from,
                    out var nativeVertices, out var nativeIndices, out var counts));
                Show(views, effectToWorld, nativeVertices, nativeIndices, counts, slot);
            }
            else
            {
                var scope = AdapterScope(root, container, instance);
                NativeInstance.Check(NativeRibbonViews.libera_ribbon_adapter_build_pending(adapter, host.RuntimeHandle, ref scope, ref from));
                Show(views, effectToWorld);
            }
            if (definition.description.viewDependent == 0) return;
            Postpone(host, root, container, instance); // another view of this frame builds it again
            lateViews.Build(camera);
        }

        private void DisposeViews()
        {
            foreach (var (viewMesh, viewSubmission) in furtherViews)
            {
                viewSubmission.Dispose();
                DestroyOwned(viewMesh);
            }
            furtherViews.Clear();
        }
    }
}
