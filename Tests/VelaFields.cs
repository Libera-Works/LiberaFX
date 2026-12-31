using System.Runtime.InteropServices;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

/// <summary>The fields and the Point Sets of an effect as Core packs them for the graphics card.</summary>
internal static class VelaFields
{
    private const uint Magic = 0x3146574C;

    /// <summary>After half a second of the effect; null when it has none, or when nothing reads them.</summary>
    public static uint[]? Of(byte[] package)
    {
        var path = PreviewNativeLibrary.ResolveLibraryPath();
        using var native = new BakeHost(path);
        var host = native.Create(package);
        try
        {
            native.RunTo(host, 0.5);
            var data = Marshal.GetDelegateForFunctionPointer<GpuData>(NativeLibrary.GetExport(NativeLibrary.Load(path), "libera_spawnable_host_world_field_gpu_data"));
            if (data(host, new byte[16], 0, -1, null, 0, out var size) != 0 || size < 32) return null;
            var words = new uint[size];
            if (data(host, new byte[16], 0, -1, words, size, out _) != 0) throw new InvalidOperationException("The data of the fields did not come.");
            return words[0] == Magic && (Fields(words) > 0 || PointSets(words) > 0) ? words : null;
        }
        finally { native.Release(host); }
    }

    public static uint Fields(uint[] words) => words[1];
    public static uint PointSets(uint[] words) => words[26] is > 0 and var block && block < words.Length ? words[block] : 0;

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GpuData(ulong host, byte[] container, ulong instanceId, int step, uint[]? output, uint capacity, out uint words);
}
