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
                statistics?.GeometryUpload(vertices.Count);
            }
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
