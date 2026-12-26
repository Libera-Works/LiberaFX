using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Models.Project;

public sealed record LiberaFxProjectDocument
{
    public int FormatVersion { get; init; } = FormatVersions.Project;

    public bool AutoDestroyWhenIdle { get; init; } = true;

    public double WarmupTime { get; init; }

    public int WarmupFps { get; init; } = WarmupSettings.DefaultFps;

    // #147: fixed-step simulation of the effect; 0 = off.
    public int FixedStepRate { get; init; }

    public int FixedStepMaxSteps { get; init; } = FixedStepSettings.DefaultMaxSteps;

    // #416: the effect's Use Seed; missing means on, 0.
    [System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public SeedSetting? Seed { get; init; }

    // #289: the effect's game tags (free text, the team's rules); missing means none.
    [System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public List<string>? GameTags { get; init; }

    // #270: the effect's F-Curve table defaults; missing means tables on, 512 samples, 16 bits.
    [System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public CurveLutSettings? CurveLut { get; init; }

    // #178: the preview time range the user set, in seconds; missing means Auto (play until the effect ends).
    public PreviewTimeRange? PreviewRange { get; init; }

    // #179: how the preview moves the effect's owner; missing means Stationary.
    public PreviewMotion? PreviewMotion { get; init; }

    // Null when the file has none: then it is no project file.
    public List<LiberaFxProjectNode>? Nodes { get; init; }

    public List<LiberaFxProjectConnection>? Connections { get; init; } = [];

    // #417: the undo history, only its changes and compressed; missing when the project or the person does not save it.
    [System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    [System.Text.Json.Serialization.JsonConverter(typeof(TolerantHistoryConverter))]
    public UndoRedoHistorySnapshot? History { get; init; }

    // The top-level copy mirrors the current graph state. History entries carry their own
    // resource identity documents inside GraphSnapshot so undo/redo restores mappings too.
    public ResourceIdentityDocument? ResourceIdentities { get; init; }

    // #97: the engines this project targets (Unreal, Unity, Godot); missing means all of them.
    public List<string>? TargetEngines { get; init; }

    // #130: the effect root's Sort Groups ({name, globalOrder}); missing means one Default group.
    public List<LiberaFx.Models.Graph.SortGroup>? SortGroups { get; init; }

    // #146/#185: the effect root's LOD bands per quality tier ({hysteresis, tiers}); missing means no bands.
    public LiberaFx.Models.Graph.ScopeLodLevels? LodLevels { get; init; }

    // #127: the Render View the effect root draws into; missing means Game.
    public string? RenderView { get; init; }

    // #141: the asset's identity, written into every package exported from it; a new one on Save As.
    public Guid? AssetId { get; init; }

    // #117: what the project needs besides itself (custom nodes, groups, engine assets, tool and format versions).
    public ProjectDependencies? Dependencies { get; init; }
}

public sealed record LiberaFxProjectNode(
    Guid Id,
    string Name,
    string Kind,
    double X,
    double Y,
    FCurveSnapshot? Curve = null,
    GraphSnapshot? ChildGraph = null,
    IReadOnlyList<NodeParameterSnapshot>? Parameters = null,
    GroupAssetReference? GroupAsset = null,
    bool IsPolymorphic = false,
    IReadOnlyList<GroupInstanceValue>? GroupOverrides = null)
{
    public IReadOnlyList<SignalTimelineKey>? SignalKeys { get; init; }
}

public sealed record LiberaFxProjectConnection(
    Guid SourceNodeId, Guid TargetNodeId, string? TargetPortId = null, string? SourcePortId = null);

public sealed record LoadedLiberaFxProject(
    GraphSnapshot Graph,
    UndoRedoHistorySnapshot? History)
{
    /// <summary>#117: the dependency list the project was saved with (null for a project saved before it existed).</summary>
    public ProjectDependencies? Dependencies { get; init; }

    /// <summary>#564: what was converted when the file was opened, and from which version.</summary>
    public LiberaFx.Conversion.ConvertedFile? Conversion { get; init; }

    /// <summary>#417: entries of the undo history that were damaged and left out.</summary>
    public int LostHistoryEntries { get; init; }

    /// <summary>They are whole, but in the form of an earlier version; the file holds them until it is saved.</summary>
    public bool HistoryInOldForm { get; init; }
}

public sealed record SavedLiberaFxProject(
    GraphSnapshot Graph,
    UndoRedoHistorySnapshot History)
{
    /// <summary>#417: false when the settings say that a project is saved without its undo history.</summary>
    public bool HistoryWritten { get; init; } = true;
}
