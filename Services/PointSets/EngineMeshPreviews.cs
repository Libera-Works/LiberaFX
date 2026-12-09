using System.Collections.Concurrent;

namespace LiberaFx.Services.PointSets;

// #103 Engine Mesh preview: a connected engine sends a mesh's positions, normals and triangles (asset_mesh) in its
// mesh space with its coordinate basis; the editor converts them once to effect space (metres, X right, Y up,
// Z forward) as Core vertices (18 floats) for the Point Set viewer and the editor's native preview hosts.
public sealed record EngineMeshPreview(string Identity, float[] Vertices, int[] Indices, int SourceTriangles)
{
    public int PointCount => Vertices.Length / 18;
    public int TriangleCount => Indices.Length / 3;
}

public static class EngineMeshPreviews
{
    public const int MaxVertices = 16384;
    public const int MaxTriangles = 16384;
    private static readonly ConcurrentDictionary<string, EngineMeshPreview> Cache = new(StringComparer.Ordinal);

    public static event Action<string>? Changed;

    public static bool TryGet(string identity, out EngineMeshPreview preview) => Cache.TryGetValue(identity, out preview!);
    public static IReadOnlyCollection<EngineMeshPreview> All => Cache.Values.ToArray();

    public static void Store(EngineMeshPreview preview)
    {
        Cache[preview.Identity] = preview;
        Changed?.Invoke(preview.Identity);
    }

    internal static void Clear() => Cache.Clear();

    // axes[i] says where effect axis i points in the host (1-based, signed), as liberafx::CoordinateBasis.
    public static EngineMeshPreview Convert(string identity, IReadOnlyList<int> axes, double unitsPerMetre,
        float[] positions, float[] normals, int[] indices, int sourceTriangles)
    {
        if (axes.Count != 3 || axes.Select(Math.Abs).OrderBy(axis => axis).SequenceEqual([1, 2, 3]) is false)
            throw new InvalidDataException("The engine mesh coordinate basis is invalid.");
        if (!double.IsFinite(unitsPerMetre) || unitsPerMetre <= 0) throw new InvalidDataException("The engine mesh units are invalid.");
        var count = positions.Length / 3;
        if (positions.Length % 3 != 0 || normals.Length != positions.Length || count > MaxVertices ||
            indices.Length % 3 != 0 || indices.Length / 3 > MaxTriangles || indices.Any(index => index < 0 || index >= count) ||
            sourceTriangles < indices.Length / 3)
            throw new InvalidDataException("The engine mesh preview is malformed.");
        var vertices = new float[count * 18];
        for (var point = 0; point < count; ++point)
        {
            var o = point * 18;
            for (var lane = 0; lane < 3; ++lane)
            {
                var host = Math.Abs(axes[lane]) - 1;
                var sign = Math.Sign(axes[lane]);
                vertices[o + lane] = (float)(sign * positions[point * 3 + host] / unitsPerMetre);
                vertices[o + 3 + lane] = sign * normals[point * 3 + host];
            }
            vertices[o + 6] = 1; vertices[o + 9] = 1; // tangent +X, sign +1
            vertices[o + 14] = vertices[o + 15] = vertices[o + 16] = vertices[o + 17] = 1; // white
            if (!vertices.AsSpan(o, 6).ToArray().All(float.IsFinite)) throw new InvalidDataException("The engine mesh has non-finite values.");
        }
        return new(identity, vertices, indices, sourceTriangles);
    }
}
