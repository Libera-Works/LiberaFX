using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Services.Preview;

/// <summary>#192: the mesh of a Procedural Model as the runtime makes it: the package plays in a host, which hands over its Point Sets.</summary>
internal static class ProceduralModelPlayback
{
    /// <summary>The places (effect space, metres) of the vertices of procedural resource <paramref name="index"/> at time 0.</summary>
    public static float[][] Vertices(byte[] package, byte[] render, int index) => Vertices(package, render, index, "", []);

    /// <summary>The same for a model that follows a spline of the game: the last one of <paramref name="splines"/>, after it played with the others. The last frame is at <paramref name="end"/> seconds.</summary>
    public static float[][] Vertices(byte[] package, byte[] render, int index, string slot, float[][] splines, double? end = null) =>
        [.. Mesh(package, render, index, slot, splines, end).Vertices.Select(vertex => vertex[..3])];

    /// <summary>The whole mesh: 18 numbers a vertex as Core has them (place, normal, ...), and three vertices a triangle.</summary>
    public static (float[][] Vertices, int[] Indices) Mesh(byte[] package, byte[] render, int index, string slot, float[][] splines, double? end = null)
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var view = Marshal.AllocHGlobal(88);
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            Check(Export<CreateHost>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var message = new byte[512];
            var block = LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.DrawBlock(render);
            var described = Export<Describe>("libera_render_describe")(block, (ulong)block.Length, 0, 0, out var description, message, (ulong)message.Length);
            if (described != 0) throw new InvalidOperationException(Encoding.UTF8.GetString(message).TrimEnd('\0'));
            Check(Export<CreateAdapter>("libera_procedural_adapter_create")(description, (uint)index, out var adapter));
            for (var step = 0; step < Math.Max(splines.Length, 1); step++)
            {
                if (step < splines.Length)
                    Check(Export<SetCurve>("libera_spawnable_host_set_point_set_curve")(host, slot, 0, 0, 0, splines[step], (uint)splines[step].Length / 16));
                var time = step == Math.Max(splines.Length, 1) - 1 && end is { } last ? last : step / 50.0;
                Check(Export<Advance>("libera_spawnable_host_advance")(host, time, step == 0 ? 0 : time - (step - 1) / 50.0));
                Check(Export<Update>("libera_procedural_adapter_update")(adapter, host, 0, time, out _));
            }
            Check(Export<Model>("libera_procedural_adapter_model")(adapter, view));
            var floats = new float[Marshal.ReadInt32(view, 16) * 18];
            if (floats.Length == 0) throw new InvalidOperationException("The model has no vertices.");
            Marshal.Copy(Marshal.ReadIntPtr(view), floats, 0, floats.Length);
            var indices = new int[Marshal.ReadInt32(view, 20)];
            Marshal.Copy(Marshal.ReadIntPtr(view, 8), indices, 0, indices.Length);
            Export<Destroy>("libera_procedural_adapter_destroy")(adapter);
            Export<Destroy>("libera_render_description_destroy")(description);
            Check(Export<Release>("libera_spawnable_host_release")(host));
            return ([.. floats.Chunk(18)], indices);
        }
        finally
        {
            Marshal.FreeHGlobal(view);
            NativeLibrary.Free(library);
        }
    }

    private static void Check(int result)
    {
        if (result != 0) throw new InvalidOperationException($"The runtime answered {result}.");
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int CreateHost(byte[] bytes, ulong size, uint maxActive, ulong memory, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double frameDelta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SetCurve(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string slot, uint index, uint type, uint closed, float[] knots, uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Describe(byte[] json, ulong size, uint includePreview, uint featureLevel, out nint description, byte[] message, ulong capacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateAdapter(nint description, uint index, out nint adapter);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Update(nint adapter, ulong host, nint scope, double time, out uint dirty);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Model(nint adapter, nint view);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void Destroy(nint handle);
}
