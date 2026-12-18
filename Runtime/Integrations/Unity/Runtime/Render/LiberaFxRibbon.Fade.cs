using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    internal static unsafe class NativeRibbonFade
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_set_lod_fade(IntPtr adapter, double* fade);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_reads_lod_fade(IntPtr adapter, out byte reads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_build_variant(IntPtr adapter, uint slot, double* fade,
            out SpriteVertex* vertices, out uint* indices, out LiberaFxRibbonCounts counts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_set_build_mesh(IntPtr adapter, byte build);
    }

    // #258 per-view LOD Fade for CPU ribbons (docs/design/quality-lod.md §8.2.8) and #254: Core's ribbon adapter evaluates
    // the strip with the LOD Fade of the first group of cameras; while cameras see different values each further group
    // gets its own mesh (libera_ribbon_adapter_build_variant) whose submission shows only to that group. A ribbon no camera
    // draws keeps its Trail history and topology but builds no strip.
    internal sealed unsafe partial class LiberaFxRibbonRenderer
    {
        private readonly List<(Mesh mesh, LiberaFxRenderSubmission submission)> fadeVariants =
            new List<(Mesh, LiberaFxRenderSubmission)>();
        private int readsLodFade = -1;
        /// <summary>#254: whether the last update built the strip (false: no camera drew it; Trail and topology ran).</summary>
        internal bool BuildsMesh { get; private set; } = true;
        internal string NodeId => definition.nodeId;
        internal byte[] NodeIdBytes => definition.nodeIdBytes;

        /// <summary>Whether the strip is built this frame, and its LOD Fade; returns the groups of cameras.</summary>
        private int BeginFade()
        {
            if (readsLodFade < 0)
                readsLodFade = NativeRibbonFade.libera_ribbon_adapter_reads_lod_fade(adapter, out var reads) == NativeResult.Ok && reads != 0 ? 1 : 0;
            var sort = definition.sort;
            var slot = !string.IsNullOrEmpty(sort.slot); // a slot is one texture for every camera: it follows LOD itself
            if (readsLodFade == 1 && !slot) LiberaFxLodViews.MarkFades(sort);
            if (!slot) LiberaFxLodFade.Mark(submission?.material, sort); // #285
            // #254: asked of the rendering cameras (Builds), not of the cameras that checked a submission lately
            // (DrawnAnywhere): a ribbon with no strip submits nothing, so it would never be seen again.
            var builds = slot || LiberaFxLodViews.Builds(sort, parent);
            BuildsMesh = builds;
            NativeInstance.Check(NativeRibbonFade.libera_ribbon_adapter_set_build_mesh(adapter, builds ? (byte)1 : (byte)0));
            if (!builds || readsLodFade != 1 || slot) return 1;
            var groups = LiberaFxLodViews.FadeGroups(sort, parent);
            using (LiberaFxLodViews.BuildGroup(groups > 1 ? 0 : -1)) SetFade(LiberaFxLodViews.LodFade(sort, parent), out _);
            return groups;
        }

        private void SetFade(Vector4 value, out double[] fade)
        {
            fade = new double[] { value.x, value.y, value.z, value.w };
            fixed (double* lanes = fade) NativeInstance.Check(NativeRibbonFade.libera_ribbon_adapter_set_lod_fade(adapter, lanes));
        }

        /// <summary>After the main strip: one mesh per further group of cameras, each shown only to its group.</summary>
        private void EndFade(int groups, Matrix4x4 effectToWorld)
        {
            submission.fadeGroup = groups > 1 ? 0 : -1;
            while (fadeVariants.Count > Math.Max(0, groups - 1))
            {
                var last = fadeVariants[fadeVariants.Count - 1];
                last.submission.Dispose();
                DestroyOwned(last.mesh);
                fadeVariants.RemoveAt(fadeVariants.Count - 1);
            }
            for (var group = 1; group < groups; ++group)
            {
                if (fadeVariants.Count < group)
                {
                    var variantMesh = new Mesh { name = mesh.name + " LOD Fade " + group, indexFormat = UnityEngine.Rendering.IndexFormat.UInt32 };
                    variantMesh.MarkDynamic();
                    var variantSubmission = new LiberaFxRenderSubmission(propertyState, statistics) { owner = parent, sort = definition.sort };
                    variantSubmission.Configure(variantMesh, submission.material, 0, parent.gameObject.layer, statistics);
                    fadeVariants.Add((variantMesh, variantSubmission));
                }
                var (target, shown) = fadeVariants[group - 1];
                Vector4 value;
                using (LiberaFxLodViews.BuildGroup(group)) value = LiberaFxLodViews.LodFade(definition.sort, parent);
                var fade = new double[] { value.x, value.y, value.z, value.w };
                NativeResult built;
                SpriteVertex* nativeVertices;
                uint* nativeIndices;
                LiberaFxRibbonCounts counts;
                fixed (double* lanes = fade)
                    built = NativeRibbonFade.libera_ribbon_adapter_build_variant(adapter, (uint)(group - 1), lanes,
                        out nativeVertices, out nativeIndices, out counts);
                if (built != NativeResult.Ok || counts.vertices == 0 || counts.indices == 0)
                {
                    shown.enabled = false;
                    continue;
                }
                Fill(target, nativeVertices, nativeIndices, counts);
                shown.layer = parent.gameObject.layer;
                shown.SetMatrix(effectToWorld);
                shown.effectToWorld = effectToWorld;
                shown.fadeGroup = group;
                shown.enabled = true;
                statistics?.GeometryUpload(vertices.Count);
            }
        }

        private void DisposeFade()
        {
            foreach (var (variantMesh, variantSubmission) in fadeVariants)
            {
                variantSubmission.Dispose();
                DestroyOwned(variantMesh);
            }
            fadeVariants.Clear();
        }
    }
}
