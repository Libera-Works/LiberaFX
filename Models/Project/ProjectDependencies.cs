namespace LiberaFx.Models.Project;

/// <summary>
/// #117: what a project needs besides itself, recorded on every save so an old project can say what is missing or
/// different years later. Informational: loading never fails because of it.
/// </summary>
public sealed record ProjectDependencies
{
    /// <summary>The editor version that saved the project ("0.0.0-dev" for a local build).</summary>
    public string ToolVersion { get; init; } = "";
    public int ProjectFormatVersion { get; init; }
    public int PackageFormatVersion { get; init; }
    public List<CustomNodeDependency> CustomNodes { get; init; } = [];
    public List<GroupDependency> Groups { get; init; } = [];
    /// <summary>Engine asset paths referenced by resource identities (#97), by engine.</summary>
    public List<EngineAssetDependency> EngineAssets { get; init; } = [];
}

/// <summary>A node type that is not built in: where it comes from and which runtime contract its implementation needs.</summary>
public sealed record CustomNodeDependency(Guid TypeId, string QualifiedName, string Kind)
{
    public string? RuntimeKind { get; init; }
    public int? RuntimeAbiVersion { get; init; }
    public string? Execution { get; init; }
    /// <summary>The definition file name it was loaded from, when known (used by the archive).</summary>
    public string? DefinitionFile { get; init; }
}

public sealed record GroupDependency(Guid Id, long Revision);

public sealed record EngineAssetDependency(string Engine, string Path);
