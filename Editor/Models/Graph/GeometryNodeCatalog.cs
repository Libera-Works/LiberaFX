namespace LiberaFx.Models.Graph;

/// <summary>
/// Stable identities of the geometry nodes: the nodes of a Procedural Model's graph (#192,
/// docs/design/procedural-nodes.md). Their definitions, with the step each one makes, are Editor/Assets/Nodes/Geometry*.json.
/// </summary>
public static class GeometryNodeCatalog
{
    private const string IdPrefix = "89e9b18d-9ea2-48c0-bb26-a892";

    public static Dictionary<Guid, string> WithBuiltInIds(Dictionary<Guid, string> ids)
    {
        foreach (var (suffix, name) in Names) ids.Add(Guid.Parse(IdPrefix + suffix), name);
        return ids;
    }

    private static readonly (string Suffix, string Name)[] Names =
    [
        ("00000000", "GeometryShape"),
        ("00000001", "GeometryTwist"),
        ("00000002", "GeometryBend"),
        ("00000003", "GeometryTaper"),
        ("00000004", "GeometryWave"),
        ("00000005", "GeometrySwirl"),
        ("00000006", "GeometryNoise"),
        ("00000007", "GeometryRound"),
        ("00000008", "GeometryInflate"),
        ("00000009", "GeometryTransform"),
        ("0000000a", "GeometryMirror"),
        ("0000000b", "GeometryArray"),
        ("0000000c", "GeometrySubdivide"),
        ("0000000d", "GeometrySolidify"),
        ("00000020", "GeometryMerge"),
        ("00000021", "GeometryCopyToPoints"),
        ("00000022", "GeometrySweep"),
        ("00000023", "GeometryPointSet"),
        ("00000024", "GeometryRevolve"),
        ("00000025", "GeometryFill"),
        ("00000026", "GeometryPart"),
        ("00000027", "GeometryKeepPart"),
        ("000000ff", "GeometryResult"),
    ];
}
