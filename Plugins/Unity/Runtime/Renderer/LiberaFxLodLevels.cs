using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #146/#185 a scope's quality and LOD table (docs/design/quality-lod.md §3.2, §4.1), kept by Core and shared by every renderer
    /// of a prepared scope; renderers name their entry on their LiberaFxDrawSort. What it says is Core's to answer (NativeLod).
    /// </summary>
    internal sealed class LiberaFxLodLevels
    {
        static uint made;
        readonly IntPtr handle;
        readonly uint id = ++made;
        // #249: the entries whose material reads LOD Fade: they keep drawing through the window.
        readonly HashSet<int> fading = new HashSet<int>();
        /// <summary>The project's default tier baked into the package: the tier while the game provides none.</summary>
        internal readonly int defaultTier;
        /// <summary>#391: the Feature Level of the renderer in use (NativeSpawnableHost.FeatureLevel; 0 = none). The project's
        /// pipeline can change while an effect plays, so every draw is prepared, and those that are off are not drawn.</summary>
        internal int featureLevel;
        /// <summary>The effect's units: the borders of the table are metres.</summary>
        internal double unitsPerMetre = 1;

        internal LiberaFxLodLevels(IntPtr handle, int defaultTier)
        {
            this.handle = handle;
            this.defaultTier = defaultTier;
        }

        ~LiberaFxLodLevels() => LiberaNative.libera_lod_levels_destroy(handle);

        internal void MarkFades(int entry) => fading.Add(entry);

        /// <summary>One renderer's draw of the scope that owner places, as Core asks for it. Keep this table while the answer is in use.</summary>
        internal NativeLodDraw Draw(int entry, Transform owner, int tier) => new NativeLodDraw
        {
            levels = handle, instance = (ulong)(uint)owner.GetHashCode() << 32 | id, entry = entry, // GetInstanceID is an error on Unity 7.0
            tier = (uint)Mathf.Clamp(tier, 0, 4), featureLevel = (uint)featureLevel, fades = fading.Contains(entry) ? 1u : 0u
        };
    }

    /// <summary>#571: which draws of an effect a camera draws now, answered by Core (liberafx/renderer/Draw.h, LbLodViews.h).</summary>
    internal static unsafe class NativeLod
    {
        internal const uint Always = 0, ByDistance = 1, Never = 2; // LIBERA_LOD_REACH_*

        sealed class Views
        {
            internal readonly IntPtr handle;
            internal Views() => NativeInstance.Check(LiberaNative.libera_lod_views_create(out handle));
            ~Views() => LiberaNative.libera_lod_views_destroy(handle);
        }
        static readonly Views views = new Views();

        internal static uint Reach(NativeLodDraw draw)
        {
            NativeInstance.Check(LiberaNative.libera_lod_reach(&draw, out var reach));
            return reach;
        }

        internal static void Look(NativeLodDraw draw, ulong view, double distance, double unitsPerMetre) =>
            NativeInstance.Check(LiberaNative.libera_lod_look(views.handle, &draw, view, distance, unitsPerMetre, (ulong)Time.frameCount, Time.unscaledTime, 1));

        internal static bool Sees(NativeLodDraw draw, ulong view, out Vector4 fade)
        {
            var values = stackalloc double[4];
            NativeInstance.Check(LiberaNative.libera_lod_sees(views.handle, &draw, view, out var drawn, values));
            fade = new Vector4((float)values[0], (float)values[1], (float)values[2], (float)values[3]);
            return drawn != 0;
        }

        internal static bool Seen(NativeLodDraw draw)
        {
            NativeInstance.Check(LiberaNative.libera_lod_seen(views.handle, &draw, (ulong)Time.frameCount, out var seen));
            return seen != 0;
        }

        internal static void PreviewDistance(double metres) => NativeInstance.Check(LiberaNative.libera_lod_preview_distance(views.handle, metres));
        internal static void DecideAgain() => NativeInstance.Check(LiberaNative.libera_lod_decide_again(views.handle));
        internal static void EndFrame() => NativeInstance.Check(LiberaNative.libera_lod_end_frame(views.handle, (ulong)Time.frameCount));
        internal static void ForgetAll() => NativeInstance.Check(LiberaNative.libera_lod_forget(views.handle, 0));
    }
}
