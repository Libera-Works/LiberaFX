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

        ~LiberaFxLodLevels() => NativeLod.libera_lod_levels_destroy(handle);

        internal void MarkFades(int entry) => fading.Add(entry);

        /// <summary>One renderer's draw of the scope that owner places, as Core asks for it. Keep this table while the answer is in use.</summary>
        internal NativeLod.Draw Draw(int entry, Transform owner, int tier) => new NativeLod.Draw
        {
            levels = handle, instance = (ulong)(uint)owner.GetHashCode() << 32 | id, entry = entry, // GetInstanceID is an error on Unity 7.0
            tier = (uint)Mathf.Clamp(tier, 0, 4), featureLevel = (uint)featureLevel, fades = fading.Contains(entry) ? 1u : 0u
        };
    }

    /// <summary>#571: which draws of an effect a camera draws now, answered by Core (liberafx/renderer/Draw.h, LbLodViews.h).</summary>
    internal static unsafe class NativeLod
    {
#if UNITY_IOS && !UNITY_EDITOR
        const string Library = "__Internal";
#else
        const string Library = "liberafx_native";
#endif
        internal const uint Always = 0, ByDistance = 1, Never = 2; // LIBERA_LOD_REACH_*

        [StructLayout(LayoutKind.Sequential)]
        internal struct Draw
        {
            internal IntPtr levels;
            internal ulong instance;
            internal int entry;
            internal uint tier, featureLevel, fades;
        }

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_lod_levels_create(IntPtr description, out IntPtr levels);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_lod_levels_destroy(IntPtr levels);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_lod_views_create(out IntPtr views);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern void libera_lod_views_destroy(IntPtr views);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_lod_reach(Draw* draw, out uint reach);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_lod_look(IntPtr views, Draw* draw, ulong view, double distance, double unitsPerMetre, ulong frame,
            double seconds, uint oncePerFrame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_lod_sees(IntPtr views, Draw* draw, ulong view, out uint drawn, double* fade);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_lod_seen(IntPtr views, Draw* draw, ulong frame, out uint seen);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_lod_preview_distance(IntPtr views, double metres);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_lod_decide_again(IntPtr views);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_lod_end_frame(IntPtr views, ulong frame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_lod_forget(IntPtr views, ulong instance);

        sealed class Views
        {
            internal readonly IntPtr handle;
            internal Views() => NativeInstance.Check(libera_lod_views_create(out handle));
            ~Views() => libera_lod_views_destroy(handle);
        }
        static readonly Views views = new Views();

        internal static uint Reach(Draw draw)
        {
            NativeInstance.Check(libera_lod_reach(&draw, out var reach));
            return reach;
        }

        internal static void Look(Draw draw, ulong view, double distance, double unitsPerMetre) =>
            NativeInstance.Check(libera_lod_look(views.handle, &draw, view, distance, unitsPerMetre, (ulong)Time.frameCount, Time.unscaledTime, 1));

        internal static bool Sees(Draw draw, ulong view, out Vector4 fade)
        {
            var values = stackalloc double[4];
            NativeInstance.Check(libera_lod_sees(views.handle, &draw, view, out var drawn, values));
            fade = new Vector4((float)values[0], (float)values[1], (float)values[2], (float)values[3]);
            return drawn != 0;
        }

        internal static bool Seen(Draw draw)
        {
            NativeInstance.Check(libera_lod_seen(views.handle, &draw, (ulong)Time.frameCount, out var seen));
            return seen != 0;
        }

        internal static void PreviewDistance(double metres) => NativeInstance.Check(libera_lod_preview_distance(views.handle, metres));
        internal static void DecideAgain() => NativeInstance.Check(libera_lod_decide_again(views.handle));
        internal static void EndFrame() => NativeInstance.Check(libera_lod_end_frame(views.handle, (ulong)Time.frameCount));
        internal static void ForgetAll() => NativeInstance.Check(libera_lod_forget(views.handle, 0));
    }
}
