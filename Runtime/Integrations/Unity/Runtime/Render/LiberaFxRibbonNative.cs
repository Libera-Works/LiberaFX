using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // P/Invoke of the native ribbon generator (LbRibbonDraw.h), split from LiberaFxRibbon.cs.
    internal static class LiberaFxRibbonNative
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_generate(
            [In] LiberaFxRibbonPoint[] points, uint pointCount, ref LiberaFxRibbonOptions options,
            [Out] SpriteVertex[] vertices, uint vertexCapacity, [Out] uint[] indices, uint indexCapacity,
            out LiberaFxRibbonCounts counts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_generate_ribbon(
            [In] LiberaFxRibbonPoint[] points, uint pointCount, ref LiberaFxRibbonOptions options, uint ribbonMode,
            [Out] SpriteVertex[] vertices, uint vertexCapacity, [Out] uint[] indices, uint indexCapacity,
            out LiberaFxRibbonCounts counts);
        // #128: each point's strip direction (3 floats per point), Render Particle Tangent of the ribbon's Render Graph.
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_tangents([In] LiberaFxRibbonPoint[] points, uint pointCount,
            [Out] float[] tangents);
        // #127: per-point normals (3 floats per point, null: options' facing everywhere).
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_generate_ribbon_normals(
            [In] LiberaFxRibbonPoint[] points, uint pointCount, [In] float[] normals, ref LiberaFxRibbonOptions options,
            uint ribbonMode, [Out] SpriteVertex[] vertices, uint vertexCapacity, [Out] uint[] indices, uint indexCapacity,
            out LiberaFxRibbonCounts counts);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_history_update(ref LiberaFxRibbonHistory history,
            [In, Out] LiberaFxRibbonTimedPoint[] storage, uint capacity, double time, double maxAge,
            ref LiberaFxRibbonPoint point);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_history_copy(ref LiberaFxRibbonHistory history,
            [In] LiberaFxRibbonTimedPoint[] storage, uint capacity, [Out] LiberaFxRibbonPoint[] points,
            uint pointCapacity, out uint count);
    }
}
