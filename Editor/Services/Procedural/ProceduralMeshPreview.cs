using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Procedural;

// Vertices keeps the whole Core vertex (18 floats: position 3, normal 3, tangent 4, uv 2, uv2 2, color 4) for the Point Set viewer.
internal sealed record ProceduralMeshPreviewFrame(float[] Positions, float[] Uvs, int[] Indices)
{
    public float[] Vertices { get; init; } = [];
    public float[] Pivot { get; init; } = [0, 0, 0];
}
internal static class ProceduralMeshPreview
{
    // A frame for Core vertices (18 floats) from elsewhere, such as an engine mesh preview.
    public static ProceduralMeshPreviewFrame FromVertices(float[] vertices, int[] indices)
    {
        var count = vertices.Length / VertexFloats;
        var positions = new float[count * 3];
        var uvs = new float[count * 2];
        for (var index = 0; index < count; index++)
        {
            Array.Copy(vertices, index * VertexFloats, positions, index * 3, 3);
            Array.Copy(vertices, index * VertexFloats + 10, uvs, index * 2, 2);
        }
        return new(positions, uvs, indices) { Vertices = vertices };
    }

    /// <summary>A copy of a LiberaProceduralModelView's mesh.</summary>
    internal static ProceduralMeshPreviewFrame FromView(nint view)
    {
        var vertexCount = Marshal.ReadInt32(view, 16);
        var indexCount = Marshal.ReadInt32(view, 20);
        var vertices = new float[checked(vertexCount * 18)];
        var indices = new int[indexCount];
        Marshal.Copy(Marshal.ReadIntPtr(view, 0), vertices, 0, vertices.Length);
        Marshal.Copy(Marshal.ReadIntPtr(view, 8), indices, 0, indices.Length);
        var positions = new float[vertexCount * 3];
        var uvs = new float[vertexCount * 2];
        for (var index = 0; index < vertexCount; index++)
        {
            Array.Copy(vertices, index * 18, positions, index * 3, 3);
            Array.Copy(vertices, index * 18 + 10, uvs, index * 2, 2);
        }
        var pivot = new float[3];
        Marshal.Copy(view + 72, pivot, 0, 3);
        return new(positions, uvs, indices) { Vertices = vertices, Pivot = pivot };
    }

    public const int VertexFloats = 18;

    /// <summary>The same for two models that look the same.</summary>
    public static string Key(GraphNodeSnapshot node) => Convert.ToBase64String(Plan(node));

    private static byte[] Plan(GraphNodeSnapshot node)
    {
        if (GeometryPointSetBinding.ReadsPointSets(node)) // only the effect has the points
#if LIBERAFX_CONVERTER
            throw new InvalidDataException("The points of a model that reads a Point Set are only known in the effect.");
#else
            throw new InvalidDataException(Settings.LocalizationService.Shared.Get("Procedural.PointSetPreview"));
#endif
        return ProceduralDefinitionWriter.EncodeModel(ProceduralResourceSchema.ReadEffective(node), node,
            Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId));
    }

    public static ProceduralMeshPreviewFrame Render(GraphNodeSnapshot node, double time, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        var bytes = Plan(node);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var view = Marshal.AllocHGlobal(88);
        nint instance = 0;
        Release? release = null;
        try
        {
            var create = Marshal.GetDelegateForFunctionPointer<Create>(NativeLibrary.GetExport(library, "libera_geometry_plan_create"));
            var evaluate = Marshal.GetDelegateForFunctionPointer<Evaluate>(NativeLibrary.GetExport(library, "libera_geometry_plan_evaluate"));
            var getView = Marshal.GetDelegateForFunctionPointer<GetView>(NativeLibrary.GetExport(library, "libera_geometry_plan_view"));
            release = Marshal.GetDelegateForFunctionPointer<Release>(NativeLibrary.GetExport(library, "libera_geometry_plan_release"));
            Check(create(bytes, (uint)bytes.Length, out instance));
            cancellation.ThrowIfCancellationRequested();
            Check(evaluate(instance, time, out _));
            Check(getView(instance, view));
            cancellation.ThrowIfCancellationRequested();
            return FromView(view);
        }
        finally
        {
            if (instance != 0) release?.Invoke(instance);
            Marshal.FreeHGlobal(view); NativeLibrary.Free(library);
        }
    }
    private static void Check(int result) { if (result != 0) throw new InvalidDataException("Native mesh preview failed (" + result + ")."); }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create([In] byte[] packet, uint size, out nint instance);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Evaluate(nint instance, double time, out uint changed);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GetView(nint instance, nint view);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void Release(nint instance);
}
